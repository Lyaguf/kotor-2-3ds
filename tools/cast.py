"""Stream the campaign's shared MDL rigs, costumes and controller libraries."""
from collections import defaultdict
from struct import pack, unpack_from
import re

import numpy as np
from PIL import Image, ImageOps

from fighters import BLADE_FACES, BLADE_ROWS, _Model, _rotation, _tree
from module import fields, string, table, uint
from plot import _Payloads


# Script IDs are NOT animations.2da row numbers. Multiple script actions can
# share a source take; keep just one copy even across inherited skeletons.
_ACTIONS = {
    0: 'pause1 cpause1 default pause', 1: 'pause2 cpause2', 2: 'listen',
    3: 'meditate', 4: 'kneel', 5: 'tlknorm talk', 6: 'tlkplead', 7: 'tlkforce',
    8: 'tlklaugh', 9: 'tlksad', 10: 'getfromgnd', 11: 'getfromtbl', 12: 'pausetrd',
    13: 'pausepsn', 14: 'flirt', 15: 'usecomplp', 16: 'dance', 17: 'dance1',
    18: 'horror', 19: 'g8r1 creadyr g1r1', 20: 'disabled off', 21: 'spasm cspasm',
    22: 'sleep', 23: 'prone', 24: 'pause3', 25: 'weld', 26: 'dead cdead',
    27: 'talkinj', 28: 'listeninj', 29: 'treatinjlp', 30: 'dead1 dead3',
    31: 'kdtlkangry', 32: 'kdtlksad', 33: 'getfromgnd', 34: 'unlockdr',
    35: 'meditatesit sit', 41: 'forcerage', 42: 'diveroll', 43: 'closed close',
    44: 'pausestl stealth', 45: 'choke', 46: 'meditatestand',
    100: 'hturnl chturnl', 101: 'hturnr chturnr', 102: 'pausesh', 103: 'pausebrd',
    104: 'salute', 105: 'bow', 106: 'greeting', 107: 'taunt ctaunt',
    108: 'victory cvictory', 109: 'victory2 victory', 110: 'victory3 victory',
    112: 'inject', 113: 'usecomp', 114: 'persuade', 115: 'activate', 116: 'choke',
    117: 'throwgren', 118: 'throwgren1', 119: 'custom01 animloop01',
    120: 'treatinj', 121: 'castout1', 122: 'opencntr open', 123: 'diveroll', 124: 'scream',
    200: 'off2on activate on', 201: 'on2off deactivate off',
    202: 'close2open opening1 open', 203: 'open2close closing1 close',
    # Private playback states used by cast.c.
    300: 'walk cwalk', 301: 'run crun walk cwalk', 302: 'die cdie',
    303: 'opened1 open', 304: 'opened2 opened1 open', 305: 'closed close',
    306: 'opening2 opening1', 307: 'closing2 closing1', 308: 'on', 309: 'off',
    310: 'default pause1 cpause1', 311: 'busted dead',
    400: 'g0a1 g8a1 g1a1 b0a1 attack', 401: 'b0a1 b5a1 g0a1 attack',
    402: 'deflect f1p1 g8g1 cdodgeg parry', 403: 'cdodgeg g8g1 dodge',
    404: 'cdamages g8d1 damage', 405: 'die cdie',
}
_ACTIONS.update({204+i: f'animloop{i+1:02} animloop{i+1}' for i in range(10)})
_ACTIONS.update({36+i: _ACTIONS[204+i] for i in range(5)})
for _style in range(1, 10):
    for _i, _name in enumerate(('ga1', 'ba1', 'fp1', 'gg1', 'gd1', 'gr1')):
        _ACTIONS[600+10*_style+_i] = f'{_name[0]}{_style}{_name[1:]}'
_DIALOG = {
    'dead': 26, 'taunt': 107, 'greeting': 106, 'listen': 2, 'worship': 4,
    'salute': 104, 'bow': 105, 'talk_normal': 5, 'talk_pleading': 6,
    'talk_forceful': 7, 'talk_laughing': 8, 'talk_sad': 9, 'victory': 108,
    'scratch_head': 102, 'drunk': 13, 'inject': 112, 'flirt': 14,
    'use_computer_lp': 15, 'horror': 18, 'use_computer': 113, 'persuade': 114,
    'activate': 115, 'sleep': 22, 'prone': 23, 'ready': 19, 'pause': 0,
    'choked': 116, 'talk_injured': 27, 'listen_injured': 28,
    'kneel_talk_angry': 31, 'kneel_talk_sad': 32, 'sit_chair': 36,
    'sit_chair_drink': 37, 'sit_chair_pazak': 38, 'sit_chair_comp1': 39, 'sit_chair_comp2': 40,
}


def _actions(res):
    animations = table(res, 'animations')
    actions = dict(_ACTIONS)
    loops = set()
    for i, row in enumerate(table(res, 'dialoganimations')):
        if row['looping'] == '1':
            loops.add(10000+i)
        name = row['name']
        if name in _DIALOG:
            actions[10000+i] = actions[_DIALOG[name]]
        elif 403 <= i <= 413 or 499 <= i <= 508:
            actions[10000+i] = animations[i+(59 if i < 499 else 58)]['name']
        elif i in (510, 511):
            actions[10000+i] = animations[i+58]['name']
    return {i: names.split() for i, names in actions.items()}, loops


def _controllers(mdl, node):
    ctrl, count, _, data = unpack_from('<4I', mdl, node+56)
    for i in range(count):
        kind, _, rows, key, value, cols = unpack_from('<I4HB', mdl, ctrl+16*i)
        if rows and kind in (8, 20, 36, 132):
            yield kind, rows, cols, data+4*key, data+4*value


def _track(mdl, bone, kind, rows, cols, key, value):
    # Preserve the source key times (including long holds). Packed rotations
    # use a positive W hemisphere; store both encodings as WXYZ for playback.
    if kind == 20 and cols == 2:
        bits = np.frombuffer(mdl, '<u4', rows, value)
        v = np.empty((rows, 4), '<f')
        v[:, 1] = (bits & 2047)/1023 - 1
        v[:, 2] = (bits >> 11 & 2047)/1023 - 1
        v[:, 3] = (bits >> 22)/511 - 1
        v[:, 0] = np.sqrt(np.maximum(0, 1-(v[:, 1:]**2).sum(1)))
    else:
        width = 9 if kind == 8 and cols in (9, 19) else {8: 3, 20: 4, 36: 1, 132: 1}[kind]
        v = np.frombuffer(mdl, '<f', rows*width, value).reshape(rows, width)
        if kind == 20:
            v = v[:, [3, 0, 1, 2]]
    keys = np.empty((rows, v.shape[1]+1), '<f')
    keys[:, 0] = np.frombuffer(mdl, '<f', rows, key)
    keys[:, 1:] = v
    return pack('<4H', bone, kind, rows, keys.shape[1]) + keys.tobytes()


class _Cast:
    def __init__(self, out, res, decode):
        self.out, self.res, self.decode = out, res, decode
        self.start = out.tell()
        out.write(bytes(28))
        self.appearances = table(res, 'appearance')
        self.heads = table(res, 'heads')
        self.head_models = {row['head'] for row in self.heads}
        self.items = table(res, 'baseitems')
        self.actions, self.loops = _actions(res)
        self.bones, self.libraries, self.takes = {}, {}, {}
        self.models, self.textures, self.costumes, self.bindings = {}, {}, {}, {}
        self.mesh_index, self.tex_index = [], []
        self.pixels = _Payloads(out)

    def _put(self, data):
        pos = self.out.tell() - self.start
        self.out.write(data)
        if len(data) % 4:
            self.out.write(bytes(-len(data) % 4))
        return pos

    def _has(self, ref, kind):
        return (ref, kind) in self.res.overrides or (ref, kind) in self.res.keys

    def _bitmap(self, ref):
        return ref and (ref in self.res.offsets or (ref, 3) in self.res.overrides or
                        (ref, 3007) in self.res.overrides)

    def _image(self, ref, image, alpha, additive=False):
        from pack import tiled
        # Keep texture IDs (and thus mesh grouping and costume keys) stable.
        # Tiled images are multiples of 8x8, so no extra padding is needed.
        pixels = memoryview(tiled(image, False, alpha))[8:]
        pos = self.pixels.put((image.size, alpha), pixels) - self.start
        self.tex_index.append(pack('<I4H', pos, *image.size, alpha, additive))
        self.textures[ref] = len(self.tex_index)
        return len(self.tex_index)

    def _texture(self, ref):
        if ref in self.textures:
            return self.textures[ref]
        if not self._bitmap(ref):
            return 0
        if (ref, 3) in self.res.overrides:
            with Image.open(self.res.overrides[ref, 3]) as original:
                image = ImageOps.flip(original.convert('RGBA'))
            txi = b''
        else:
            data = self.res.diffuse(ref)
            image = self.decode(data)
            txi = data[-512:].lower()
        if self._has(ref, 2022):
            txi = self.res.get(ref, 2022).lower()
        if b'proceduretype cycle' in txi:
            atlas = [re.search(rb'num'+axis+rb'\s+(\d+)', txi) for axis in (b'x', b'y')]
            if all(atlas):
                x, y = (max(1, int(m[1])) for m in atlas)
                w, h = image.width//x, image.height//y
                # Both Peragus barriers tile vertically. Store individual
                # frames so repeating UVs never bleed into another cell.
                if (ref, x, y) in (('per_dr03a', 4, 4), ('per_dr03b', 2, 2)):
                    for i in range(x*y):
                        u, v = i % x*w, i//x*h
                        frame = image.crop((u, v, u+w, v+h))
                        self._frame(ref if not i else f'{ref}#{i}', frame, txi, x*y if not i else 1)
                    return self.textures[ref]
                image = image.crop((0, 0, w, h))
        return self._frame(ref, image, txi, b'blending additive' in txi)

    def _frame(self, ref, image, txi, additive):
        alpha = False
        if b'envmaptexture' in txi:
            ambient = image.getchannel('A').point(lambda a: (255-a)*.30)
            image = image.convert('RGB')
            image.paste((175, 192, 208), mask=ambient)
        elif ref.startswith('w_lsabre'):
            alpha = True
            image.putalpha(Image.fromarray((np.asarray(image)[:, :, :3].max(2) >= 80).astype('uint8')*255))
        else:
            lo, hi = image.getchannel('A').getextrema()
            alpha = lo < 128 <= hi
        image.thumbnail((128, 128), Image.Resampling.LANCZOS)
        dims = tuple(max(8, 1 << (n-1).bit_length()) for n in image.size)
        if image.size != dims:
            image = image.resize(dims, Image.Resampling.LANCZOS)
        return self._image(ref, image, alpha, additive)

    def _material(self, mdl, h, tex, model):
        texture = self._texture(tex)
        if texture:
            return texture
        if tex in ('', 'null'):
            texture = self._texture(model+'01') or self._texture(model)
        elif tex in ('c_drex01', 'c_bdrex01'):
            texture = self._texture('c_drexl01')
        if texture:
            return texture
        # Some retained PC models reference maps absent from TSL. Render
        # their actual MDL material color when there is no costume override.
        rgb = tuple(round(max(0., min(x, 1.))*255) for x in unpack_from('<3f', mdl, h+60))
        if rgb not in self.textures:
            return self._image(rgb, Image.new('RGB', (8, 8), rgb), False)
        return self.textures[rgb]

    def _bone(self, name):
        return self.bones.setdefault(name, len(self.bones))

    def _clip(self, rig, name):
        key = rig.ref, name
        if key not in self.takes:
            mdl, a = rig.mdl, rig.animations[name]
            length, = unpack_from('<f', mdl, a+80)
            tracks = bytearray()
            for node, bone, _ in _tree(mdl, uint(mdl, a+40)):
                for ctrl in _controllers(mdl, node):
                    # Lens flares, emitters and lights reuse mesh controller IDs.
                    if ctrl[0] == 132 and ctrl[2] != 1:
                        continue
                    tracks.extend(_track(mdl, self._bone(bone), *ctrl))
            self.takes[key] = self._put(tracks), len(tracks), length
        return self.takes[key]

    def _clips(self, rig):
        sources, visited = {}, set()
        scale = 1.
        while rig.ref not in visited:
            visited.add(rig.ref)
            for name in rig.animations:
                sources.setdefault(name, (rig, scale))
            if not self._has(rig.super, 2002):
                break
            scale *= rig.scale
            if rig.super not in self.libraries:
                self.libraries[rig.super] = _Model(self.res, rig.super)
            rig = self.libraries[rig.super]
        chosen = {}
        for action, options in self.actions.items():
            for name in options:
                if name in sources:
                    chosen[action] = name
                    break
        for name in sources:
            match = re.fullmatch(r'cut(\d{3})(w?)(l?)', name)
            if match:
                # DLG cut numbers are zero-based, with separate world / loop banks.
                action = 999 + int(match[1]) + 200*bool(match[2]) + 400*bool(match[3])
                chosen[action] = name
        clips = []
        for action, name in sorted(chosen.items()):
            source, scale = sources[name]
            offset, size, seconds = self._clip(source, name)
            # Empty takes are explicit returns to bind pose (e.g. chest closed).
            # All cue IDs fit in 16 bits. Keep the CST1 record size and offsets;
            # the upper half of the cue word records dialoganimations.2da's loop flag.
            clips.append(pack('<HHIIff', action, action in self.loops, offset if size else 0, size, seconds, scale))
        return clips

    def _model(self, ref):
        if not ref or not self._has(ref, 2002) or not self._has(ref, 3008):
            return 0
        if ref in self.models:
            return self.models[ref]
        self.models[ref] = 0
        rig = _Model(self.res, ref)
        # A floating weapon is a bare skeleton with an animated hand hook.
        # HK, Duros and Republic troops have *only* null materials and obtain
        # their bitmaps from the UTC appearance rather than the MDL.
        mounted = 'rhand' in rig.names or 'headhook' in rig.names
        if not rig.materials and not mounted:
            return 0  # Engine anchors, sound sources and invisible blockers.
        mdl, mdx = rig.mdl, self.res.get(ref, 3008)
        bones, joints, vertices, groups, hooks = [], [], [], defaultdict(list), {}
        transforms = []
        nv, radius = 0, 0.
        identity = np.eye(4, dtype='<f')
        for node, name, parent in rig.nodes:
            parent_index = hooks[parent] if parent else 0xffff
            hooks[name] = len(bones)
            pos = np.frombuffer(mdl, '<f', 3, node+16)
            quat = np.frombuffer(mdl, '<f', 4, node+28)
            base = {k: unpack_from('<f', mdl, val)[0] for k, _, width, _, val in _controllers(mdl, node)
                    if k in (36, 132) and width == 1}
            scale, alpha = base.get(36, 1.), base.get(132, 1.)
            alias = name
            # The body already drives these ancestors of the mounted head.
            if ref in self.head_models and name in ('cutscenedummy', 'rootdummy', 'torso_g', 'torsoupr_g'):
                alias = ''
            if ref == 'c_bomabeastv' and name in ('rupperarm_g01', 'rforearm_g01', 'rhand_g01'):
                alias = name[:-2]
            bones.append(pack('<HH9f', parent_index, self._bone(alias), *pos, *quat, scale, alpha))
            local = identity.copy()
            local[:3, :3], local[:3, 3] = _rotation(quat)*scale, pos
            transforms.append(transforms[parent_index] @ local if parent else local)
        # A mesh can precede its skin bones in depth-first order.
        for node_index, (node, name, _) in enumerate(rig.nodes):
            h = node+80
            if not (mdl[node] & 32 and mdl[h+313]):
                continue
            tex = string(mdl[h+88:h+120])
            if tex in ('', 'null') and (name == 'trans' or not mounted):
                continue
            texture = self._material(mdl, h, tex, ref)
            if mdl[node+1] & 8:
                xyz, uv = unpack_from('<II', mdl, h+340)
                points = np.frombuffer(mdl, '<3f', 176, xyz)[BLADE_ROWS]
                coords = np.frombuffer(mdl, '<2f', 176, uv)[BLADE_ROWS]
                n, indices, normals = len(points), BLADE_FACES, None
            else:
                stride, _, xyz, normal, _, uv = unpack_from('<6i', mdl, h+252)
                faces, count = unpack_from('<II', mdl, h+8)
                n, = unpack_from('<H', mdl, h+304)
                if not n or not count:
                    continue
                indices = np.ndarray((count, 3), '<u2', mdl, faces+26, (32, 2))
                start = uint(mdl, h+332)

                def attribute(offset, width):
                    return np.ndarray((n, width), '<f', mdx, start+offset, (stride, 4))

                points = attribute(xyz, 3)
                normals = attribute(normal, 3) if normal >= 0 else None
                coords = attribute(uv, 2) if uv >= 0 else 0
            # A joint index addresses a per-mesh inverse bind, NOT an MDL name.
            # Keep all four influences; their packed sum is exactly 255.
            v = np.zeros(n, [('p', '<3f'), ('uv', '<2f'), ('light', '<f'), ('j', '<4u2'), ('w', '4u1')])
            v['p'], v['uv'] = points, coords
            if mdl[node] & 64:
                weight, bone = unpack_from('<II', mdl, h+352)
                weights, ids = attribute(weight, 4), attribute(bone, 4)
                rotations = np.frombuffer(mdl, '<4f', len(rig.nodes), uint(mdl, h+368))
                positions = np.frombuffer(mdl, '<3f', len(rig.nodes), uint(mdl, h+380))
                lit, rest = np.zeros((n, 3), '<f'), np.zeros((n, 3), '<f')
                cumulative = np.cumsum(weights, axis=1)
                if (cumulative[:, -1] <= 0).any():
                    raise ValueError(f'{ref}: unweighted skin')
                v['w'] = np.diff(np.rint(cumulative*(255/cumulative[:, -1:])), axis=1, prepend=0)
                for i in range(int(ids.max())+1):
                    rows, slots = np.nonzero((ids == i) & (weights > 0))
                    if not len(rows):
                        continue
                    index, = unpack_from('<H', mdl, h+404+2*i)
                    bind = identity.copy()
                    bind[:3, :3], bind[:3, 3] = _rotation(rotations[index]), positions[index]
                    v['j'][rows, slots] = len(joints)
                    joints.append(pack('<I12f', index, *bind[:3].flat))
                    joint = transforms[index] @ bind
                    w = weights[rows, slots, None]
                    rest[rows] += (points[rows] @ joint[:3, :3].T + joint[:3, 3])*w
                    if normals is not None:
                        lit[rows] += (normals[rows] @ joint[:3, :3].T)*w
            else:
                v['w'][:, 0], v['j'][:, 0] = 255, len(joints)
                joints.append(pack('<I12f', node_index, *identity[:3].flat))
                joint = transforms[node_index]
                rest = points @ joint[:3, :3].T + joint[:3, 3]
                if normals is not None:
                    lit = normals @ joint[:3, :3].T
            v['light'] = 1 if normals is None else np.clip(.64 + lit @ [-.19, .23, .36], 0, 1)
            radius = max(radius, float(np.linalg.norm(rest, axis=1).max()))
            groups[texture, node_index].append(indices+nv)
            vertices.append(v)
            nv += n
        if not nv and not mounted:
            return 0
        parts, faces, ni = [], [], 0
        for (tex, node), chunks in sorted(groups.items()):
            count = sum(x.size for x in chunks)
            parts.append(pack('<IIHH', ni, count, tex, node))
            faces.extend(chunks)
            ni += count
        clips = self._clips(rig)
        if nv > 65535 or len(bones) > 512 or len(joints) > 1024:
            raise ValueError(f'{ref}: exceeds cast rig limits')
        header = pack('<6I4H', len(bones), len(joints), len(parts), nv, ni, len(clips),
                      *(hooks.get(hook, 0xffff) for hook in ('headhook', 'rhand', 'lhand')),
                      hooks.get('bullethook', hooks.get('rbullet', 0xffff)))
        data = b''.join([header, *bones, *joints, *parts, *clips, *vertices, *faces])
        self.mesh_index.append(pack('<IIf', self._put(data), len(data), radius))
        self.models[ref] = len(self.mesh_index)
        return len(self.mesh_index)

    def _costume(self, body, texture='', head='', skin='', right='', left=''):
        mesh = self._model(body)
        if not mesh:
            return 0
        key = (mesh, self._texture(texture), self._model(head), self._texture(skin),
               self._model(right), 0, self._model(left), 0)
        return self.costumes.setdefault(key, len(self.costumes)+1)

    def _weapon(self, base, item):
        model = f"{base['itemclass']}_{item.get('modelvariation', 1):03}"
        return model if self._has(model, 2002) else base['defaultmodel']

    def _equipment(self, ref, module, variants):
        data = self.res.get(ref, 2025)
        item = fields(data)
        base = self.items[item['baseitem']]
        if base['weaponwield'] in ('1', '2', '3', '4', '5', '6'):
            style = (1, 2, 3, 5, 7, 9)[int(base['weaponwield'])-1]
            mesh = self._model(self._weapon(base, item))
            if not mesh:
                return
            code = style << 16 | mesh
        elif base['bodyvar']:
            for j in item.get('propertieslist', ()):
                prop = fields(data, j)
                if prop.get('propertyname') == 59:
                    code = 0x8000 | prop['subtype']
                    break
            else:
                variant = base['bodyvar'], item.get('texturevar') or 1
                code = variants.setdefault(variant, 0x1000+len(variants))
        else:
            return
        self.bindings[2, item['baseitem'], ref, module] = code

    def _actor(self, appearance, data=None, actor=None, armor='', variation=1):
        hands = {}
        if actor:
            for i in actor.get('equip_itemlist', ()):
                slot = uint(data, uint(data, 8)+12*i)
                if slot not in (2, 16, 32):
                    continue
                ref = fields(data, i).get('equippedres')
                if not ref or not (self._has(ref, 2025) or (ref, 2025) in self.res.module):
                    continue
                d = self.res.get(ref, 2025)
                item = fields(d)
                base = self.items[item['baseitem']]
                if slot == 2:
                    armor, variation = base['bodyvar'], item.get('texturevar') or 1
                    for j in item.get('propertieslist', ()):
                        prop = fields(d, j)
                        if prop.get('propertyname') == 59:
                            appearance = prop['subtype']
                else:
                    hands[slot] = self._weapon(base, item)
        if appearance >= len(self.appearances):
            return 0
        row = self.appearances[appearance]
        body, tex = row['race'], row['racetex']
        head = skin = ''
        if row['modeltype'] == 'b':
            if row['normalhead']:
                face = self.heads[int(row['normalhead'])]
                head, skin = face['head'], face['alttexture']
            letter = armor or 'a'
            if row.get('model'+letter):
                body = row['model'+letter]
                prefix = row['tex'+letter]
                if prefix:
                    tex = next((v for v in (prefix+f'{variation:02}', prefix, prefix+'01') if self._bitmap(v)), '')
            if not self._has(body, 2002):
                body = next((v for v in (row['race'], row['modelb'], row['modela']) if self._has(v, 2002)), '')
        return self._costume(body, tex, head, skin, hands.get(16), hands.get(32))

    def collect(self):
        # Default appearance bindings also cover scripted polymorphs. Named
        # bindings retain local outfits even where two modules reuse a UTC.
        for kind, name in ((8, 'genericdoors'), (64, 'placeables')):
            for i, row in enumerate(table(self.res, name)):
                if row.get('visiblemodel') != '0':
                    self.bindings[kind, i, '', ''] = self._costume(row['modelname'])
        for i in range(len(self.appearances)):
            self.bindings[1, i, '', ''] = self._actor(i)
        variants = {}
        for module in [''] + self.res.modules:
            if module:
                self.res.select(module)
            keys = self.res.module if module else self.res.keys | self.res.overrides
            for ref, kind in keys:
                if kind == 2027:
                    data = self.res.get(ref, kind)
                    actor = fields(data)
                    appearance = actor['appearance_type']
                    self.bindings[1, appearance, ref, module] = self._actor(appearance, data, actor)
                elif kind == 2025:
                    self._equipment(ref, module, variants)
                elif kind == 2029:
                    data = self.res.get(ref, kind)
                    for i in fields(data).get('stuntlist', ()):
                        model = fields(data, i)['stuntmodel'].lower()
                        self.bindings[0, 0, model, ''] = self._costume(model)
        # Item rows point at small costume families, not a Cartesian product
        # of every UTC and UTI. Heads and all armor meshes remain shared.
        for (letter, variation), code in variants.items():
            for i, row in enumerate(self.appearances):
                if row['modeltype'] == 'b' and row.get('model'+letter):
                    suit = self._actor(i, armor=letter, variation=variation)
                    if suit != self.bindings[1, i, '', '']:
                        self.bindings[code, i, '', ''] = suit

    def finish(self):
        bindings = [pack('<HH20s12sI', kind, appearance, ref.encode('ascii'), module.encode('ascii'), value)
                    for (kind, appearance, ref, module), value in sorted(self.bindings.items()) if value]
        index = self._put(b''.join([*bindings, *(pack('<8H', *key) for key in self.costumes),
                                    *self.mesh_index, *self.tex_index]))
        end = self.out.tell()
        if end-self.start > 400*1024*1024:
            raise ValueError('Campaign cast exceeds archive budget')
        self.out.seek(self.start)
        self.out.write(pack('<4s6I', b'CST1', index, len(bindings), len(self.costumes),
                            len(self.mesh_index), len(self.tex_index), len(self.bones)))
        self.out.seek(end)
        return end-self.start


def write_cast(out, res, decode, localized):
    bank = _Cast(out, res, decode)
    selected = res._selected
    try:
        bank.collect()
        return bank.finish()
    finally:
        res.select(selected)
