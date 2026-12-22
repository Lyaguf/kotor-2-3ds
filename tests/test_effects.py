"""Exercise the installed PC effect rules, NCS programs and DLG arguments."""
import argparse
from pathlib import Path
import shutil
from struct import pack
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE / 'tools'))
from effects import write_effects
from module import fields, table
from plot import actions, script
from resources import Resources


def fixture(res, out):
    write_effects(out, res)
    declarations = actions(res)
    for number, sig in sorted(declarations.values()):
        out.write(pack('<20s', sig.encode()))
    powers = table(res, 'spells')
    out.write(pack('<I', len(powers)))
    for row in powers:
        out.write(pack('<60sI', row['impactscript'].encode(), int(row['forcepoints'] or 0)))
    # The second action of the Twin Suns scene uses the B parameters, and
    # passes a different creature by tag, not the dialogue owner.
    res.select('306nar')
    dlg = res.get('301twin', 2029)
    action = next(node for idx in fields(dlg)['entrylist'] for node in [fields(dlg, idx)]
                  if node.get('script2') == 'a_speed_set')
    out.write(pack('<20s64s5I', action['script2'].encode(), action['actionparamstrb'].encode(),
                   *(action[f'actionparam{i}b'] for i in range(1, 6))))
    refs = (action['script2'], 'a_healplayer', 'a_forcepointheal', 'a_swapimplant',
            'a_don_spacesuit', 'a_doff_disguise', powers[64]['impactscript'], powers[8]['impactscript'],
            'a_run_atton')
    out.write(pack('<I', len(refs)))
    for ref in refs:
        if ref == 'a_run_atton':
            res.select('904mal')
        code = script(res.get(ref, 2010), declarations)
        out.write(pack('<20sI', ref.encode(), len(code)) + code)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game', type=Path, default=Path.cwd())
    parser.add_argument('--mod', type=Path)
    parser.add_argument('--cc', default=shutil.which('cc') or shutil.which('gcc') or shutil.which('clang'))
    args = parser.parse_args()
    if not args.cc:
        parser.error('Supply --cc with a native C11 compiler (or Zig executable)')
    cc = [args.cc]
    if Path(args.cc).stem.lower() == 'zig':
        cc.append('cc')
    with tempfile.TemporaryDirectory(dir=HERE) as tmp:
        tmp = Path(tmp)
        runner = tmp / ('effects_test.exe' if sys.platform == 'win32' else 'effects_test')
        subprocess.run([*cc, '-std=c11', '-Wall', '-Wextra', '-Werror', '-I', HERE / 'src',
                        HERE / 'src' / 'ncs.c', HERE / 'src' / 'effects.c', Path(__file__).with_name('effects_test.c'),
                        '-o', runner, '-lm'], check=True)
        for mod in ([None, args.mod] if args.mod else [None]):
            path = tmp / 'effects.dat'
            with path.open('wb') as out:
                fixture(Resources(args.game, mod), out)
            print(mod or args.game, flush=True)
            subprocess.run([runner, path], check=True)


if __name__ == '__main__':
    main()
