"""Package only the SD-loading executable, original artwork and converter."""
from pathlib import Path
from subprocess import run
from zipfile import ZipFile, ZIP_DEFLATED
import os
import shutil

VERSION = (1, 0, 10)
IMAGE = 'devkitpro/devkitarm@sha256:116afba8df8453961de2936ffab20dd441edf4d682856c1ec8b0e53d7ed0bbf5'
tag = 'v' + '.'.join(map(str, VERSION))
if os.getenv('GITHUB_REF_TYPE') == 'tag' and os.getenv('GITHUB_REF_NAME') != tag:
    raise SystemExit(f'Release tag must match {tag}')
major, minor, patch = VERSION
if minor or not 0 <= patch < 16 or not 0 <= major < 64:
    raise SystemExit('makerom 0.19 requires MAJOR.0.PATCH with MAJOR < 64 and PATCH < 16')

os.chdir(Path(__file__).resolve().parent)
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
command('makerom', '-f', 'cia', '-o', 'build/Deckwalk.cia', '-rsf', 'EbonHawk.rsf',
        '-DROMFS=build/deck-romfs', '-DAPPNAME=Deckwalk', '-DPRODUCT=CTR-H-DKWK', '-DID=0xEB022',
        '-elf', 'build/Deckwalk.elf', '-icon', 'build/deck.smdh', '-banner', 'build/deck.bnr',
        '-ver', str(major * 1024 + patch))

files = {
    '3ds/Deckwalk/Deckwalk.3dsx': 'build/Deckwalk.3dsx',
    'cias/Deckwalk.cia': 'build/Deckwalk.cia',
    'prepare.cmd': 'prepare.cmd',
    'README.md': '.github/README.md',
    'tools/typography.py': 'typography.py',
    'tools/pack.py': 'pack.py',
    'tools/module.py': 'module.py',
    'tools/resources.py': 'resources.py',
    'tools/medical.py': 'medical.py',
    'tools/party.py': 'party.py',
    'tools/gear.py': 'gear.py',
    'tools/language.py': 'language.py',
    'tools/prompts.py': 'prompts.py',
    'tools/battle.py': 'battle.py',
    'tools/fighters.py': 'fighters.py',
    'tools/stages.py': 'stages.py',
    'tools/campaign.py': 'campaign.py',
    'tools/story.py': 'story.py',
    'tools/ui.py': 'ui.py',
    **{p.as_posix(): p for p in notices},
}
for tool in ('plot', 'creation', 'objects', 'members', 'effects', 'talks', 'cast', 'cinema', 'logbook',
             'sheets', 'skirmish', 'swoop', 'turret', 'pazaak', 'movies', 'soundtrack'):
    files[f'tools/{tool}.py'] = f'{tool}.py'
with ZipFile('build/Deckwalk.zip', 'w', compression=ZIP_DEFLATED) as archive:
    for destination, source in files.items():
        path = Path(source)
        if path.is_symlink() or path.stat().st_size > 4 * 1024 * 1024:
            raise SystemExit(f'Unexpected public file: {source}')
        archive.write(path, destination)
shutil.move('build/Deckwalk.zip', 'Deckwalk.zip')
print('Deckwalk.zip built without game data. Keep EbonHawk.cia, EbonHawk.3dsx and converted assets private.')
