"""Prepare native-size touch panels, sprites and proportional glyphs from the game GUI pack."""
from struct import iter_unpack, pack, unpack_from

import numpy as np
from PIL import Image, ImageDraw, ImageOps

from module import fields, string


def rgb565(image, transparent=False):
    rgb = np.asarray(image.convert('RGB'), dtype='<u2')
    r, g, b = rgb.transpose(2, 0, 1)
    pixels = (r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)
    if transparent:
        pixels[np.asarray(image.getchannel('A')) < 100] = 0
    return pixels[::-1].T.tobytes()


def write_ui(out, res, decode, tiled):
    with (res.game / 'TexturePacks/swpc_tex_gui.erf').open('rb') as archive:
        count, _, keys, entries = unpack_from('<4I', archive.read(32), 16)
        archive.seek(keys)
        ids = {string(n): i for n, i, _ in iter_unpack('<16sII', archive.read(count * 24))}
        archive.seek(entries)
        table = list(iter_unpack('<II', archive.read(count * 8)))

        def texture(ref):
            if (ref, 3007) in res.overrides:
                return res.get(ref, 3007)
            pos, size = table[ids[ref]]
            archive.seek(pos)
            return archive.read(size)

        def image(ref):
            return ImageOps.flip(decode(texture(ref)))

        area = res.get('001ebo', 2012)
        calibration = fields(area, fields(area)['map'])
        # The map is padded to 512x256. Keep its central square, not the padded margins.
        for axis, origin, scale in [('x', 10-74, 296), ('y', 46, 148)]:
            m1, m2 = (calibration[f'mappt{i}{axis}'] for i in (1, 2))
            p1, p2 = (calibration[f'worldpt{i}{axis}'] for i in (1, 2))
            slope = scale * (m2-m1) / (p2-p1)
            out.write(pack('<2f', slope, origin + scale*m1 - slope*p1))

        hud = Image.new('RGB', (320, 240), '#020b0b')
        draw = ImageDraw.Draw(hud)
        for i, name in enumerate(('equ', 'inv', 'char', 'abi', 'prty', 'que', 'map', 'opt')):
            x = 40*i
            draw.rounded_rectangle((x+2, 2, x+37, 36), 5, '#041613', '#1b705c')
            icon = image('lbl_icn_'+name+'3').convert('L')
            icon = icon.crop(icon.getbbox())
            icon.thumbnail((28, 27), Image.Resampling.LANCZOS)
            left, top = x+20-icon.width//2, 19-icon.height//2
            hud.paste('#4bdcb7', (left, top, left+icon.width, top+icon.height), icon)
        draw.rounded_rectangle((4, 40, 163, 199), 10, '#030f10', '#23977b')
        for i in range(12, 158, 13):
            draw.line((i, 46, i, 193), '#0a2021')
            draw.line((10, i+36, 157, i+36), '#0a2021')
        ship = image('lbl_map001ebo').crop((128, 0, 384, 256)).resize((148, 148), Image.Resampling.LANCZOS)
        luminance = ship.convert('L')
        holo = ImageOps.colorize(luminance, '#041613', '#b5ffdf', '#239476', midpoint=110)
        hud.paste(holo, (10, 46), luminance.point(lambda x: min(255, x*8)))
        border = image('uibit_brdr_map_p').crop((0, 20, 256, 236)).resize((160, 160))
        hud.paste(border, (4, 40), border)
        for y in (41, 94, 147):
            draw.rounded_rectangle((168, y, 315, y+50), 6, '#061e1b', '#156e59')
        draw.rounded_rectangle((4, 203, 315, 235), 6, '#06251f', '#23a585')
        out.write(rgb565(hud))

        dialog = image('pnl_computer_pc').convert('RGB').resize((320, 240), Image.Resampling.LANCZOS)
        dialog = ImageOps.colorize(dialog.convert('L'), '#041411', '#97dcc9', '#195c4f', midpoint=90)
        draw = ImageDraw.Draw(dialog)
        # The PC computer frame has side notches that cut into response rows.
        draw.rounded_rectangle((19, 13, 300, 227), 12, '#041411')
        draw.line((27, 44, 292, 44), '#25735f')
        out.write(rgb565(dialog))
        for ref in ('lbl_iquest', 'gui_mp_useu', 'po_pt3m4', 'ii_progspike_001', 'gui_mp_dooru',
                    'lbl_icn_map3', 'ii_medeqpmnt_002'):
            icon = image(ref).resize((26, 26), Image.Resampling.LANCZOS)
            if ref == 'lbl_icn_map3':
                icon.putalpha(icon.convert('L'))
            out.write(rgb565(icon, True))
        arrow = image('mm_barrow_p')
        arrow = arrow.crop(arrow.getbbox()).resize((36, 44), Image.Resampling.LANCZOS)
        alpha = arrow.getchannel('A')
        arrow = ImageOps.colorize(arrow.convert('L'), '#010807', '#eefff9', whitepoint=120)
        arrow.putalpha(alpha)
        needle = Image.new('RGBA', (52, 52))
        needle.paste(arrow, (8, 4))
        for i in range(32):
            sprite = needle.rotate(-360*i/32, Image.Resampling.BICUBIC).resize((20, 20), Image.Resampling.LANCZOS)
            out.write(rgb565(sprite, True))

        # Glyph bounds come from the TXI block that follows the texture mip level.
        font = texture('fnt_d16x16b')
        atlas = ImageOps.flip(decode(font)).getchannel('A')
        coords = font[font.index(b'upperleftcoords'):].splitlines()

        def point(line):
            u, v, _ = map(float, coords[line].split())
            return round(u*atlas.width), round((1-v)*atlas.height)

        for i in range(32, 127):
            glyph = atlas.crop((*point(1+i), *point(258+i)))
            width = max(2, min(14, round(glyph.width * 14 / glyph.height)))
            tile = Image.new('L', (14, 14))
            tile.paste(glyph.resize((width, 14), Image.Resampling.LANCZOS), (0, 0))
            out.write(bytes([width if i != 32 else 4]))
            out.write(tile.tobytes())

        # Preserve the logo and face proportions on the wider top LCD.
        title = Image.new('RGBA', (512, 256), 'black')
        background = image('pnl_mainmenu').resize((336, 300), Image.Resampling.LANCZOS)
        title.paste(background.crop((0, 20, 336, 260)), (64, 0))
        logo = image('kotor2logo')
        logo = logo.crop(logo.getbbox())
        logo.thumbnail((226, 145), Image.Resampling.LANCZOS)
        title.alpha_composite(logo, (16, (240-logo.height)//2))
        out.write(tiled(title, False, False)[8:])
