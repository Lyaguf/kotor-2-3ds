"""Compare native camera playback with the installed GIT, DLG, MDL and 2DA data."""
import argparse
from pathlib import Path
import shutil
from struct import pack, unpack_from
import subprocess
import sys
import tempfile

import numpy as np

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE / 'tools'))
from cinema import write_cinema
from module import fields, string, table, uint
from objects import _camera
from resources import Resources
from story import localized
from talks import write_talk


def reference_takes(data):
    # Independent reference: sample every key interval, including interior
    # points and the end hold. Convert the hook basis via quaternion products.
    m = memoryview(data)[12:]
    hook = uint(m, uint(m, uint(m, 40) + 44))
    origin = np.asarray(unpack_from('<3f', m, hook + 16))
    for i in range(uint(m, 92)):
        anim = uint(m, uint(m, 88) + 4*i)
        seconds, = unpack_from('<f', m, anim + 80)
        name = string(m[anim+8:anim+40])
        node = uint(m, uint(m, uint(m, anim + 40) + 44))
        tracks = {}
        for k in range(uint(m, node + 60)):
            kind, _, n, t, v, width = unpack_from('<I4HB', m, uint(m, node + 56) + k*16)
            base = uint(m, node + 68)
            times = np.asarray(unpack_from(f'<{n}f', m, base + 4*t))
            keys = np.asarray(unpack_from(f'<{n*width}f', m, base + 4*v)).reshape(n, width)
            tracks[kind] = times, keys
        pt, pos = tracks[8]
        qt, q = tracks[20]
        ts = np.unique(np.r_[0, pt, qt, seconds]).clip(0, seconds)
        ts = np.unique(np.r_[ts, (ts[1:] + ts[:-1])/2].astype('<f'))
        eye = origin + np.column_stack([np.interp(ts, pt, col) for col in pos.T])
        q /= np.linalg.norm(q, axis=1)[:, None]
        j = np.searchsorted(qt, ts, side='right').clip(1, len(qt)-1)
        a, b = q[j-1], q[j]
        t = ((ts-qt[j-1])/np.maximum(1e-12, qt[j]-qt[j-1])).clip(0, 1)
        b[np.sum(a*b, axis=1) < 0] *= -1
        arc = np.arccos(np.sum(a*b, axis=1).clip(-1, 1))
        mix = a * ((1-t)*np.sinc((1-t)*arc/np.pi))[:, None] + b * (t*np.sinc(t*arc/np.pi))[:, None]
        mix /= np.linalg.norm(mix, axis=1)[:, None]

        def turn(v):
            xyz = mix[:, :3]
            return v + 2*np.cross(xyz, np.cross(xyz, v) + mix[:, 3:]*v)

        samples = np.column_stack((ts, eye, turn((0, 0, -1)), turn((0, 1, 0))))
        yield int(name[3:-1]), seconds, samples.astype('<f')


def cameras(out, res):
    # The world bank uses objects._camera. Compare the renderer-facing result
    # against applying the PC quaternion to the pitched local +Y vector.
    by_area = {}
    out.write(pack('<I', len(res.modules)))
    for module in res.modules:
        res.select(module)
        git = res.get(res.area, 2023)
        shots = [fields(git, i) for i in fields(git).get('cameralist', ())]
        by_area[module] = {s['cameraid']: _camera(s) for s in shots}
        out.write(pack('<I', len(shots)))
        for s in shots:
            w, x, y, z = s['orientation']
            assert x == y == 0
            yaw, p = np.arctan2(z, w)*2, np.radians(s['pitch'])
            eye = np.array(s['position']) + (0, 0, s['height'])
            view = -np.sin(yaw)*np.sin(p), np.cos(yaw)*np.sin(p), -np.cos(p)
            out.write(_camera(s))
            out.write(pack('<7f', *eye, *view, s['fieldofview']))
    return by_area


def check(game, mod, scratch, runner):
    res = Resources(game, mod)
    path = scratch / 'shots.bin'
    with path.open('wb') as out:
        out.write(b'\0'*4)
        write_cinema(out, res, None, localized)
        end = out.tell()
        out.seek(0)
        out.write(pack('<I', end-4))
        out.seek(end)
        effects = table(res, 'videoeffects')
        out.write(pack('<I', len(effects)))
        for e in effects:
            modulate = [float(e[k]) for k in ('modulationred_pc', 'modulationgreen_pc',
                                              'modulationblue_pc', 'saturation_pc')]
            out.write(pack('<4f5i', *(modulate if int(e['enablesaturation']) else [1]*4),
                           *(int(e[k]) for k in ('enablescannoise', 'enableclairvoyance',
                                                 'enableforcesight', 'enableclairvoyancefull', 'enablefury'))))
        by_area = cameras(out, res)
        models, missing = {}, set()
        for scope, ref, _, data in res.effective((2029,)):
            root = fields(data)
            model = root.get('cameramodel')
            if model:
                key = (scope if (model, 2002) in res.module else '', model)
                if key not in models:
                    models[key] = dict((num, (length, samples)) for num, length, samples in
                                       reference_takes(res.get(model, 2002)))
            expected, required = [], set()
            for i in root['entrylist'] + root['replylist']:
                node = fields(data, i)
                angle = node.get('cameraangle', 0)
                if angle == 6:
                    required.add(node['cameraid'])
                if angle == 4:
                    cue = node.get('cameraanimation', -1)
                    number = (cue-1000) % 200 + 1
                    if model and 1000 <= cue < 1600 and number in models[key]:
                        expected.append(models[key][number][0])
                    else:
                        missing.add((scope, ref, cue))
                        expected.append(-1)
            # A global DLG runs in its caller's area. Exercise one real GIT
            # containing its entire placed set; never borrow individual IDs
            # from unrelated areas to make a set appear complete.
            shots = by_area[scope] if scope else {}
            if not scope and required:
                shots = next((area for area in by_area.values() if required <= area.keys()), None)
                assert shots is not None, (ref, required)
            start = out.tell()
            out.write(pack('<12s16sIII', scope.encode(), ref.encode(), len(shots), len(expected), 0))
            for c in shots.values():
                out.write(c)
            out.write(pack(f'<{len(expected)}f', *expected))
            base = out.tell()
            write_talk(out, res, data, localized)
            end = out.tell()
            out.seek(start + 36)
            out.write(pack('<I', end-base))
            out.seek(end)
        out.write(bytes(40))
        for (scope, model), takes in models.items():
            for number, (length, samples) in takes.items():
                out.write(pack('<12s20sIfI', scope.encode(), model.encode(), number, length, len(samples)))
                out.write(samples)
        out.write(bytes(44))
    print(f'{mod or game}: CIN1 {len(models)} rigs; missing authored animation cues '
          f'(scope, dlg, cue): {sorted(missing)}', flush=True)
    subprocess.run([runner, path], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game', type=Path, default=Path.cwd())
    parser.add_argument('--mod', type=Path)
    parser.add_argument('--cc', default=shutil.which('cc') or shutil.which('gcc') or shutil.which('clang'))
    args = parser.parse_args()
    if not args.cc:
        parser.error('Supply --cc with a native C11 compiler or Zig')
    cc = [args.cc]
    if Path(args.cc).stem.lower() == 'zig':
        cc.append('cc')
    with tempfile.TemporaryDirectory(dir=HERE) as tmp:
        tmp = Path(tmp)
        runner = tmp / ('cinema_test.exe' if sys.platform == 'win32' else 'cinema_test')
        subprocess.run([*cc, '-std=c11', '-Wall', '-Wextra', '-Werror', '-I', HERE / 'src',
                        HERE / 'src' / 'cinema.c', HERE / 'src' / 'talks.c', Path(__file__).with_name('cinema_test.c'),
                        '-o', runner, '-lm'], check=True)
        check(args.game, args.mod, tmp, runner)


if __name__ == '__main__':
    main()
