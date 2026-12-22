"""Compile the PC Pazaak tables, localized controls and two native-size boards."""
from struct import iter_unpack, pack, unpack_from

from PIL import Image, ImageOps

from module import fields, string, table
from ui import rgb565


# Inventory suffix, NOT modelvariation (the latter orders +/- cards first).
CARDS = [f'{prefix}{i}' for prefix in '+-*' for i in range(1, 7)] + ['vv', '$$', 'tt', 'f1', 'f2']
# Keep in step with the text indices and Faces in pazaak.c. Use the actual
# in-game tips, not the shop descriptions which disagree about sign flips.
TEXT = (*range(32320, 32341), 42393, 107639, 107640, 38623, 38626, 124977,
        *range(128418, 128426), 38627, 38631, 38632, 38633, 38634, 38635,
        38636, 38637, 38638, 38643, 38644, 38645, 38646, 38648)
FACES = ('generic', 'pos', 'neg', 'dblpos', 'dblneg', 'gold', 'back')


def _art(out, res, decode):
    with (res.game / 'TexturePacks/swpc_tex_gui.erf').open('rb') as archive:
        count, _, keys, entries = unpack_from('<4I', archive.read(32), 16)
        archive.seek(keys)
        ids = {string(n): i for n, i, _ in iter_unpack('<16sII', archive.read(count * 24))}
        archive.seek(entries)
        offsets = list(iter_unpack('<II', archive.read(count * 8)))

        def image(ref):
            if (ref, 3007) in res.overrides:
                data = res.get(ref, 3007)
            else:
                offset, size = offsets[ids[ref]]
                archive.seek(offset)
                data = archive.read(size)
            return ImageOps.flip(decode(data)).convert('RGBA')

        for name in ('set', 'gam'):
            board = image(f'pnl_pazaak{name}_pc').resize((400, 240), Image.Resampling.LANCZOS)
            out.write(rgb565(board))
        faces = [image('pcards_' + name + '_p') for name in FACES]
        for size in ((30, 31), (46, 56)):
            for face in faces:
                card = face.crop(face.getbbox()).resize(size, Image.Resampling.LANCZOS)
                matte = Image.new('RGB', size, '#201e1a')
                matte.paste(card, mask=card.getchannel('A'))
                out.write(rgb565(matte))


def write_pazaak(out, res, decode, localized):
    rows = table(res, 'pazaakdecks')
    out.write(pack('<4sI', b'PZK1', len(rows)))
    _art(out, res, decode)
    for i, row in enumerate(rows):
        for n in range(10):
            code = row[f'card{n}']
            if code not in CARDS:
                raise ValueError(f'PazaakDecks.2da row {i} card{n}: unknown {code!r}')
            out.write(bytes([CARDS.index(code) + 1]))
    for ref in TEXT:
        text = localized(pack('<II', 4, ref), 0, res.tlk)
        if not text:
            raise ValueError(f'Missing Pazaak StringRef {ref}')
        out.write(text.encode('utf8') + b'\0')
    for i in range(1, len(CARDS) + 1):
        item = res.get(f'g_i_pazcard_{i:03d}', 2025)
        out.write(localized(item, fields(item)['localizedname'], res.tlk).encode('utf8') + b'\0')
