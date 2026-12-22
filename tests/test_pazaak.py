"""Run from the PC game folder, optionally supplying --game, --mod and --cc."""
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
from module import fields, table
from pack import decode
from pazaak import write_pazaak
from resources import Resources
from story import localized


def opponents(res):
    # The Den and Atton pass their decks to an action script via DLG. Other
    # opponents compile the deck number into an NCS CONSTI before action 364.
    result = {}
    for module, name in [(None, 'atton'), ('003ebo', 'attt3'), ('303nar', 'champ'),
                         ('306nar', 'champ'), ('306nar', 'geredi'), ('306nar', 'dahnis'),
                         ('306nar', 'drdplay')]:
        if module:
            res.select(module)
        data = res.get(name, 2029)
        root = fields(data)
        for i in (*root['entrylist'], *root['replylist']):
            record = fields(data, i)
            if record.get('script', '').startswith('a_playpazaak'):
                result.setdefault(name, set()).add(record.get('actionparam1', 0))
    direct = {'207tel': ('k_paz_mebla', 'a_play_pazak'), '503ond': ('a_pazaak_play',),
              '601dan': ('a_pato_pazaak',), '202tel': ('k_ptar_paztutor', 'k_ptar_pazup')}
    for module, scripts in direct.items():
        res.select(module)
        for name in scripts:
            data = res.get(name, 2010)
            for n in re.findall(rb'\x04\x03(.{4})\x05\x00\x01\x6c\x05', data, re.DOTALL):
                result.setdefault(name, set()).add(int.from_bytes(n, 'big'))
    assert {'atton', 'champ', 'geredi', 'dahnis', 'drdplay', 'k_paz_mebla', 'a_play_pazak',
            'a_pazaak_play', 'a_pato_pazaak'} <= result.keys(), result
    res.select('001ebo')
    return result


def template(code):
    # Independent mapping via the UTI-facing model variation order.
    if code[0] in '+-*':
        return {'*': 0, '+': 6, '-': 12}[code[0]] + int(code[1:])
    return {'vv': 19, '$$': 20, 'tt': 21, 'f1': 22, 'f2': 23}[code]


def check(game, mod, scratch, runner):
    res = Resources(game, mod)
    found = opponents(res)
    rows = table(res, 'pazaakdecks')
    assert all(0 <= n < len(rows) for ids in found.values() for n in ids)
    ids = {}
    for i in range(1, 24):
        card = fields(res.get(f'g_i_pazcard_{i:03d}', 2025))
        ids[card['modelvariation']] = i
    path = scratch / 'pazaak.dat'
    with path.open('wb') as out:
        out.write(pack('<I', len(rows)))
        for row in rows:
            out.write(bytes(ids[template(row[f'card{i}'])] for i in range(10)))
        write_pazaak(out, res, decode, localized)
    print(f'{mod or game}: {found}', flush=True)
    subprocess.run([runner, path], check=True)


def main():
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument('--game', type=Path, default=Path.cwd())
    args.add_argument('--mod', type=Path)
    args.add_argument('--cc', default=shutil.which('cc') or shutil.which('gcc') or shutil.which('clang'))
    options = args.parse_args()
    if not options.cc:
        args.error('Supply --cc with a native C11 compiler or Zig')
    cc = [options.cc]
    if Path(options.cc).stem.lower() == 'zig':
        cc.append('cc')
    with tempfile.TemporaryDirectory(dir=HERE) as tmp:
        scratch = Path(tmp)
        runner = scratch / ('pazaak.exe' if sys.platform == 'win32' else 'pazaak')
        subprocess.run([*cc, '-std=c11', '-Wall', '-Wextra', '-Werror', '-O1',
                        Path(__file__).with_name('pazaak_test.c'), '-o', runner], check=True)
        check(options.game, options.mod, scratch, runner)


if __name__ == '__main__':
    main()
