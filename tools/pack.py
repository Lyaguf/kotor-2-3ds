"""Convert the PC campaign into GPU-ready New 3DS assets."""
import argparse
from pathlib import Path
from struct import iter_unpack, pack, unpack_from
from collections import defaultdict
import math

import numpy as np
from PIL import Image
from campaign import write_campaign
from module import boundaries, connections, fields, instances, nearest_room, string as name, triangles, uint
from resources import Resources
from story import dialog_text, localized, write_story, write_voices
from plot import write_plot
from ui import write_ui

HERE = Path(__file__).resolve().parents[1]
GAME = HERE.parent
AREA = '001ebo'


def rotation(w, x, y, z):
    return np.array([[1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)],
                     [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)],
                     [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)]], dtype='<f')


def bearing(angle):
    return rotation(math.cos(angle/2), 0, 0, math.sin(angle/2))


def door_offsets(mdl):
    # 'opened1' stores local translations relative to the bind pose. The two
    # inner panels inherit the top/bottom panel's travel as well as their own.
    animations = unpack_from(f'<{uint(mdl, 92)}I', mdl, uint(mdl, 88))
    opened = next(a for a in animations if name(mdl[a+8:a+40]) == 'opened1')
    moves = {}

    def visit(node):
        index, = unpack_from('<H', mdl, node+4)
        ctrl, count, _, data = unpack_from('<4I', mdl, node+56)
        for i in range(count):
            kind, _, _, _, value = unpack_from('<I4H', mdl, ctrl+16*i)
            if kind == 8:
                moves[index] = np.frombuffer(mdl, '<f', 3, data+4*value)
        for child in unpack_from(f'<{uint(mdl, node+48)}I', mdl, uint(mdl, node+44)):
            visit(child)

    visit(uint(mdl, opened+40))
    return moves


def meshes(mdl, mdx, node, origin, parent, model, moves, travel=0.0, *, room=False):
    index, = unpack_from('<H', mdl, node+4)
    pos = origin + parent @ np.frombuffer(mdl, '<f', 3, node+16)
    orient = parent @ rotation(*unpack_from('<4f', mdl, node+28))
    if index in moves:
        travel += (parent @ moves[index])[2]
    if mdl[node] & 32:
        h = node + 80
        diffuse = name(mdl[h+88:h+120])
        if mdl[h+313] and diffuse not in ('null', 'leh_glass01'):
            light = name(mdl[h+120:h+152]) if mdl[h+308] else ''
            faces, count = unpack_from('<II', mdl, h+8)
            stride, _, xyz, _, _, uv, uv2 = unpack_from('<7i', mdl, h+252)
            n, = unpack_from('<H', mdl, h+304)
            start, = unpack_from('<I', mdl, h+332)
            indices = np.ndarray((count, 3), '<u2', mdl, faces+26, (32, 2))
            vertices = np.zeros((n, 7), '<f')
            for offset, col, width in ((xyz, 0, 3), (uv, 3, 2), (uv2, 5, 2)):
                if offset >= 0:
                    vertices[:, col:col+width] = np.ndarray((n, width), '<f', mdx, start+offset, (stride, 4))
            vertices[:, :3] = vertices[:, :3] @ orient.T + pos
            if not room:
                # Bake directional shading into a small lookup texture in the
                # otherwise unused lightmap unit, keeping the room shader.
                normal = uint(mdl, h+264)
                normals = np.ndarray((n, 3), '<f', mdx, start+normal, (stride, 4))
                vertices[:, 5] = np.clip(.5 + normals @ (orient.T @ [-.2, -.15, .41]), 0, 1)
                light = 'shading'
            group = 0
            if model == 'p_t3m4':
                offset = uint(mdl, uint(mdl, 184) + 4*index)
                group = int(name(mdl[offset:offset+32]) in ('head', 'eyes', 'guntoparm', 'guntop'))
            yield diffuse, light, group, travel, vertices, indices
    children, count = unpack_from('<II', mdl, node+44)
    if count:
        for child in unpack_from(f'<{count}I', mdl, children):
            yield from meshes(mdl, mdx, child, pos, orient, model, moves, travel, room=room)


def geometry(res, model, origin, angle=0, door=False):
    mdl = memoryview(res.get(model, 2002))[12:]
    mdx = res.get(model, 3008)
    moves = door_offsets(mdl) if door else {}
    groups = defaultdict(list)
    for tex, lm, group, travel, verts, faces in meshes(
            mdl, mdx, uint(mdl, 40), origin, bearing(angle), model, moves, room=model.startswith(AREA)):
        groups[group, tex, lm, travel].append((verts, faces))
    for (group, tex, lm, travel), parts in sorted(groups.items()):
        offset = 0
        faces = []
        for verts, indices in parts:
            faces.append(indices.astype(np.int32) + offset)
            offset += len(verts)
        vertices = np.concatenate([v for v, _ in parts])
        unique, remap = np.unique(vertices, axis=0, return_inverse=True)
        yield tex, lm, travel, unique, remap.reshape(-1)[np.concatenate(faces)]


def patient(res):
    # The prologue normally spawns the player at the invisible bed anchor.
    # Use the default clothed male body and its matching head until character creation.
    git = res.get(AREA, 2023)
    places = (fields(git, i) for i in fields(git)['placeable list'])
    anchor = next(p for p in places if p['templateresref'] == 'invisiblelocatio')
    origin = np.array([anchor['x'], anchor['y'], anchor['z'] + .13], dtype='<f')
    pose = bearing(anchor['bearing']) @ rotation(math.sqrt(.5), math.sqrt(.5), 0, 0)
    for model, offset in (('pmbbm', (0, 0, 0)), ('pmha03', (0, -.018, 1.525))):
        for tex, lm, travel, vertices, faces in geometry(res, model, np.zeros(3)):
            vertices[:, :3] = (vertices[:, :3] + offset) @ pose.T + origin
            yield tex, lm, travel, vertices, faces


def clusters(xyz, indices):
    # Split long walls and floors so a narrow portal doesn't submit a whole
    # corridor. Keep the same vertex buffer and adjacent material ranges.
    if len(indices) > 450:
        centers = xyz[indices, :2].mean(1)
        extent = np.ptp(centers, axis=0)
        if extent.max() > 5:
            mid = len(indices)//2
            order = np.argpartition(centers[:, extent.argmax()], mid)
            yield from clusters(xyz, indices[order[:mid]])
            yield from clusters(xyz, indices[order[mid:]])
            return
    yield indices


def decode(data):
    size, _, w, h, fmt = unpack_from('<IfHHB', data)
    if not size and fmt == 2:
        return Image.frombytes('RGB', (w, h), data[128:]).convert('RGBA')
    if not size and fmt == 4:
        return Image.frombytes('RGBA', (w, h), data[128:])
    if size and fmt in (2, 4):
        return Image.frombytes('RGBA', (w, h), data[128:], 'bcn', 1 if fmt == 2 else 3)
    raise ValueError(f'Unsupported TPC: {size}, {fmt}')


# PICA200 textures use 8x8 Morton tiles, rows ordered top to bottom.
MORTON = sorted(range(64), key=lambda i: sum(((i >> (3*y+b)) & 1) << (2*b+y)
                                             for b in range(3) for y in range(2)))


def texture(res, ref, lighting):
    if lighting:
        if ref == 'shading':
            ramp = np.linspace(80, 255, 64, dtype=np.uint8)
            image = Image.fromarray(np.tile(ramp, (8, 1))).convert('RGB')
        elif ref:
            image = decode(res.get(ref, 3007)).convert('RGB')
            image = image.point(lambda x: min(255, 25 + x * 1.65))
        else:
            image = Image.new('RGB', (8, 8), 'white')
    else:
        image = decode(res.diffuse(ref))
        if ref.startswith(('plc_', 'c_', 'ebo_door', 'pmbb', 'pmha')):
            image.thumbnail((256, 256), Image.Resampling.LANCZOS)
        if ref.startswith('ebo_ascr'):  # One frame of each additive monitor atlas.
            image = image.crop((0, 0, image.width//4, image.height//4))
    return tiled(image, lighting, ref in ('leh_hole1', 'leh_net01'))


def tiled(image, lighting, alpha):
    w, h = image.size
    pixels = np.asarray(image, dtype='<u2')[::-1]
    r, g, b = pixels[:, :, :3].transpose(2, 0, 1)
    if alpha:
        packed = (r >> 3) << 11 | (g >> 3) << 6 | (b >> 3) << 1 | (pixels[:, :, 3] >> 7)
    else:
        packed = (r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)
    tiles = packed.reshape(h//8, 8, w//8, 8).transpose(0, 2, 1, 3).reshape(-1, 64)
    return pack('<4H', w, h, lighting, alpha) + tiles[:, MORTON].tobytes()


class Scene:
    def __init__(self):
        self.textures = {}
        self.batches = []
        self.vertices = []
        self.indices = []
        self.nverts = self.nindices = 0

    def add(self, meshes, base, split=False):
        for tex, lm, travel, verts, faces in meshes:
            diffuse = self.textures.setdefault((tex, False), len(self.textures))
            light = self.textures.setdefault((lm, True), len(self.textures))
            if self.nverts - base + len(verts) > 65536:
                raise ValueError('Room vertex limit exceeded')
            self.vertices.append(verts.tobytes())
            for subset in clusters(verts, faces) if split else (faces,):
                xyz = verts[subset.ravel(), :3]
                self.batches.append(pack('<5I7f', diffuse, light, self.nindices, subset.size,
                                         tex.startswith('ebo_ascr'), *xyz.min(0), *xyz.max(0), travel))
                self.indices.append((subset + self.nverts - base).astype('<u2').tobytes())
                self.nindices += subset.size
            self.nverts += len(verts)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game', type=Path, default=GAME, help='PC installation containing chitin.key')
    parser.add_argument('--output', type=Path, default=HERE / 'romfs/scene.bin')
    parser.add_argument('--voice-source', type=Path, help='Only convert alternate StreamVoice files into voices.bin')
    source = parser.add_mutually_exclusive_group()
    source.add_argument('--mod', type=Path, help='TSLRCM folder containing modules/001ebo.mod and dialog.tlk')
    source.add_argument('--base', action='store_true', help='Ignore Steam Workshop overlays')
    args = parser.parse_args()
    game = args.game.resolve()
    mod = args.mod
    if not mod and not args.base and game.parent.name.lower() == 'common':
        workshop = game.parent.parent / 'workshop/content/208580/485537937'
        if workshop.exists():
            mod = workshop
    if mod and not ((mod / 'modules/001ebo.mod').is_file() and (mod / 'dialog.tlk').is_file()):
        parser.error('Expected modules/001ebo.mod and dialog.tlk in the TSLRCM folder')
    res = Resources(game, mod)
    out = args.output
    out.parent.mkdir(parents=True, exist_ok=True)
    if args.voice_source:
        write_voices(out.with_name('voices.bin'), res, args.voice_source)
        return
    from party import write_party
    from gear import write_gear
    from medical import write_medical
    from battle import write_battles
    from language import write_languages
    scene = Scene()
    spawn, doors, props = instances(res)
    layout = res.get(AREA, 3000).decode().lower().splitlines()
    start = next(i+1 for i, line in enumerate(layout) if 'roomcount' in line)
    rooms = {}
    for line in layout[start:start+int(layout[start-1].split()[1])]:
        room, *origin = line.split()
        floor = triangles(res.get(room, 2016), floor=True)
        if len(floor):
            rooms[int(room[len(AREA):])-1] = (room, np.array(origin, dtype='<f'), floor)
    floors = [rooms[i][2] for i in range(len(rooms))]
    walls, portals = connections(floors, doors)
    neighbors = [1 << i for i in range(len(rooms))]
    for a, b, *_ in portals:
        neighbors[a] |= 1 << b
        neighbors[b] |= 1 << a

    placed = defaultdict(list)
    for model, pos, angle in props:
        room = nearest_room(floors, pos)
        placed[room].append((model, pos, angle))
        if (model, 2053) in res.keys or (model, 2053) in res.overrides:
            footprint = triangles(res.get(model, 2053)) @ bearing(angle).T + pos
            for _, edge in boundaries([footprint]):
                walls.append((1 << room, *edge.flat))

    room_table = []
    floor_base = 0
    for i, floor in enumerate(floors):
        room, origin, _ = rooms[i]
        first, base = len(scene.batches), scene.nverts
        scene.add(geometry(res, room, origin), base, split=True)
        for prop in placed[i]:
            scene.add(geometry(res, *prop), base)
        if room == '001ebo6':
            scene.add(patient(res), base)
        a, b, c = floor[:, :, :2].transpose(1, 0, 2)
        u, v = b-a, c-a
        biggest = np.argmax(abs(u[:, 0]*v[:, 1] - u[:, 1]*v[:, 0]))
        room_table.append(pack('<6I2f', neighbors[i], first, len(scene.batches)-first,
                               base, floor_base, len(floor), *floor[biggest, :, :2].mean(0)))
        floor_base += len(floor)

    door_model, = {d[0] for d in doors}
    door_table = []
    for i, (_, pos, angle, opened) in enumerate(doors):
        owner = 1 << nearest_room(floors, pos)
        for a, b, gate, *_ in portals:
            if gate == i:
                owner = (1 << a) | (1 << b)
        door_table.append(pack('<I5f', owner, *pos, angle, opened))

    dynamic_base = scene.nverts
    scene.add(geometry(res, door_model, np.zeros(3), door=True), dynamic_base)
    droid_first = len(scene.batches)
    scene.add(geometry(res, 'p_t3m4', np.zeros(3)), dynamic_base)
    temporary = out.with_suffix('.tmp')
    with temporary.open('w+b') as f:
        f.write(pack('<4s11I3f', b'EB13', len(rooms), len(scene.batches), floor_base,
                     scene.nverts, scene.nindices, len(scene.textures), len(portals),
                     len(walls), len(doors), dynamic_base, droid_first, *spawn))
        write_ui(f, res, decode, tiled)
        f.writelines(room_table)
        f.writelines(scene.batches)
        f.writelines(mesh.tobytes() for mesh in floors)
        f.writelines(pack('<IIi4f', *p) for p in portals)
        f.writelines(pack('<I4f', *w) for w in walls)
        f.writelines(door_table)
        f.writelines(scene.vertices)
        f.writelines(scene.indices)
        for ref, lighting in scene.textures:
            f.write(texture(res, ref, lighting))
        write_story(f, res, floors)
        write_medical(f, res, localized)
        write_campaign(f, res, decode, localized)
        write_party(f, res, localized, decode)
        write_gear(f, res, localized, decode)
        write_battles(f, res, localized, decode)
        write_plot(f, res, decode, dialog_text)
        write_languages(f, res, localized)
        if f.tell() >= 1 << 31:
            raise ValueError('The scene exceeds the 3DS signed file offset limit')
    temporary.replace(out)
    print(f'{len(rooms)} rooms, {len(portals)} portals, {len(doors)} doors, '
          f'{len(props)} prop placements, {scene.nindices//3:,} unique triangles, {out.stat().st_size:,} bytes')


if __name__ == '__main__':
    main()
