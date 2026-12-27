"""Package only the SD-loading executable, original artwork and converter."""
from pathlib import Path
from subprocess import run
from zipfile import ZipFile, ZIP_DEFLATED
import os
import re
import shutil
import sys

VERSION = (1, 0, 12)
IMAGE = 'devkitpro/devkitarm@sha256:116afba8df8453961de2936ffab20dd441edf4d682856c1ec8b0e53d7ed0bbf5'

def version(tag):
    match = re.fullmatch(r'v(0|[1-9][0-9]?)\.0\.(0|[1-9][0-9]?)', tag)
    if match:
        major, patch = map(int, match.groups())
        if major < 64 and patch < 16:
            return major, 0, patch
    return None


if sys.argv[1:] == ['--next-tag']:
    # makerom 0.19 permits only four patch bits and no minor version.
    latest = max((v for line in sys.stdin if (v := version(line.strip()))), default=(0, 0, 0))
    major, _, patch = latest
    following = (major + 1, 0, 0) if patch == 15 else (major, 0, patch + 1)
    if following[0] >= 64:
        raise SystemExit('No higher makerom version available')
    print('v' + '.'.join(map(str, max(VERSION, following))))
    sys.exit()

tag = os.getenv('DECKWALK_TAG')
if os.getenv('GITHUB_REF_TYPE') == 'tag':
    tag = os.environ['GITHUB_REF_NAME']
selected = version(tag) if tag else VERSION
if not selected or selected < VERSION:
    raise SystemExit(f'Expected vMAJOR.0.PATCH >= v{".".join(map(str, VERSION))} with MAJOR < 64 and PATCH < 16')
major, _, patch = selected

os.chdir(Path(__file__).resolve().parents[1])
shader_dir = Path('build/deck-romfs')
shader_dir.mkdir(parents=True, exist_ok=True)
notices = (Path('LICENSE'), Path('notices/Runtime.txt'), Path('notices/COPYING.NEWLIB'))
allowed = {'scene.shbin', *(p.name for p in notices)}
if shader_dir.is_symlink() or any(p.name not in allowed or not p.is_file() or p.is_symlink() for p in shader_dir.iterdir()):
    raise SystemExit('Refusing to package unexpected files in build/deck-romfs')
for notice in notices:
    if notice.is_symlink():
        raise SystemExit(f'Unexpected link: {notice}')
    shutil.copyfile(notice, shader_dir / notice.name)


def command(*args):
    run(args, check=True)


command('bannertool', 'makesmdh', '-s', 'Deckwalk', '-l', 'Deckwalk - RPG Engine',
        '-p', 'Homebrew', '-i', 'menu/deck-icon.png', '-o', 'build/deck.smdh')
command('bannertool', 'makebanner', '-i', 'menu/deck-banner.png', '-a', 'menu/chime.wav',
        '-o', 'build/deck.bnr')
command('docker', 'run', '--rm', '-v', f'{Path.cwd()}:/project', '-w', '/project', IMAGE, 'make', 'public')
number = major * 1024 + patch
program = ('-DAPPNAME=Deckwalk', '-DPRODUCT=CTR-H-DKWK', '-DID=0xEB022',
           '-elf', 'build/Deckwalk.elf', '-ver', str(number))
base = Path('packaging/EbonHawk.rsf')
command('makerom', '-f', 'cia', '-o', 'build/Deckwalk.cia', '-rsf', base,
        '-DROMFS=build/deck-romfs', '-icon', 'build/deck.smdh', '-banner', 'build/deck.bnr', *program)

# A 0004000E update keeps the installed 00040000 application, including its
# shader, notices and HOME Menu assets. Never stage a game's RomFS here.
spec = base.read_text()
category = '  Category: Application\n'
romfs = 'RomFs:\n  RootPath: "$(ROMFS)"\n'
if any(spec.count(field) != 1 for field in (category, romfs, 'RemasterVersion: 0')):
    raise SystemExit('Unexpected base title layout; cannot safely create the update')
update = Path('build/deck-update.rsf')
update.write_text(spec.replace(category, '  Category: Patch\n  TargetCategory: Application\n')
                  .replace(romfs, '').replace('RemasterVersion: 0', f'RemasterVersion: {number}'))
command('makerom', '-f', 'cia', '-o', 'build/Deckwalk-Update.cia', '-rsf', update, *program)

files = {
    '3ds/Deckwalk/Deckwalk.3dsx': 'build/Deckwalk.3dsx',
    'cias/Deckwalk.cia': 'build/Deckwalk.cia',
    'prepare.cmd': 'prepare.cmd',
    'update.py': 'packaging/update.py',
    'README.md': '.github/README.md',
    **{p.as_posix(): p for p in notices},
}
for tool in ('typography', 'pack', 'module', 'resources', 'medical', 'party', 'gear', 'language', 'prompts',
             'battle', 'fighters', 'stages', 'campaign', 'story', 'ui', 'plot', 'creation', 'objects',
             'members', 'effects', 'talks', 'cast', 'cinema', 'logbook', 'sheets', 'skirmish', 'swoop',
             'turret', 'pazaak', 'movies', 'soundtrack'):
    files[f'tools/{tool}.py'] = f'tools/{tool}.py'
with ZipFile('build/Deckwalk.zip', 'w', compression=ZIP_DEFLATED) as archive:
    for destination, source in files.items():
        path = Path(source)
        if path.is_symlink() or path.stat().st_size > 4 * 1024 * 1024:
            raise SystemExit(f'Unexpected public file: {source}')
        archive.write(path, destination)
shutil.move('build/Deckwalk.zip', 'Deckwalk.zip')
print('Deckwalk.zip built without game data. Keep EbonHawk.cia, EbonHawk.3dsx and converted assets private.')
