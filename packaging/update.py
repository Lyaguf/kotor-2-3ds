"""Download only the latest Deckwalk update CIA. Requires Python 3.10+, no extra packages."""
import argparse
import hashlib
import json
from pathlib import Path
import sys
from tempfile import NamedTemporaryFile
from urllib.request import Request, urlopen

REPO = 'Lyaguf/kotor-2-3ds'
NAME = 'Deckwalk-Update.cia'


def download(folder):
    request = Request(f'https://api.github.com/repos/{REPO}/releases/latest',
                      headers={'Accept': 'application/vnd.github+json', 'User-Agent': 'Deckwalk-Updater'})
    with urlopen(request, timeout=30) as response:
        release = json.load(response)
    tag = release['tag_name']
    asset = next((a for a in release['assets'] if a['name'] == NAME), None)
    if not asset:
        raise ValueError(f'{tag} has no update CIA. No base installer was downloaded.')
    digest = asset.get('digest') or ''
    size = asset['size']
    if not digest.startswith('sha256:') or not 0 < size <= 4 * 1024 * 1024:
        raise ValueError('Missing SHA-256 or unexpected patch size.')
    destination = folder / NAME
    if destination.is_file() and destination.stat().st_size == size:
        if 'sha256:' + hashlib.sha256(destination.read_bytes()).hexdigest() == digest:
            print(f'Already downloaded {tag}: {destination}')
            return
    print(f'Downloading {NAME} {tag} ({size / 1024:.0f} KiB) ...')
    url = f'https://github.com/{REPO}/releases/download/{tag}/{NAME}'
    with urlopen(url, timeout=60) as response:
        data = response.read(size + 1)
    if len(data) != size or 'sha256:' + hashlib.sha256(data).hexdigest() != digest:
        raise ValueError('Incomplete download or SHA-256 mismatch. Existing files were not replaced.')
    out = NamedTemporaryFile(dir=folder, suffix='.part', delete=False)
    temp = Path(out.name)
    try:
        with out:
            out.write(data)
        temp.replace(destination)
    finally:
        temp.unlink(missing_ok=True)
    print(f'Verified {tag}: {destination}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path, nargs='?', default=Path(__file__).resolve().parent,
                        help='destination folder, e.g. the SD card root (default: beside this script)')
    args = parser.parse_args()
    try:
        download(args.folder)
    except (OSError, ValueError, KeyError) as error:
        sys.exit(f'Update failed: {error}')
    print('Install Deckwalk-Update.cia with FBI. Keep the original Deckwalk app and launch its HOME icon.')


if __name__ == '__main__':
    main()
