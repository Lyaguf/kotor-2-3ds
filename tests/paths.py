"""Compile a named quest scenario and run it against a test_campaign archive."""
from pathlib import Path
import argparse
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parents[1]
DEFAULT = HERE / 'build/qa11'
SOURCES = 'plot creation world area commands progression engine ncs talks effects members director cinema'.split()
# These drivers also supply chapters to the linked campaign run.
CHAPTERS = ('tutorial', 'telos', 'dxun', 'council', 'boarding', 'finale')


def prepare_walkmeshes(resources, archive):
    from stages import _floors, _layout, _visibility

    for module in ('001ebo', '101per'):
        resources.select(module)
        rooms = _layout(resources)
        _, cells = _floors(resources, rooms, _visibility(resources, rooms))
        cells.tofile(archive.with_suffix(f'.{module}.nav'))


def prepare(game, mod, folder, variant):
    from test_campaign import Resources, decode, dialog_text, story_archive
    from pazaak import write_pazaak
    from sheets import write_sheets
    from skirmish import write_skirmish
    from swoop import write_swoop
    from turret import write_turret

    archive = folder / (variant + '.plt')
    story_archive(game, mod, archive)
    resources = Resources(game, mod)
    for suffix, writer in (('.cards', write_pazaak), ('.sheets', write_sheets),
                           ('.skirmish', write_skirmish),
                           ('.swoop', write_swoop), ('.turret', write_turret)):
        with archive.with_suffix(suffix).open('wb') as out:
            writer(out, resources, decode, dialog_text)
    prepare_walkmeshes(resources, archive)


def scenario_sources(case):
    sources = SOURCES + (['skirmish', 'sheets'] if case in ('tutorial', 'peragus', 'telos', 'campaign', 'bash') else [])
    if case == 'bash':
        sources.append('nav')
    sources = ['src/' + name for name in sources]
    if case in ('peragus', 'telos', 'campaign'):
        sources.append('tests/peragus')
    if case in ('den', 'telos', 'dxun', 'campaign'):
        sources.append('tests/matches')
    if case in ('telos', 'dxun', 'campaign'):
        sources.append('tests/voyage')
    if case == 'campaign':
        sources.extend('tests/quests_' + part for part in CHAPTERS)
        sources.extend(('tests/voyage_dan', 'tests/voyage_ond', 'tests/voyage_nar'))
    if case == 'swoop':
        sources.append('tests/swoop_driver')
    return sources + ['tests/paths', f'tests/quests_{case}']


def run(case, cc, folder, version, trace):
    compiler = [cc, 'cc'] if Path(cc).stem.lower() == 'zig' else [cc]
    if case in CHAPTERS:
        compiler.append(f'-Dcases={case}Cases')
    runner = folder / (f'quests_{case}' + ('.exe' if sys.platform == 'win32' else ''))
    subprocess.run([*compiler, '-std=c11', '-O1', '-UNDEBUG', '-Wall', '-Wextra', '-Werror', '-I', HERE / 'src',
                    *(HERE / (name + '.c') for name in scenario_sources(case)),
                    '-o', runner, '-lm'], check=True)
    for variant in (['vanilla', 'restored'] if version == 'both' else [version]):
        subprocess.run([runner, (folder / (variant+'.plt')).resolve(), variant, *(['trace'] if trace else [])], cwd=HERE, check=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    cases = sorted(p.stem.removeprefix('quests_') for p in (HERE / 'tests').glob('quests_*.c'))
    parser.add_argument('case', choices=['all', *cases])
    parser.add_argument('--game', type=Path, help='Rebuild scenario archives from this PC installation')
    parser.add_argument('--mod', type=Path, help='TSLRCM installation for the restored archive')
    zig = DEFAULT / 'tools/ziglang/zig.exe'
    parser.add_argument('--cc', type=Path, default=zig if zig.exists() else shutil.which('cc') or shutil.which('clang') or shutil.which('zig'))
    parser.add_argument('--folder', type=Path, default=DEFAULT)
    parser.add_argument('--version', choices=['vanilla', 'restored', 'both'], default='both')
    parser.add_argument('--trace', action='store_true')
    args = parser.parse_args()
    if not args.cc:
        parser.error('Specify --cc with a C11 compiler or Zig')
    if args.mod and not args.game:
        parser.error('--mod requires --game')
    if args.game:
        if args.version != 'vanilla' and not args.mod:
            parser.error('Specify --mod for restored content or use --version vanilla')
        args.folder.mkdir(parents=True, exist_ok=True)
        for version in ('vanilla', 'restored'):
            if args.version in (version, 'both'):
                prepare(args.game, args.mod if version == 'restored' else None, args.folder, version)
    for case in cases if args.case == 'all' else [args.case]:
        run(case, args.cc, args.folder, args.version, args.trace)
