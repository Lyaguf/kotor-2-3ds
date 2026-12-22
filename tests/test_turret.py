"""Exercise the native turret runtime against locally installed PC resources."""
import argparse
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE / 'tools'))
from pack import decode
from resources import Resources
from story import localized
from turret import write_turret


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game', type=Path, default=Path.cwd())
    parser.add_argument('--mod', type=Path)
    parser.add_argument('--cc', default=shutil.which('cc') or shutil.which('gcc') or shutil.which('clang'))
    args = parser.parse_args()
    if not args.cc:
        parser.error('Supply --cc with a native C11 compiler or Zig')
    compiler = [args.cc]
    if Path(args.cc).stem.lower() == 'zig':
        compiler.append('cc')
    with tempfile.TemporaryDirectory(dir=HERE) as tmp:
        scratch = Path(tmp)
        runner = scratch / ('turret.exe' if sys.platform == 'win32' else 'turret')
        subprocess.run([*compiler, '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
                        Path(__file__).with_name('turret_test.c'), '-lm', '-o', runner], check=True)
        res = Resources(args.game, args.mod)
        archive = scratch / 'turret.dat'
        with archive.open('wb') as out:
            out.write(b'prefix!')
            write_turret(out, res, decode, localized)
            out.write(b'end')
        assert res.area == '001ebo'
        subprocess.run([runner, archive], check=True)


if __name__ == '__main__':
    main()
