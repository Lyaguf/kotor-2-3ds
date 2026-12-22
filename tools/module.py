"""Read the 001EBO instance lists and collision geometry from the PC module."""
from collections import defaultdict
from struct import iter_unpack, unpack_from
import math

import numpy as np


def string(raw):
    return bytes(raw).split(b'\0', 1)[0].decode('latin1').lower()


def uint(data, offset):
    return unpack_from('<I', data, offset)[0]


def rim(path):
    data = path.read_bytes()
    count, table = unpack_from('<II', data, 12)
    return {(string(ref), kind): data[p:p+size]
            for ref, kind, _, p, size in iter_unpack('<16s4I', data[table:table+32*count])}


def erf(path):
    data = path.read_bytes()
    count, _, keys, entries = unpack_from('<4I', data, 16)
    table = list(iter_unpack('<II', data[entries:entries+count*8]))
    for ref, i, kind, _ in iter_unpack('<16sIHH', data[keys:keys+count*24]):
        pos, size = table[i]
        yield (string(ref), kind), data[pos:pos+size]


def fields(data, index=0):
    """Keep offsets for localized strings and return child struct indices for lists."""
    structs, _, field, _, labels, _, values, _, indices, _, lists = unpack_from('<11I', data, 8)
    _, off, count = unpack_from('<III', data, structs + 12*index)
    ids = [off] if count == 1 else unpack_from(f'<{count}I', data, indices+off)
    result = {}
    for i in ids:
        p = field + 12*i
        kind, label, value = unpack_from('<III', data, p)
        key = string(data[labels+16*label:labels+16*(label+1)])
        if kind == 8:
            value, = unpack_from('<f', data, p+8)
        elif kind == 10:
            pos = values + value
            value = data[pos+4:pos+4+uint(data, pos)].decode('latin1')
        elif kind == 11:
            pos = values + value
            value = string(data[pos+1:pos+1+data[pos]])
        elif kind == 12:
            value += values
        elif kind in (16, 17):
            value = unpack_from('<4f' if kind == 16 else '<3f', data, values+value)
        elif kind == 15:
            pos = lists + value
            value = unpack_from(f'<{uint(data, pos)}I', data, pos+4)
        elif kind > 5 and kind != 14:  # Struct references are inline indices.
            continue
        result[key] = value
    return result


def table(res, ref):
    """Read binary 2DA cells as lowercase strings, indexed by row number."""
    data = res.get(ref, 2017)
    end = data.index(0, 9)
    columns = data[9:end].decode().lower().strip().split('\t')
    count = uint(data, end+1)
    pos = end + 5
    for _ in range(count):
        pos = data.index(b'\t', pos) + 1
    pool = pos + 2*count*len(columns) + 2
    values = {}
    rows = []
    for _ in range(count):
        row = {}
        for column in columns:
            offset, = unpack_from('<H', data, pos)
            pos += 2
            if offset not in values:
                start = pool + offset
                values[offset] = string(data[start:data.index(0, start)])
            row[column] = values[offset]
        rows.append(row)
    return rows


def instances(res):
    spawn = fields(res.get('module', 2014))
    start = (spawn['mod_entry_x'], spawn['mod_entry_y'],
             math.atan2(spawn['mod_entry_dir_x'], spawn['mod_entry_dir_y']))
    git = res.get('001ebo', 2023)
    root = fields(git)
    doors, props = [], []
    for kind, group, table_ref, column in ((2042, 'door list', 'genericdoors', 'generictype'),
                                           (2044, 'placeable list', 'placeables', 'appearance')):
        models = [row['modelname'] for row in table(res, table_ref)]
        for i in root[group]:
            place = fields(git, i)
            key = place['templateresref'], kind
            template = fields(res.get(*key))
            model = models[template[column]]
            pos = np.array([place[k] for k in ('x', 'y', 'z')], dtype='<f')
            angle = place['bearing']
            if kind == 2042:
                doors.append((model, pos, angle, float(template['animationstate'] == 1)))
            elif model.startswith('plc_') and model != 'plc_invis':
                # Non-placeable stunt characters and script triggers are not rigid scenery.
                props.append((model, pos, angle))
    return start, doors, props


def triangles(data, floor=False):
    nv, vo, nf, fo, mo = unpack_from('<5I', data, 72)
    vertices = np.frombuffer(data, '<3f', nv, vo)
    faces = np.frombuffer(data, '<3u4', nf, fo)
    if floor:  # Walkable deck material in 001EBO.
        faces = faces[np.frombuffer(data, '<u4', nf, mo) == 10]
    return vertices[faces]


def boundaries(faces):
    # Opposite sides of a seam may differ by a few floating point units.
    edges = defaultdict(list)
    for room, mesh in enumerate(faces):
        for tri in mesh[:, :, :2].round(2):
            for i in range(3):
                a, b = sorted((tuple(tri[i-1]), tuple(tri[i])))
                if a != b:
                    edges[a, b].append(room)
    for (a, b), rooms in edges.items():
        if len(rooms) == 1 or rooms[0] != rooms[1]:
            yield rooms, np.array([a, b])


def connections(floors, doors):
    walls, portals = [], []
    for owners, edge in boundaries(floors):
        if len(owners) == 1:
            walls.append((1 << owners[0], *edge.flat))
            continue
        a, b = owners
        center = edge.mean(0)
        # The door hook can be recessed into either side of the room seam.
        gate = next((i for i, (_, pos, _, _) in enumerate(doors)
                     if np.linalg.norm(pos[:2]-center) < 1.0), -1)
        # The walkable edge is narrower than the visible doorway.
        margin = edge[1] - edge[0]
        margin *= 0.65 / np.linalg.norm(margin)
        portals.append((a, b, gate, *(edge[0]-margin), *(edge[1]+margin)))
    return walls, portals


def nearest_room(floors, pos):
    def distance(mesh):
        a, b, c = mesh[:, :, :2].transpose(1, 0, 2)
        u, v, p = b-a, c-a, pos[:2]-a
        det = u[:, 0]*v[:, 1] - u[:, 1]*v[:, 0]
        x = p[:, 0]*v[:, 1] - p[:, 1]*v[:, 0]
        y = u[:, 0]*p[:, 1] - u[:, 1]*p[:, 0]
        if np.any((x*det >= 0) & (y*det >= 0) & ((det-x-y)*det >= 0) & (det != 0)):
            return 0
        return np.min(np.sum(p*p, axis=1))
    return min(range(len(floors)), key=lambda i: distance(floors[i]))
