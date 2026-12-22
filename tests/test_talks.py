"""Pack the installed DLGs and check their native views and interactive paths."""
import argparse
from pathlib import Path
import shutil
from struct import Struct
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE / 'tools'))
from module import fields, uint
from resources import Resources
from story import localized
from talks import write_talk


# Exercise the game as installed, including global KEY and override-only DLGs,
# and each module's own version of a repeated resource name.
def dialogues(res):
    for key in sorted(res.keys.keys() | res.overrides.keys()):
        if key[1] == 2029:
            if key in res.module:
                for name in res.modules:
                    res.select(name)
                    if key not in res.module:
                        break
            yield 'global', key[0], res.get(*key)
    for name in res.modules:
        res.select(name)
        for key in sorted(res.module):
            if key[1] == 2029:
                yield name, key[0], res.get(*key)


# Independent of the binary format: take a reference fingerprint from the GFF
# to check that the C API returns every subtitle and original list index in order.
def expected(data, tlk, root):
    fingerprint = 0
    for group in ('entrylist', 'replylist'):
        for i in root[group]:
            n = fields(data, i)
            pos = n['text']
            size = len(localized(data, pos, tlk).encode())
            for value in (uint(data, pos+4), size, n.get('cameraid', 0xffffffff), len(n.get('animlist', ()))):
                fingerprint = (fingerprint * 31 + value) & 0xffffffff
    return fingerprint


def check(game, mod, scratch, runner):
    res = Resources(game, mod)
    path = scratch / 'dialogues.dat'
    frame = Struct('<40s5I')
    peak = 0
    with path.open('wb') as out:
        for module, ref, data in dialogues(res):
            key = f'{module}/{ref}'.encode()
            assert len(key) < 40
            root = fields(data)
            start = out.tell()
            out.seek(frame.size, 1)
            try:
                write_talk(out, res, data, localized)
            except Exception as exc:
                raise ValueError(f'Could not pack {module}/{ref}') from exc
            end = out.tell()
            length = end - start - frame.size
            peak = max(peak, length)
            out.seek(start)
            out.write(frame.pack(key, length, len(root['entrylist']), len(root['replylist']),
                                 len(root['startinglist']), expected(data, res.tlk, root)))
            out.seek(end)
    print(f'{mod or game}: largest graph {peak:,} bytes', flush=True)
    subprocess.run([runner, path], check=True)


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
        runner = tmp / ('talks_test.exe' if sys.platform == 'win32' else 'talks_test')
        subprocess.run([*cc, '-std=c11', '-Wall', '-Wextra', '-Werror', '-I', HERE / 'src',
                        HERE / 'src' / 'talks.c', Path(__file__).with_name('talks_test.c'), '-o', runner], check=True)
        check(args.game, args.mod, tmp, runner)


if __name__ == '__main__':
    main()
