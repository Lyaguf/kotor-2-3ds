"""Validate the installed NCS corpus and execute selected scripts in the C VM."""
import argparse
from pathlib import Path
import re
import shutil
from struct import pack
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE / 'tools'))
from resources import Resources


def signatures(res):
    # Parse the declarations, not the action numbers in the comments. The latter
    # include old numbering and gaps. Ignore commas inside default vectors.
    types = dict(zip('void int float object string vector action effect event location talent INT OBJECT_ID'.split(),
                     'xifosvaetluio'))
    source = re.sub(r'//.*', '', res.get('nwscript', 2009).decode('latin1'))
    for result, args in re.findall(r'(?m)^\s*(\w+)\s+\w+\s*\(([^()]*)\)\s*;', source):
        params = re.sub(r'\[.*?\]', '', args).split(',')
        yield (types[result] + ''.join(types[a.split()[0]] for a in params if a.strip())).encode()


def check(game, mod, scratch, runner):
    res = Resources(game, mod)
    corpus = scratch / 'ncs.dat'
    with corpus.open('wb') as out:
        table = list(signatures(res))
        out.write(pack('<I', len(table)))
        for sig in table:
            out.write(pack('<I', len(sig)) + sig)
        for module, name, _, data in res.effective({2010}):
            key = f'{module}/{name}'.encode()
            assert len(key) < 40
            out.write(pack('<40sI', key, len(data)))
            out.write(data)
    print(mod or game, flush=True)
    subprocess.run([runner, corpus, 'tslrcm' if mod else 'vanilla'], check=True)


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
        runner = tmp / ('ncs_test.exe' if sys.platform == 'win32' else 'ncs_test')
        subprocess.run([*cc, '-std=c11', '-Wall', '-Wextra', '-Werror', '-I', HERE / 'src',
                        HERE / 'src' / 'ncs.c', Path(__file__).with_name('ncs_test.c'), '-o', runner], check=True)
        check(args.game, None, tmp, runner)
        if args.mod:
            check(args.game, args.mod, tmp, runner)


if __name__ == '__main__':
    main()
