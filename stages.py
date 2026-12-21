"""Pack PC module walkmeshes, room visibility and spatial GPU pages for sector.c."""
from collections import defaultdict
from math import atan2
from struct import pack, unpack_from

import numpy as np
from PIL import Image, ImageOps

from module import fields, table, triangles, uint
from pack import clusters, meshes, tiled


_PAGE = 128 * 1024
_TEXTURES = 3 * 1024 * 1024
_UNLIT = 0xffff

# Some PC cutouts have no TXI directive. Other alpha channels usually encode
# environment reflection, not transparency (even for completely black masks).
_CUTOUTS = {
    'leh_hole1', 'leh_net01', 'per_gr01', 'kor_dmg1', 'per_rk02', 'har_pn03',
    'dan_flwr', 'dan_nelp', 'dan_netr3', 'tel_gr03', 'tel_bra01', 'tel_gr01',
    'nar_jtrm', 'nar_jtrm2', 'nar_gar2', 'dxn_brnch1', 'dxn_brnchs',
    'dxn_flora1', 'dxn_treeline2', 'dan_leaf02', 'ond_blst', 'm36_outline',
    'm36_rust', 'm36_shrub', 'kor_blast01', 'kor_dmg6', 'kor_web',
}


def _layout(res):
    lines = res.get(res.area, 3000).decode('latin1').lower().splitlines()
    start = next(i+1 for i, line in enumerate(lines) if 'roomcount' in line)
    rooms = []
    for line in lines[start:start+int(lines[start-1].split()[1])]:
        model, x, y, z = line.split()
        rooms.append((model, np.array((x, y, z), dtype='<f')))
    return rooms


def _visibility(res, rooms):
    # VIS is a potentially-visible set, not just immediate door neighbours.
    # No VIS information means rely on spatial culling, not an empty view.
    masks = [(1 << len(rooms))-1] * len(rooms)
    try:
        lines = res.get(res.area, 3001).decode('latin1').lower().splitlines()
    except KeyError:
        return masks
    index = {name: i for i, (name, _) in enumerate(rooms)}
    room = None
    for line in lines:
        words = line.split()
        if len(words) == 2:
            room = index.get(words[0])
            if room is not None:
                masks[room] = 1 << room
        elif len(words) == 1 and words[0] in index and room is not None:
            masks[room] |= 1 << index[words[0]]
    return masks


def _floors(res, rooms, masks):
    walk = [i for i, row in enumerate(table(res, 'surfacemat')) if row['walk'] == '1']
    pieces, ends = [], []
    count = 0
    for model, _ in rooms:
        # WOK vertices are already in world space, unlike the MDL/MDX pair.
        try:
            data = res.get(model, 2016)
        except KeyError:
            ends.append(count)  # Scenery-only room.
            continue
        mats = np.frombuffer(data, '<u4', uint(data, 80), uint(data, 88))
        floor = triangles(data)[np.isin(mats, walk)]
        a, b, c = floor.transpose(1, 0, 2)
        u, v = b-a, c-a
        area = u[:, 0]*v[:, 1] - u[:, 1]*v[:, 0]
        # A few stair risers are themselves marked walkable. Collapse only
        # short vertical steps; a vertical wall has no navigable XY area.
        clockwise = area < 0
        floor[clockwise] = floor[clockwise, ::-1]
        pieces.append((floor, area))
        count += np.count_nonzero(area)
        ends.append(count)
    if not 0 < count <= 65536:
        raise ValueError(f'{res.area}: invalid walkable triangle count {count}')
    cells = np.empty(count, dtype=[('p', '<f', (3, 3)), ('next', '<i', 3)])
    cells['next'].fill(-1)
    steps = {}
    start = 0
    for floor, area in pieces:
        for tri in floor[area == 0].tolist():
            for k, a in enumerate(tri):
                b = tri[k-1]
                if a[:2] == b[:2] and 0 < abs(a[2]-b[2]) <= .25:
                    steps[tuple(a)] = steps[tuple(b)] = (a[2]+b[2])*.5
        valid = floor[area != 0]
        cells['p'][start:start+len(valid)] = valid
        start += len(valid)

    # Match the reverse directed edge across the *whole* layout. PC doorway
    # endpoints are shared XYZ, even when room pivots are very far apart.
    edges = {}
    room = 0
    for i, tri in enumerate(cells['p'].tolist()):
        while i >= ends[room]:
            room += 1
        for k, point in enumerate(tri):
            if tuple(point) in steps:
                point[2] = cells['p'][i, k, 2] = steps[tuple(point)]
        for k in range(3):
            a, b = tuple(tri[k]), tuple(tri[(k+1) % 3])
            match = edges.pop((b, a), None)
            if match is None:
                edges[a, b] = i, k, room
                continue
            j, side, other = match
            cells['next'][i, k] = j
            cells['next'][j, side] = i
            masks[other] |= 1 << room
            masks[room] |= 1 << other
    directory = b''.join(pack('<I', end) + mask.to_bytes(16, 'little')
                         for end, mask in zip(ends, masks))
    return directory, cells


def _image(res, decode, name, light):
    txi = b''
    if (name, 3) in res.overrides:
        with Image.open(res.overrides[name, 3]) as original:
            image = ImageOps.flip(original.convert('RGBA'))
    else:
        data = res.get(name, 3007) if light else res.diffuse(name)
        image = decode(data)
        if not light:
            txi = data[-1024:].lower()
    if (name, 2022) in res.overrides:
        txi = res.get(name, 2022).lower()
    alpha = name in _CUTOUTS or b'blending punchthrough' in txi
    if not alpha:
        image = image.convert('RGB')
    image.thumbnail((64, 64) if light else (128, 128), Image.Resampling.LANCZOS)
    # PICA needs a full 8x8 Morton tile and power-of-two dimensions.
    size = tuple(max(8, 1 << (n-1).bit_length()) for n in image.size)
    if image.size != size:
        image = image.resize(size)
    if light:
        image = image.point(lambda c: min(255, 66 + c*1.5))
    return tiled(image, light, alpha), b'blending additive' in txi


class _Materials:
    def __init__(self, res, decode):
        self.res, self.decode = res, decode
        self.refs = {}
        self.images = []

    def get(self, name, light):
        if light and not name:
            return _UNLIT, False
        key = name, light
        if key not in self.refs:
            try:
                image, additive = _image(self.res, self.decode, name, light)
            except KeyError:
                # Shipped models include dangling references. Use the original
                # untextured white material or the shader's full-bright ramp.
                if light:
                    self.refs[key] = _UNLIT, False
                    return self.refs[key]
                image, additive = tiled(Image.new('RGB', (8, 8), 'white'), False, False), False
            self.refs[key] = len(self.images), additive
            self.images.append(image)
        return self.refs[key]

    def finish(self):
        size = sum(len(data)-8 for data in self.images)
        if size > _TEXTURES:
            # Keep all materials shared and resident; drop the largest mip first.
            for i in sorted(range(len(self.images)), key=lambda i: len(self.images[i]), reverse=True):
                if len(self.images[i]) <= 64*64*2+8:
                    break
                data = self.images[i]
                w, h, light, alpha = unpack_from('<4H', data)
                # In each 8x8 Morton tile the top-left texel of every 2x2
                # block is first. Four reduced tiles make one new tile.
                pixels = np.frombuffer(data, '<u2', offset=8).reshape(h//16, 2, w//16, 2, 64)
                reduced = pixels.transpose(0, 2, 1, 3, 4)[..., ::4].tobytes()
                self.images[i] = pack('<4H', w//2, h//2, light, alpha) + reduced
                size -= len(data)-8-len(reduced)
                if size <= _TEXTURES:
                    break
        if not 0 < len(self.images) <= 1024 or size > _TEXTURES:
            raise ValueError(f'{self.res.area}: sector texture budget exceeded')
        return self.images


def _pages(verts, faces, materials):
    # Partition large room models by triangle centre, not by material. Every
    # page has its own dense 16-bit vertex range and can be evicted separately.
    used, remap = np.unique(faces[:, :3], return_inverse=True)
    size = len(used)*28 + len(faces)*6
    if size <= _PAGE:
        vertices = verts[used]
        indices = remap.reshape(-1, 3).astype('<u2')
        changes = np.flatnonzero(faces[:-1, 3] != faces[1:, 3])+1
        groups = []
        first = 0
        for end in (*changes, len(faces)):
            diffuse, light, additive = materials[faces[first, 3]]
            for part in clusters(vertices, indices[first:end]):
                xyz = vertices[part.ravel(), :3]
                groups.append((pack('<6f4H', *xyz.min(0), *xyz.max(0), part.size,
                                    diffuse, light, additive), part))
            first = end
        if size + len(groups)*32 <= _PAGE:
            data = b''.join([*(g[0] for g in groups), vertices, *(g[1] for g in groups)])
            xyz = vertices[:, :3]
            yield (*xyz.min(0), *xyz.max(0)), len(groups), len(vertices), indices.size, data
            return
    centers = verts[faces[:, :3], :3].mean(1)
    mid = len(faces)//2
    order = np.argpartition(centers[:, np.ptp(centers, axis=0).argmax()], mid)
    # Keep the original material order inside each child.
    left = np.zeros(len(faces), dtype=bool)
    left[order[:mid]] = True
    yield from _pages(verts, faces[left], materials)
    yield from _pages(verts, faces[~left], materials)


def _geometry(res, model, origin, textures):
    try:
        mdl = memoryview(res.get(model, 2002))[12:]
        mdx = res.get(model, 3008)
    except KeyError:
        return  # Keep the WOK and the original LYT/VIS numbering intact.
    groups = defaultdict(list)
    for tex, lm, _, _, verts, faces in meshes(mdl, mdx, uint(mdl, 40), origin, np.eye(3, dtype='<f'),
                                               model, {}, room=True):
        if not faces.size or not np.isfinite(verts).all():
            continue
        diffuse, additive = textures.get(tex, False)
        light, _ = textures.get(lm, True)
        if light == _UNLIT:
            verts[:, 5:7] = (1, .5)
        sky = 'sky' in tex or 'stars' in tex or tex.startswith(('tel_sb0', 'dxn_sb0', 'per_nebula', 'leh_hyper'))
        groups[sky, diffuse, light, additive].append((verts, faces))
    for sky in (False, True):
        vertices, faces, materials = [], [], []
        base = 0
        for (shell, *material), parts in groups.items():
            if shell != sky:
                continue
            for v, f in parts:
                block = np.empty((len(f), 4), dtype='<i')
                np.add(f, base, out=block[:, :3], dtype='<i')
                block[:, 3] = len(materials)
                vertices.append(v)
                faces.append(block)
                base += len(v)
            materials.append(material)
        if vertices:
            for page in _pages(np.concatenate(vertices), np.concatenate(faces), materials):
                yield sky, page


class Stages:
    def __init__(self, res, decode):
        self.res = res
        self.decode = decode
        self.blobs = []
        self.indices = {}

    def add(self, module):
        if module in self.indices:
            return self.indices[module]
        res = self.res
        res.select(module)
        entry = fields(res.get('module', 2014))
        spawn = [entry['mod_entry_'+axis] for axis in 'xyz']
        yaw = atan2(entry['mod_entry_dir_x'], entry['mod_entry_dir_y'])
        rooms = _layout(res)
        if not 0 < len(rooms) <= 128:
            raise ValueError(f'{module}: invalid sector room count')
        directory, cells = _floors(res, rooms, _visibility(res, rooms))
        textures = _Materials(res, self.decode)
        pages, chunks = [], []
        offset = 0
        for i, (model, origin) in enumerate(rooms):
            for sky, (bounds, nb, nv, ni, data) in _geometry(res, model, origin, textures):
                pages.append(pack('<6f6I', *bounds, i, sky, offset, nb, nv, ni))
                chunks.append(data)
                offset += len(data)
        images = textures.finish()
        size = 40 + len(directory) + cells.nbytes + 48*len(pages) + sum(map(len, images)) + offset
        if not 0 < len(pages) <= 4096 or size >= 256*1024*1024:
            raise ValueError(f'{module}: sector page budget exceeded')
        header = pack('<4s5I4f', b'SEC1', size, len(rooms), len(cells), len(pages), len(images), *spawn, yaw)
        index = len(self.blobs)
        self.blobs.append(b''.join([header, directory, cells, *pages, *images, *chunks]))
        self.indices[module] = index
        return index
