"""Exercise the journal and SD save pairs in an isolated host directory."""
import argparse
from io import BytesIO
from pathlib import Path
import shutil
from struct import pack, unpack_from
import subprocess
import sys
import tempfile
from zlib import crc32

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE / 'tools'))
from logbook import write_logbook
from module import fields, table
from resources import Resources
from story import localized


def fixture(res, path):
    out = BytesIO()
    write_logbook(out, res, None, localized)
    blob = out.getvalue()
    profile = unpack_from('<I', blob, 4)[0]
    # Compare against every GFF entry in source order, not the compiled order.
    raw = res.get('global', 2056)
    categories = fields(raw)['categories']
    planets, plots = table(res, 'planetary'), table(res, 'plot')
    with path.open('wb') as f:
        f.write(pack('<III', len(blob), profile, len(categories)))
        f.write(blob)
        for index in categories:
            q = fields(raw, index)
            title = localized(raw, q['name'], res.tlk)
            planet, plot = q['planetid'], q['plotindex']
            place = '' if planet == 0xffffffff else localized(pack('<II', 4, int(planets[planet]['name'])), 0, res.tlk)
            base = 0 if plot == 0xffffffff else int(plots[plot]['xp'])
            f.write(pack('<64s5I', q['tag'].upper().encode(), planet, plot, base, q['priority'], len(q['entrylist'])))
            f.write((title+'\0'+place+'\0').encode())
            for i in q['entrylist']:
                s = fields(raw, i)
                fraction = s['xp_percentage']
                f.write(pack('<IIIf', s['id'], s['end'], int(base*fraction+0.5), fraction))
                f.write(localized(raw, s['text'], res.tlk).encode()+b'\0')
    return profile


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
        runner = scratch / ('logbook.exe' if sys.platform == 'win32' else 'logbook')
        subprocess.run([*cc, '-std=c11', '-Wall', '-Wextra', '-Werror', '-O1',
                        Path(__file__).with_name('logbook_test.c'), '-o', runner], check=True)
        previous = {}
        for mod in (None, options.mod) if options.mod else (None,):
            data = scratch / 'journal.dat'
            profile = fixture(Resources(options.game, mod), data)
            # Include an existing prologue save; no campaign operation may touch it.
            legacy = scratch / f'{profile:08x}-a.sav'
            legacy.write_bytes(b'DWS3\0legacy test sentinel')
            previous[legacy] = legacy.read_bytes()
            subprocess.run([runner, data], cwd=scratch, check=True)
            for path, content in previous.items():
                assert path.read_bytes() == content, path
            # Independently validate the commit header and full streamed payload CRCs.
            save = scratch / f'{profile:08x}-k.tsl'
            raw = save.read_bytes()
            magic, saved_profile, slot, _, _, size, payload_crc = unpack_from('<4s6I', raw)
            assert (magic, saved_profile, slot) == (b'TSL1', profile, 5)
            assert crc32(raw[:244]) == unpack_from('<I', raw, 244)[0]
            assert len(raw) == 248+size and crc32(raw[248:]) == payload_crc
            previous[save] = raw


if __name__ == '__main__':
    main()
