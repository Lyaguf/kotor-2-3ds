"""Append the merged campaign's area index and shared holomaps to the scene."""
from struct import iter_unpack, pack, unpack_from

import numpy as np
from PIL import Image, ImageDraw, ImageOps

from module import fields, string, triangles, uint
from ui import rgb565


WIDTH, HEIGHT = 264, 120
SOURCES = ('base', 'patched', 'added')


def map_offsets(archive):
    count, _, keys, entries = unpack_from('<4I', archive.read(32), 16)
    archive.seek(entries)
    table = archive.read(count * 8)
    archive.seek(keys)
    return {string(ref): unpack_from('<II', table, 8*i)
            for ref, i, _ in iter_unpack('<16sII', archive.read(count * 24))
            if ref.lower().startswith(b'lbl_map')}


def walkmesh(res, data, area):
    """Project world-space WOK triangles when the PC GUI has no map texture."""
    spawn = fields(res.get('module', 2014))
    start = np.array([spawn['mod_entry_x'], spawn['mod_entry_y']])
    game = fields(data, area['minigame'])['type'] if 'minigame' in area else 0
    rooms = []
    for i in area['rooms']:
        wok = res.get(fields(data, i)['roomname'], 2016)
        faces = triangles(wok)[:, :, :2]
        # Turret stages use non-walkable scenery as part of the arena. On
        # foot and on swoop tracks discard the walls and backdrop planes.
        if game != 2:
            faces = faces[np.frombuffer(wok, '<u4', len(faces), uint(wok, 88)) != 7]
        if len(faces):
            rooms.append(faces)
    points = np.concatenate(rooms)
    if game == 1:
        # Swoop courses run along Y and can be over 100 times longer than
        # they are wide. Lay them out left-to-right and expand the lanes.
        points, start = points[:, :, ::-1], start[::-1]
    low, high = points.min(axis=(0, 1)), points.max(axis=(0, 1))
    center = (high + low) / 2
    scale = np.array([WIDTH-18, HEIGHT-18]) / (high-low)
    if game != 1:
        scale[:] = scale.min()
    scale[1] *= -1

    def project(p):
        return np.rint((p-center)*scale + (WIDTH/2, HEIGHT/2)).astype(int)

    image = Image.new('L', (WIDTH, HEIGHT))
    draw = ImageDraw.Draw(image)
    for face in project(points):
        draw.polygon(face.ravel().tolist(), fill=72, outline=153)
    x, y = project(start)
    draw.polygon([(x-4, y), (x, y-4), (x+4, y), (x, y+4)], fill=255, outline=0)
    return image


def panel(image):
    grid = Image.new('L', (WIDTH, HEIGHT))
    draw = ImageDraw.Draw(grid)
    for x in range(WIDTH//2 % 16, WIDTH, 16):
        draw.line((x, 0, x, HEIGHT-1), 12)
    for y in range(HEIGHT//2 % 16, HEIGHT, 16):
        draw.line((0, y, WIDTH-1, y), 12)
    origin = (WIDTH-image.width)//2, (HEIGHT-image.height)//2
    grid.paste(image, origin, image.point(lambda v: min(255, v*8)))
    draw.rectangle((0, 0, WIDTH-1, HEIGHT-1), outline=60)
    # Keep one byte per pixel, in native LCD order, with a single RGB565 ramp.
    return np.asarray(grid)[::-1].T.tobytes()


def write_campaign(out, res, decode, localized):
    tlk = res.tlk
    records, images = [], []
    maps, names, groups = {}, {}, {}
    try:
        with (res.game / 'TexturePacks/swpc_tex_gui.erf').open('rb') as archive:
            offsets = map_offsets(archive)
            for module in res.modules:
                res.select(module)
                ref = res.area
                data = res.get(ref, 2012)
                area = fields(data)
                title = localized(data, area['name'], tlk)
                group = module[3:]
                # Some variants have the editor's default name. Prefer the
                # original ARE's title, then the region from a sibling ARE.
                if title.lower() in ('', 'untitled', ref):
                    title = names.get(ref) or groups.get(group, ref.upper())
                else:
                    names[ref] = title
                    if ' - ' in title:
                        groups.setdefault(group, title.split(' - ', 1)[0])
                if ref not in maps:
                    texture = 'lbl_map' + ref
                    image = None
                    if (texture, 3) in res.overrides:
                        with Image.open(res.overrides[texture, 3]) as original:
                            image = original.convert('L')
                    elif (texture, 3007) in res.overrides:
                        image = ImageOps.flip(decode(res.get(texture, 3007))).convert('L')
                    elif texture in offsets:
                        pos, size = offsets[texture]
                        archive.seek(pos)
                        image = ImageOps.flip(decode(archive.read(size))).convert('L')
                    bounds = image.getbbox() if image is not None else None
                    if bounds:
                        image = ImageOps.contain(image.crop(bounds), (WIDTH-8, HEIGHT-8),
                                                 Image.Resampling.LANCZOS)
                    else:
                        image = walkmesh(res, data, area)
                    maps[ref] = len(images)
                    images.append(panel(image))
                records.append(pack('<7s7s64sBB', module.upper().encode(), ref.upper().encode(),
                                    title.encode('ascii')[:63], SOURCES.index(res.source), maps[ref]))
    finally:
        res.select('001ebo')

    if len(records) > 96:
        raise ValueError('Too many modules for the 3DS atlas')
    ramp = Image.frombytes('L', (256, 1), bytes(range(256)))
    out.write(pack('<2I', len(records), len(images)))
    out.write(rgb565(ImageOps.colorize(ramp, '#041613', '#b5ffdf', '#239476', midpoint=110)))
    out.writelines(records)
    out.writelines(images)
    print(f'{len(records)} campaign modules, {len(images)} shared area maps')
