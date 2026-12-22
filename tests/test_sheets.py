"""Run native campaign-sheet input against the installed 001EBO and 202TEL data."""
import argparse
from pathlib import Path
import shutil
from struct import pack
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE / 'tools'))
from pack import decode
from plot import write_plot
from resources import Resources
from sheets import write_sheets
from story import localized


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game', type=Path, default=Path.cwd())
    parser.add_argument('--mod', type=Path)
    parser.add_argument('--cc', default=shutil.which('cc') or shutil.which('gcc') or shutil.which('clang'))
    args = parser.parse_args()
    if not args.cc:
        parser.error('Supply --cc with a C11 compiler or Zig')
    compiler = [args.cc]
    if Path(args.cc).stem.lower() == 'zig':
        compiler.append('cc')
    sources = 'plot creation world engine area progression commands ncs talks members effects skirmish'.split()
    with tempfile.TemporaryDirectory(dir=HERE/'tests') as tmp:
        runner = Path(tmp)/('sheets.exe' if sys.platform == 'win32' else 'sheets')
        subprocess.run([*compiler, '-std=gnu11', '-O1', '-Wall', '-Wextra', '-I', HERE / 'src',
                        *(HERE/'src'/(name+'.c') for name in sources), HERE/'tests'/'sheets_test.c',
                        '-o', runner, '-lm'], check=True)
        asset = Path(tmp)/'sheets.dat'
        for mod in ([None, args.mod] if args.mod else [None]):
            resources = Resources(args.game, mod)
            resources.modules = ['001ebo', '202tel']
            with asset.open('w+b') as out:
                out.write(bytes(4))
                write_sheets(out, resources, decode, localized)
                end = out.tell()
                out.seek(0)
                out.write(pack('<I', end-4))
                out.seek(end)
                write_plot(out, resources, decode, localized, games=False)
            subprocess.run([runner, asset], check=True)


if __name__ == '__main__':
    main()
