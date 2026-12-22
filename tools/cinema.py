"""Compile DLG camera MDLs, body framing heights and PC lens settings."""
from struct import Struct, unpack_from

import numpy as np

from module import fields, string, table, uint


_HEADER = Struct('<4s5I')
_CLIP = Struct('<12s20sIIfII')
_EFFECT = Struct('<4f5I')


def _array(m, p):
    start, count = unpack_from('<2I', m, p)
    return unpack_from(f'<{count}I', m, start)


def _height(m):
    # Most hooks are children of the root. Some droids have an articulated
    # hook; accumulate only the world-Z row of their bind transforms. For a
    # model without one, frame the top of its transformed mesh bounds.
    names = _array(m, 184)
    top = 0.0

    def visit(node, axis, z):
        nonlocal top
        x, y, h, w, a, b, c = unpack_from('<7f', m, node + 16)
        z += axis[0]*x + axis[1]*y + axis[2]*h
        name = names[unpack_from('<H', m, node + 4)[0]]
        if string(m[name:name+32]) == 'camerahook':
            return z
        i, j, k = axis
        axis = (i*(1-2*(b*b+c*c)) + 2*j*(a*b+w*c) + 2*k*(a*c-w*b),
                2*i*(a*b-w*c) + j*(1-2*(a*a+c*c)) + 2*k*(b*c+w*a),
                2*i*(a*c+w*b) + 2*j*(b*c-w*a) + k*(1-2*(a*a+b*b)))
        if m[node] & 32:
            box = unpack_from('<6f', m, node + 100)
            top = max(top, z + sum(v*box[n if v < 0 else n+3] for n, v in enumerate(axis)))
        for child in _array(m, node + 44):
            hook = visit(child, axis, z)
            if hook is not None:
                return hook

    hook = visit(uint(m, 40), (0, 0, 1), 0)
    return hook if hook is not None else top + 0.1 if top else 0


def _clips(m):
    # Camera rigs in both installations have an identity root and one child
    # (variously named camerahook, camerhook and camera01). The hook's position
    # controller is additive, its orientation controller absolute, in XYZW order.
    root = uint(m, 40)
    hook, = _array(m, root + 44)
    base = np.frombuffer(m, '<f', 3, hook + 16)
    if unpack_from('<7f', m, root + 16) != (0, 0, 0, 1, 0, 0, 0):
        raise ValueError('Non-identity camera model root')
    for anim in _array(m, 88):
        name = string(m[anim+8:anim+40])
        if not (name.startswith('cut') and name.endswith('w') and name[3:-1].isdigit()):
            raise ValueError(f'Unknown camera take {name!r}')
        seconds, = unpack_from('<f', m, anim + 80)
        parent = uint(m, anim + 40)
        node, = _array(m, parent + 44)
        if uint(m, parent + 60) or not 0 < seconds < float('inf'):
            raise ValueError(f'Invalid camera root or duration: {name}')
        controllers, count, _, data = unpack_from('<4I', m, node + 56)
        tracks = {}
        for i in range(count):
            kind, _, n, times, values, width = unpack_from('<I4HB', m, controllers + i*16)
            if (kind, width) not in ((8, 3), (20, 4)) or not n or kind in tracks:
                raise ValueError(f'Unsupported camera controller: {name} {kind}/{width}')
            keys = np.empty((n, width+1), '<f')
            keys[:, 0] = np.frombuffer(m, '<f', n, data + times*4)
            keys[:, 1:] = np.frombuffer(m, '<f', n*width, data + values*4).reshape(n, width)
            if kind == 8:
                keys[:, 1:] += base
            else:
                norms = np.linalg.norm(keys[:, 1:], axis=1)
                if (norms == 0).any():
                    raise ValueError(f'Null camera rotation: {name}')
                keys[:, 1:] /= norms[:, None]
            if not np.isfinite(keys).all() or (np.diff(keys[:, 0]) < 0).any():
                raise ValueError(f'Invalid camera track: {name}')
            tracks[kind] = keys
        yield int(name[3:-1]), seconds, tracks[8], tracks[20]


def write_cinema(out, res, decode, localized):
    """Write one relative-offset CIN1 section. GIT shots live in WorldCamera."""
    models = {}
    for module, _, _, data in res.effective((2029,)):
        name = fields(data).get('cameramodel')
        if name:
            key = name, 2002
            scope = module if key in res.module and key not in res.overrides else ''
            if (scope, name) not in models:
                models[scope, name] = res.get(*key)

    res.select_global()
    try:
        heights = {'': 0.0}

        def height(ref):
            if ref not in heights:
                key = ref, 2002
                heights[ref] = (_height(memoryview(res.get(*key))[12:])
                                if key in res.keys or key in res.overrides else 0.0)
            return heights[ref]

        bodies = np.asarray([height(row['race']) or height(row['modelb']) or height(row['modela'])
                             for row in table(res, 'appearance')], '<f')
        props = np.asarray([height(row['modelname']) for row in table(res, 'placeables')], '<f')
        pulls = np.asarray([float(row['cu_pb_range'] or 0) for row in table(res, 'dialoganimations')], '<f')
        effects = table(res, 'videoeffects')
    finally:
        res.select('001ebo')

    start = out.tell()
    count = sum(uint(m, 12 + 92) for m in models.values())
    out.write(_HEADER.pack(b'CIN1', count, len(bodies), len(props), len(pulls), len(effects)))
    for a in (bodies, props, pulls):
        out.write(a)
    for row in effects:
        color = (1, 1, 1, 1)
        if int(row['enablesaturation']):
            color = [float(row[k]) for k in ('modulationred_pc', 'modulationgreen_pc',
                                             'modulationblue_pc', 'saturation_pc')]
        out.write(_EFFECT.pack(*color, *(int(row[k]) for k in ('enablescannoise', 'enableclairvoyance',
            'enableforcesight', 'enableclairvoyancefull', 'enablefury'))))
    directory = out.tell()
    out.seek(_CLIP.size * count, 1)
    records = bytearray()
    for (scope, name), data in sorted(models.items()):
        if len(scope) >= 12 or len(name) >= 20:
            raise ValueError(f'Camera identifier too long: {scope}/{name}')
        for number, seconds, positions, rotations in _clips(memoryview(data)[12:]):
            records.extend(_CLIP.pack(scope.encode(), name.encode(), number, out.tell() - start,
                                      seconds, len(positions), len(rotations)))
            out.write(positions)
            out.write(rotations)
    end = out.tell()
    out.seek(directory)
    out.write(records)
    out.seek(end)
