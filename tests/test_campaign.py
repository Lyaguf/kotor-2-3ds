"""Exercise the game scripts, journal hooks, level handoffs and native saves."""
import argparse
from pathlib import Path
import shutil
from struct import pack
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
from cinema import write_cinema
from pack import decode
from plot import write_plot
from resources import Resources
from story import dialog_text


def story_archive(game, mod, path):
    res = Resources(game, mod)
    with path.open('wb') as out:
        write_plot(out, res, decode, dialog_text, games=False)
        start = out.tell()
        out.write(bytes(4))
        write_cinema(out, res, decode, dialog_text)
        size = out.tell() - start - 4
        out.seek(start)
        out.write(pack('<I', size))


def build(cc, runner):
    sources = 'plot creation world area commands progression engine ncs talks effects members director cinema'.split()
    compiler = [cc, 'cc'] if Path(cc).stem.lower() == 'zig' else [cc]
    subprocess.run([*compiler, '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror', '-I', HERE,
                    *(HERE / (name + '.c') for name in sources), HERE / 'tests/campaign_test.c',
                    '-o', runner, '-lm'], check=True)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--game', type=Path, default=HERE.parent)
    p.add_argument('--mod', type=Path)
    p.add_argument('--cc', default=shutil.which('cc') or shutil.which('gcc') or shutil.which('clang'))
    args = p.parse_args()
    if not args.cc:
        p.error('Specify --cc with a C11 compiler or Zig')
    with tempfile.TemporaryDirectory(dir=HERE) as tmp:
        directory = Path(tmp)
        runner = directory / ('campaign.exe' if sys.platform == 'win32' else 'campaign')
        build(args.cc, runner)
        for mod in (None, args.mod) if args.mod else (None,):
            archive = directory / 'plot.dat'
            story_archive(args.game, mod, archive)
            for command in ('check', 'areas'):
                subprocess.run([runner, archive, command], check=True)


if __name__ == '__main__':
    main()
