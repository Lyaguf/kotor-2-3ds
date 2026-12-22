"""Run the party action host against installed templates, stores and NCS scripts."""
import argparse
from pathlib import Path
import shutil
from struct import pack
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE / 'tools'))
from members import rules
from module import fields, table
from objects import WorldObject, write_template
from plot import actions, script
from resources import Resources
from story import localized


SCRIPTS = ('a_add3cfd', 'a_addatton', 'a_makejedi', 'a_givespikes', 'a_ia_use_comspk',
           'a_givecredits', 'a_takecredits', 'c_chkcredits', 'a_influence_inc',
           'c_influence_gt', 'a_setinfluence', 'a_adjust_str', 'a_mod_ref_save',
           'a_addforcepoints', 'c_ac_str_gt', 'c_sc_per_gt', 'a_pc_jedi')


def fixture(res, out):
    data = rules(res)
    out.write(pack('<I', len(data)) + data)
    declarations = actions(res)
    for number, sig in sorted(declarations.values()):
        out.write(pack('<20s', sig.encode()))
    out.write(pack('<I', len(SCRIPTS)))
    for ref in SCRIPTS:
        data = script(res.get(ref, 2010), declarations)
        out.write(pack('<20sI', ref.encode(), len(data)) + data)
    # Use the same class and feat progression as character generation, without
    # requiring an installed save or guessing stats for a nonexistent PC UTC.
    pc = WorldObject()
    pc.type, pc.race, pc.level, pc.alignment = 1, 6, 1, 50
    classes = table(res, 'classes')
    pc.classes[0] = next(i for i, row in enumerate(classes) if row['label'] == 'jedisentinel')
    pc.levels[0] = 1
    cls = classes[pc.classes[0]]
    pc.stats[:] = [int(cls[k]) for k in ('str', 'dex', 'con', 'int', 'wis', 'cha')]
    pc.hp = pc.maxHP = int(cls['hitdie']) + pc.stats[2] // 2 - 5
    pc.fp = pc.maxFP = int(cls['forcedie']) + pc.stats[4] // 2 + pc.stats[5] // 2 - 10
    pc.skills[4] = 4
    saves = table(res, cls['savingthrowtable'])[0]
    pc.saves[:] = [int(saves[k]) for k in ('fortsave', 'refsave', 'willsave')]
    for i, row in enumerate(table(res, 'feat')):
        if row[cls['featstable'] + '_granted'] == '1':
            pc.feats[i // 32] |= 1 << (i % 32)
    out.write(pc)
    telos = next(row for row in table(res, 'plot') if row['label'] == 'telos_plot_base_xp')
    out.write(pack('<ii', int(telos['xp']), int(table(res, 'spells')[4]['forcepoints'])))
    templates = {}

    def collect(ref, kind):
        if (ref, kind) in templates:
            return
        raw = res.get(ref, kind)
        templates[ref, kind] = raw
        root = fields(raw)
        for name, key in [('equip_itemlist', 'equippedres'), ('itemlist', 'inventoryres')]:
            for i in root.get(name, ()):
                collect(fields(raw, i)[key], 2025)

    for ref in ('p_t3m4', 'c_drdastro001', 'p_atton', 'p_baodur', 'p_remote', 'p_kreia'):
        collect(ref, 2027)
    for ref in ('g_i_progspike01', 'g_i_credits005', 'g_w_lghtsbr01', 'a_belt_15', 'compont_00001'):
        collect(ref, 2025)
    res.select('202tel')
    collect('m_202_001', 2051)
    out.write(pack('<I', len(templates)))
    for (ref, kind), raw in templates.items():
        write_template(out, res, localized, ref, kind, raw)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game', type=Path, default=Path.cwd())
    parser.add_argument('--mod', type=Path)
    parser.add_argument('--cc', default=shutil.which('cc') or shutil.which('gcc') or shutil.which('clang'))
    args = parser.parse_args()
    if not args.cc:
        parser.error('Supply --cc with a C11 compiler or Zig')
    cc = [args.cc]
    if Path(args.cc).stem.lower() == 'zig':
        cc.append('cc')
    with tempfile.TemporaryDirectory(dir=HERE) as tmp:
        runner = Path(tmp) / ('members.exe' if sys.platform == 'win32' else 'members')
        subprocess.run([*cc, '-std=c11', '-Wall', '-Wextra', '-Werror', '-I', HERE / 'src',
                        HERE / 'src' / 'ncs.c', HERE / 'src' / 'members.c', Path(__file__).with_name('members_test.c'),
                        '-o', runner, '-lm'], check=True)
        path = Path(tmp) / 'members.dat'
        for mod in ([None, args.mod] if args.mod else [None]):
            with path.open('wb') as out:
                fixture(Resources(args.game, mod), out)
            print(mod or args.game, flush=True)
            subprocess.run([runner, path], check=True)


if __name__ == '__main__':
    main()
