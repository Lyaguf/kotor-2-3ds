"""Exercise native tactical combat against a small PLT2 made from installed PC data."""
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
from members import rules
from objects import write_template
from pack import decode
from plot import actions, script, write_tables
from creation import write_creation
from resources import Resources
from skirmish import write_skirmish
from story import localized


def fixture(res, out):
    directory = {}

    def add(kind, name, writer, *args):
        start = out.tell()
        writer(out, *args)
        directory[kind, name] = start, out.tell() - start

    declarations = actions(res)
    out.write(bytes(16))
    for number, sig in sorted(declarations.values()):
        out.write(pack('<20s', sig.encode()))
    write_tables(out, res)
    add(1, 'dialog', lambda f: f.write(res.tlk))
    add(1, 'creation', write_creation, res)
    add(1, 'members', lambda f: f.write(rules(res)))
    add(1, 'effects', write_effects, res)
    add(3, 'skirmish', write_skirmish, res, decode, localized)
    res.select('101per')
    for name in ('w_blaste_01', 'g_i_medeqpmnt01', 'mininglaser', 'g_i_crhide015'):
        add(2025, name, write_template, res, localized, name, 2025, res.get(name, 2025))
    for name in ('k_sup_healing', 'k_sp1_generic'):
        add(2010, name, lambda f: f.write(script(res.get(name, 2010), declarations)))
    index = out.tell()
    for (kind, name), (offset, length) in sorted(directory.items()):
        out.write(pack('<I12s32sII', kind, b'', name.encode(), offset, length))
    end = out.tell()
    out.seek(0)
    out.write(pack('<4s3I', b'PLT2', end, index, len(directory)))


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
        runner = tmp / ('skirmish_test.exe' if sys.platform == 'win32' else 'skirmish_test')
        sources = ('plot', 'creation', 'world', 'engine', 'area', 'progression', 'commands', 'members', 'effects', 'ncs')
        subprocess.run([*cc, '-std=gnu11', '-O1', '-Wall', '-Wextra', '-I', HERE / 'src',
                        *(HERE / 'src' / (name + '.c') for name in sources), Path(__file__).with_name('skirmish_test.c'),
                        '-lm', '-o', runner], check=True)
        for mod in ([None, args.mod] if args.mod else [None]):
            path = tmp / 'skirmish.dat'
            with path.open('wb') as out:
                fixture(Resources(args.game, mod), out)
            subprocess.run([runner, path], check=True)


if __name__ == '__main__':
    main()
