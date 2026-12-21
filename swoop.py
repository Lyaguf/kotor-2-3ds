"""Compile the PC translation minigames, including track and follower keyframes."""
from math import asin, atan2
import re
from struct import pack, unpack_from

import numpy as np

from module import fields, string, uint


TRACKS = ('211tel', '371nar', '510ond')
_PAD, _MINE, _VEHICLE, _BARRIER, _LEFT, _RIGHT, _UP, _DOWN, _EVENT, _BONUS = range(10)
_HITS = {'': _BARRIER, 'lateral_neg': _LEFT, 'lateral_pos': _RIGHT,
         'vertical_pos': _UP, 'vertical_neg': _DOWN, 'spec_obst_hit': _EVENT}


def _layout(res):
    lines = res.get(res.area, 3000).decode('latin1').lower().splitlines()
    result = {}
    for key in ('trackcount', 'obstaclecount'):
        start = next(i+1 for i, line in enumerate(lines) if line.strip().startswith(key))
        for line in lines[start:start+int(lines[start-1].split()[1])]:
            name, *xyz = line.split()
            result[name] = np.array(xyz, dtype='<f')
    return result


def _nodes(mdl, root):
    yield root
    children, count = unpack_from('<2I', mdl, root+44)
    for child in unpack_from(f'<{count}I', mdl, children):
        yield from _nodes(mdl, child)


def _name(mdl, node):
    index, = unpack_from('<H', mdl, node+4)
    start = uint(mdl, uint(mdl, 184)+index*4)
    return string(mdl[start:start+32])


def _translations(mdl, action):
    for a in unpack_from(f'<{uint(mdl, 92)}I', mdl, uint(mdl, 88)):
        if string(mdl[a+8:a+40]) != action:
            continue
        for node in _nodes(mdl, uint(mdl, a+40)):
            ctrl, count, _, data = unpack_from('<4I', mdl, node+56)
            for i in range(count):
                kind, _, rows, times, values, cols = unpack_from('<I4HB', mdl, ctrl+16*i)
                if kind == 8 and cols == 3:
                    keys = np.empty((rows, 4), dtype='<f')
                    keys[:, 0] = np.frombuffer(mdl, '<f', rows, data+4*times)
                    keys[:, 1:] = np.frombuffer(mdl, '<3f', rows, data+4*values)
                    yield _name(mdl, node), keys
        break


def _hook(res, name, layout):
    from pack import rotation
    mdl = memoryview(res.get(name, 2002))[12:]
    hook = next(o for o in _nodes(mdl, uint(mdl, 40)) if _name(mdl, o) == 'modelhook')
    origin = layout[name] + np.frombuffer(mdl, '<f', 3, hook+16)
    forward = rotation(*unpack_from('<4f', mdl, hook+28))[:, 1]
    keys = next((v for n, v in _translations(mdl, 'track') if n == 'modelhook'), None)
    if keys is None:
        keys = np.zeros((1, 4), dtype='<f')
    keys[:, 1:] += origin
    return keys, asin(np.clip(forward[2], -1, 1)), atan2(-forward[0], forward[1])


def _collision(mdl, mdx, origin):
    # hitbump meshes aren't rendered by pack.meshes. Their MDX vertices are
    # local to the node, including rotated arches on Onderon's hills.
    from pack import rotation
    node = next(o for o in _nodes(mdl, uint(mdl, 40)) if _name(mdl, o) == 'hitbump')
    h = node+80
    faces, count = unpack_from('<2I', mdl, h+8)
    indices = np.ndarray((count, 3), '<u2', mdl, faces+26, (32, 2))
    n, = unpack_from('<H', mdl, h+304)
    verts = np.ndarray((n, 3), '<f', mdx, uint(mdl, h+332)+uint(mdl, h+260), (uint(mdl, h+252), 4))
    while node:
        verts = verts @ rotation(*unpack_from('<4f', mdl, node+28)).T
        verts += np.frombuffer(mdl, '<f', 3, node+16)
        node = uint(mdl, node+12)
    verts += origin
    return verts[indices]


def _rules(res, player):
    # Read the NCS initializers (RSADDF, CONSTF, CPDOWNSP, MOVSP), finish
    # comparison and StartNewModule arguments, not the end of the .mdl path.
    scripts = fields(res.get(res.area, 2012), player['scripts'])
    shift = res.get(scripts['onaccelerate'], 2010)
    pulse = res.get(scripts['onheartbeat'], 2010)
    values = re.findall(rb'\x02\x04\x04\x04(.{4})\x01\x01\xff\xff\xff\xf8\x00\x04', shift, re.S)
    speeds = unpack_from('>10f', b''.join(values))
    compare = re.search(rb'GBL_QUIT_SWOOP.*?\x04\x04(.{4})\x0e\x21', pulse, re.S)
    finish, = unpack_from('>f', compare[1])
    target = re.search(rb'\x04\x05\x00.([\w]+)\x04\x05\x00\x06(\w{6})\x05\x00\x01\xfd\x08', pulse, re.S)
    waypoint, module = target.groups()
    # The three onaccelerate scripts have different maximum speeds, side
    # constraints and ceiling heights. All have a five-speed gearbox.
    limits = re.search(rb'\x04\x04(.{4})\x04\x04(.{4})\x04\x04(.{4})\x05\x00', shift, re.S)
    width, offset, ceiling = unpack_from('>3f', b''.join(limits.groups()))
    caps = (70, 120, 190, 225, 420) if res.area == '510ond' else (45, 70, 105, 155, 420)
    return module, waypoint, (finish, width, offset, ceiling, *speeds, *caps)


def _dashboard(res, model):
    # Reposition the hidden number, gear and lamp nodes the way the cockpit
    # animations do. Keep their original texture coordinates (including atlas
    # digits) and draw only the visible subset each frame.
    from pack import meshes, rotation
    mdl = memoryview(res.get(model, 2002))[12:]
    mdx = res.get(model, 3008)
    root = uint(mdl, 40)
    nodes = list(_nodes(mdl, root))
    by_name = {_name(mdl, n): n for n in nodes}
    camera = by_name['camerahook']
    eye = np.frombuffer(mdl, '<f', 3, camera+16)
    view = rotation(*unpack_from('<4f', mdl, camera+28))
    meter = dict(_translations(mdl, 'meter9'))
    lights = dict(_translations(mdl, 's3'))
    digits = ('milsecondsone', 'milsecondsten', 'secondsone', 'secondsten', 'minutesone', 'minutesten')
    parts = meshes(mdl, mdx, root, np.zeros(3), np.eye(3), model, {}, room=True)
    for n in nodes:
        if not (mdl[n] & 32 and mdl[n+393]):
            continue
        tex, _, _, _, v, f = next(parts)
        name = _name(mdl, n)
        parent = uint(mdl, n+12)
        owner = _name(mdl, parent)
        if name in ('mg_strobe', 'danger'):
            continue
        widget = 0
        delta = np.zeros(3)
        stem, _, suffix = name.partition('_')
        if stem in digits:
            widget = 1+10*digits.index(stem)+int(suffix)%10
            delta = (np.frombuffer(mdl, '<f', 3, by_name[stem+'_10']+16) -
                     np.frombuffer(mdl, '<f', 3, n+16))
        elif name.startswith('geargui'):
            widget = 61+int(name[-1])
            delta = (np.frombuffer(mdl, '<f', 3, by_name['geargui00']+16) -
                     np.frombuffer(mdl, '<f', 3, n+16))
        elif name.startswith('slight'):
            widget = next(i for i, c in enumerate(('red', 'yellow', 'green'), 77) if c in name)
            delta = lights[name][-1, 1:]
        elif name.startswith('plane') or owner.startswith('plane'):
            plane = name if name.startswith('plane') else owner
            if plane != 'plane11':
                widget = 66+int(plane[-2:])
                delta = meter[plane][-1, 1:]
                if owner == plane:
                    parent = uint(mdl, parent+12)
        while parent:
            delta = rotation(*unpack_from('<4f', mdl, parent+28)) @ delta
            parent = uint(mdl, parent+12)
        v[:, :3] = (v[:, :3]+delta-eye) @ view
        v[:, 5:] = (1, .5)
        yield widget, tex, v, f


class _Art:
    def __init__(self, res, decode):
        self.res, self.decode = res, decode
        self.models, self.textures = {}, {}
        self.groups, self.vertices, self.indices = [], [], []
        self.nv = self.ni = 0

    def model(self, name, camera=False):
        from pack import geometry
        if name in self.models:
            return self.models[name]
        index = self.models[name] = len(self.models)+1
        # The overlay has no depth buffer: paint the bezel before its dials.
        parts = (sorted(_dashboard(self.res, name), key=lambda part: part[0]) if camera else
                 ((0, t, v, f) for t, _, _, v, f in geometry(self.res, name, np.zeros(3))))
        for widget, tex, v, f in parts:
            if not f.size:
                continue
            if len(v) > 65536 or not np.isfinite(v).all():
                raise ValueError(f'Invalid swoop model {name}')
            image = self.textures.setdefault(tex, len(self.textures))
            if tex.startswith('v_suprtrike'):
                # The ARE sphere gives the bike's width, but using it for
                # height too makes a full-height jump strike a low hurdle.
                self.hull = v[:, 2].min(), v[:, 2].max()
            if tex == 'k2_shield1':
                widget = 80
            elif tex.startswith('lmg_jet'):
                widget = 81
            self.groups.append(pack('<7I', index, widget, image, self.nv, len(v), self.ni, f.size))
            self.vertices.append(v)
            self.indices.append(np.ascontiguousarray(f, dtype='<u2'))
            self.nv += len(v)
            self.ni += f.size
        return index

    def write(self, out):
        from pack import tiled
        from stages import _image
        for tex in self.textures:
            if tex.startswith('mg_dash') or tex == 'mg_numbers':
                raw = self.res.diffuse(tex)
                pixels = self.decode(raw)
                pixels.thumbnail((256, 256))
                image, additive = tiled(pixels, False, tex.startswith('mg_dash')), False
            else:
                image, additive = _image(self.res, self.decode, tex, False)
            out.write(pack('<I', additive))
            out.write(image)
        for parts in (self.groups, self.vertices, self.indices):
            for part in parts:
                out.write(part)


def _track(out, res, decode, localized):
    area = res.get(res.area, 2012)
    root = fields(area)
    game = fields(area, root['minigame'])
    player = fields(area, game['player'])
    layout = _layout(res)
    art = _Art(res, decode)
    trike = next(name for i in player['models'] if (name := fields(area, i)['model']).startswith('v_supertrike'))
    art.model(trike)
    art.model(player['camera'], camera=True)
    camera = memoryview(res.get(player['camera'], 2002))[12:]
    hook = next(n for n in _nodes(camera, uint(camera, 40)) if _name(camera, n) == 'camerahook')
    eye = unpack_from('<3f', camera, hook+16)
    road, _, _ = _hook(res, player['track'], layout)
    # Both the PC finish test and the tunnel constraints are in world Y.
    road[:, 0] = road[:, 2]
    module, waypoint, rules = _rules(res, player)
    if np.any(np.diff(road[:, 0]) <= 0) or not road[0, 0] < rules[0] <= road[-1, 0]:
        raise ValueError(f'{res.area}: track does not span the finish')
    keys, triangles, objects = [road], [], []
    nk, nf = len(road), 0
    for i in game['enemies']:
        item = fields(area, i)
        name = item['track']
        # ARE contains deleted prototypes (e.g. Nar Shaddaa MGM23-26).
        # Only hooks placed by the LYT exist in the game world.
        if name not in layout:
            continue
        model = fields(area, item['models'][0])['model']
        path, pitch, yaw = _hook(res, name, layout)
        kind = {'mgf_acpad': _PAD, 'mgf_mine01': _MINE, 'mg_nar_con': _VEHICLE, 'v_swoop1': _VEHICLE}[model]
        if kind == _VEHICLE and fields(area, item['scripts'])['onhitfollower'] == 'enemyaccelpad':
            kind = _BONUS
        objects.append(pack('<6I9f', kind, art.model(model), nk, len(path), 0, 0,
                            item['sphere_radius'], pitch, yaw, *path[:, 1:].min(0), *path[:, 1:].max(0)))
        keys.append(path)
        nk += len(path)
    for i in game['obstacles']:
        item = fields(area, i)
        name = item['name']
        if name not in layout:
            continue
        mdl = memoryview(res.get(name, 2002))[12:]
        faces = _collision(mdl, res.get(name, 3008), layout[name])
        kind = _HITS[fields(area, item['scripts'])['onhitfollower']]
        model, count = 0, 0
        if kind == _EVENT:
            # spec_obst_hit plays the freighter/shuttle animation, or switches
            # on a finish arch. Its trigger is separate from the visible model.
            model = art.model(name)
            path = next((v for _, v in _translations(mdl, 'hit') if len(v) > 1), None)
            if path is None:
                path = np.zeros((1, 4), dtype='<f')
            path[:, 1:] += layout[name]
            count = len(path)
            keys.append(path)
        objects.append(pack('<6I9f', kind, model, nk, count, nf, len(faces), 0, 0, 0,
                            *faces.min((0, 1)), *faces.max((0, 1))))
        nk += count
        nf += len(faces)
        triangles.append(faces)
    text = b'\0'.join((localized(area, root['name'], res.tlk).encode(), module.lower(), waypoint, b''))
    low, high = art.hull
    out.write(pack('<10I29f', len(text), len(road), len(objects), nk, nf, len(art.textures),
                   len(art.groups), art.nv, art.ni, player['hit_points'],
                   game['cameraviewangle'], game['lateralaccel'], game['movementpersec'],
                   player['sphere_radius'], player['invince_period'], (low+high)*.5, (high-low)*.5,
                   *eye, *rules))
    out.write(text)
    for parts in (objects, keys, triangles):
        for part in parts:
            out.write(part)
    art.write(out)


def write_swoop(out, res, decode, localized):
    start = out.tell()
    out.write(pack('<4sI', b'SWP1', len(TRACKS)))
    out.write(bytes(16*len(TRACKS)))
    directory = []
    for name in TRACKS:
        res.select(name)
        pos = out.tell()
        _track(out, res, decode, localized)
        directory.append(pack('<8s2I', name.encode(), pos-start, out.tell()-pos))
    end = out.tell()
    out.seek(start+8)
    out.write(b''.join(directory))
    out.seek(end)
