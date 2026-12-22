"""Bake combat poses from the PC model hierarchy and its inherited MDL animations."""
from collections import defaultdict
from itertools import accumulate
from struct import pack, unpack_from

import numpy as np
from PIL import Image, ImageOps

from module import fields, string, table, uint


FRAMES = (8, 13, 6, 13, 12)  # ready, strike, damage, death, locomotion
START = tuple(accumulate(FRAMES, initial=0))
FIRE = START[1] + 4

# MDL saber meshes reserve 11 copies per side for the animated trail. The
# blade itself uses a four-point strip on each edge and one down the middle.
BLADE_ROWS = [92, 93, 94, 95, 0, 1, 2, 3, 4, 5, 6, 7]
BLADE_FACES = np.array([(i, i+4, i+1, i+1, i+4, i+5)
                        for i in (0, 1, 2, 4, 5, 6)], '<u2').reshape(-1, 3)


def _tree(mdl, root):
    names = uint(mdl, 184)

    def visit(node, parent):
        index, = unpack_from('<H', mdl, node+4)
        ptr = uint(mdl, names + 4*index)
        name = string(mdl[ptr:ptr+32])
        yield node, name, parent
        children, count = unpack_from('<II', mdl, node+44)
        for child in unpack_from(f'<{count}I', mdl, children):
            yield from visit(child, name)

    yield from visit(root, None)


def _rotation(q):
    # MDL node/bind quaternions are WXYZ, controller quaternions are XYZW.
    w, x, y, z = np.moveaxis(q, -1, 0)
    return np.stack((1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w),
                     2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w),
                     2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)), -1).reshape(q.shape[:-1]+(3, 3))


def _sample(mdl, animation, action, melee):
    length, = unpack_from('<f', mdl, animation+80)
    t = np.linspace(0, 1, FRAMES[action], endpoint=action not in (0, 4))
    if action == 1 and melee:
        events, count = unpack_from('<II', mdl, animation+120)
        impact = next((unpack_from('<f', mdl, e)[0]/length
                       for e in range(events, events+36*count, 36)
                       if string(mdl[e+4:e+36]) == 'hit'), 1/3)
        t = np.interp(t, [0, .54, 1], [0, impact, 1])
    t *= length
    tracks = {}
    for node, name, _ in _tree(mdl, uint(mdl, animation+40)):
        ctrl, count, _, data = unpack_from('<4I', mdl, node+56)
        for i in range(count):
            kind, _, rows, key, value, cols = unpack_from('<I4HB', mdl, ctrl+16*i)
            if kind not in (8, 20):
                continue
            keys = np.frombuffer(mdl, '<f', rows, data+4*key)
            v = np.interp(t, keys, np.arange(rows))
            a = v.astype(int)
            b = np.minimum(a+1, rows-1)
            f = (v-a).astype('<f')[:, None]
            offset = data+4*value
            if kind == 8:
                spline = cols in (9, 19)
                points = np.frombuffer(mdl, '<9f' if spline else '<3f', rows, offset)
                # Exploding droids hide subtrees by teleporting them offstage,
                # sometimes kilometres away. Keep these pieces on the wreck.
                if action == 3 and np.max(np.abs(points)) > 8:
                    continue
                if spline:
                    start, end = points[a, :3], points[b, :3]
                    out, into = start+points[a, 6:], end+points[b, 3:6]
                    value = ((1-f)**3*start + 3*f*(1-f)**2*out +
                             3*f*f*(1-f)*into + f**3*end)
                else:
                    value = points[a]*(1-f) + points[b]*f
            else:
                if cols == 2:  # packed 11:11:10, positive W hemisphere
                    bits = np.frombuffer(mdl, '<u4', rows, offset)
                    q = np.empty((rows, 4), '<f')
                    q[:, 1] = (bits & 2047)/1023 - 1
                    q[:, 2] = (bits >> 11 & 2047)/1023 - 1
                    q[:, 3] = (bits >> 22)/511 - 1
                    q[:, 0] = np.sqrt(np.maximum(0, 1-(q[:, 1:]**2).sum(1)))
                else:
                    q = np.frombuffer(mdl, '<4f', rows, offset)[:, [3, 0, 1, 2]]
                left, right = q[a], q[b]
                right[(left*right).sum(1) < 0] *= -1
                q = left*(1-f) + right*f
                value = _rotation(q / np.linalg.norm(q, axis=1, keepdims=True))
            tracks[name, kind] = value
    return tracks


class _Model:
    def __init__(self, res, ref):
        self.ref = ref
        m = self.mdl = memoryview(res.get(ref, 2002))[12:]
        self.nodes = list(_tree(m, uint(m, 40)))
        self.names = [name for _, name, _ in self.nodes]
        self.materials = {string(m[o+168:o+200]) for o, _, _ in self.nodes
                          if m[o] & 32 and m[o+393]}
        self.super = string(m[136:168])
        self.scale, = unpack_from('<f', m, 132)
        anims = unpack_from(f'<{uint(m, 92)}I', m, uint(m, 88))
        self.animations = {string(m[o+8:o+40]): o for o in anims}
        self.samples = {}

    def tracks(self, name, action, melee=False):
        key = name, action, melee
        if key not in self.samples:
            tracks = _sample(self.mdl, self.animations[name], action, melee)
            if self.ref == 'c_drdmkone' and name == 'creadyr':
                # Its rifle-ready track is a static crouch. Layer torso
                # motion from idle without inheriting the standing legs.
                torso = 'torso', 20
                pause = self.tracks('cpause1', action)[torso]
                tracks[torso] = pause @ pause[0].T @ tracks[torso]
            self.samples[key] = tracks
        return self.samples[key]

    def pose(self, clips, mount=None):
        # The head's placeholder torso chain is already animated by headhook.
        transforms = {}
        nframes = START[len(clips)] if mount is None else len(mount)
        identity = np.broadcast_to(np.eye(4, dtype='<f'), (nframes, 4, 4))
        for o, name, parent in self.nodes:
            local = identity.copy()
            local[:, :3, 3] = np.frombuffer(self.mdl, '<f', 3, o+16)
            local[:, :3, :3] = _rotation(np.frombuffer(self.mdl, '<f', 4, o+28))
            torso = name in ('cutscenedummy', 'rootdummy', 'torso_g', 'torsoupr_g')
            if mount is None or not torso:
                # The juvenile Boma's right arm has numeric suffixes absent
                # from the adult supermodel. Its numbered toes are distinct.
                bone = name
                if self.ref == 'c_bomabeastv' and name in ('rupperarm_g01', 'rforearm_g01', 'rhand_g01'):
                    bone = name[:-2]
                for start, count, (tracks, scale) in zip(START, FRAMES, clips):
                    section = local[start:start+count]
                    if (bone, 8) in tracks:
                        section[:, :3, 3] += tracks[bone, 8]*scale
                    if (bone, 20) in tracks:
                        section[:, :3, :3] = tracks[bone, 20]
            # Turret death clips consist of emitter keys and a hidden barrel.
            # The lite astromech repeats its idle in place of combat tracks.
            if self.ref.startswith('c_turret') and name in ('object02', 'main'):
                _pitch(local[START[3]:START[4]], -.68*np.linspace(0, 1, FRAMES[3]))
            if self.ref == 'l_astro02' and name == 'head':
                attack = local[START[1]:START[2]]
                lunge = np.interp(np.linspace(0, 1, len(attack)), [0, .54, 1], [0, 1, 0])
                attack[:, 1, 3] += .56*lunge
                _pitch(attack, -.36*lunge)
                _pitch(local[START[2]:START[3]], .48*np.sin(np.linspace(0, np.pi, FRAMES[2])))
                fall = np.linspace(0, 1, FRAMES[3])
                death = local[START[3]:START[4]]
                death[:, 2, 3] *= 1-.9*fall**2
                _pitch(death, 1.2*fall)
            base = transforms[parent] if parent else mount
            transforms[name] = local if base is None else base @ local
        return transforms

    def meshes(self, res, pose, override):
        m = self.mdl
        mdx = res.get(self.ref, 3008)
        for node, name, _ in self.nodes:
            h = node+80
            if not (m[node] & 32 and m[h+313]):
                continue
            tex = string(m[h+88:h+120])
            if override and not tex.startswith('w_'):
                tex = override
            if tex == 'null':
                continue
            if m[node+1] & 8:
                xyz, uv = unpack_from('<II', m, h+340)
                points = np.frombuffer(m, '<3f', 176, xyz)[BLADE_ROWS]
                coords = np.frombuffer(m, '<2f', 176, uv)[BLADE_ROWS]
                n, indices = len(points), BLADE_FACES
            else:
                stride, _, xyz, normal, _, uv = unpack_from('<6i', m, h+252)
                faces, count = unpack_from('<II', m, h+8)
                indices = np.ndarray((count, 3), '<u2', m, faces+26, (32, 2))
                n, = unpack_from('<H', m, h+304)
                start = uint(m, h+332)

                def attribute(offset, width):
                    return np.ndarray((n, width), '<f', mdx, start+offset, (stride, 4))

                points, normals = attribute(xyz, 3), attribute(normal, 3)
                coords = attribute(uv, 2) if uv >= 0 else 0
            if m[node] & 64:
                # The MDX indexes a *mesh-local* palette. Entries refer to
                # depth-first bone order, not the MDL node-name table.
                weight, bone = unpack_from('<II', m, h+352)
                weights, bones = attribute(weight, 4), attribute(bone, 4)
                rot = np.frombuffer(m, '<4f', len(self.nodes), uint(m, h+368))
                pos = np.frombuffer(m, '<3f', len(self.nodes), uint(m, h+380))
                frames = np.zeros((len(pose[name]), n, 3), '<f')
                lit = np.zeros((n, 3), '<f')
                for i in range(int(bones.max())+1):
                    idx, = unpack_from('<H', m, h+404+2*i)
                    rows, slots = np.nonzero((bones == i) & (weights > 0))
                    w = weights[rows, slots, None]
                    bind = np.eye(4, dtype='<f')
                    bind[:3, :3], bind[:3, 3] = _rotation(rot[idx]), pos[idx]
                    joint = pose[self.names[idx]] @ bind
                    frames[:, rows] += (points[rows] @ joint[:, :3, :3].transpose(0, 2, 1)
                                        + joint[:, None, :3, 3])*w
                    lit[rows] += (normals[rows] @ joint[0, :3, :3].T)*w
            else:
                joint = pose[name]
                frames = points @ joint[:, :3, :3].transpose(0, 2, 1) + joint[:, None, :3, 3]
                if not tex.startswith('w_lsabre'):
                    lit = normals @ joint[0, :3, :3].T
            verts = np.empty((n, 7), '<f')
            verts[:, :3] = frames[0]
            verts[:, 3:5] = coords
            verts[:, 5] = (1 if tex.startswith('w_lsabre') else
                           np.clip(.64 + lit @ [-.19, .23, .36], 0, 1))
            verts[:, 6] = .5
            yield tex, verts, indices, frames


def _pitch(joint, angle):
    half = angle.astype('<f')*.5
    zero = np.zeros_like(half)
    pitch = _rotation(np.stack((np.cos(half), np.sin(half), zero, zero), 1))
    joint[:, :3, :3] = pitch @ joint[:, :3, :3]


def _actions(model, style, ranged):
    if 'creadyr' in model.animations:
        attack = 'b0a1' if ranged else 'g0a1'
        if attack not in model.animations:
            attack = 'g0a1' if ranged else 'b0a1'
        ready = 'cpause1' if model.ref == 'c_drdmkone' and not ranged else 'creadyr'
        return ready, attack, 'cdamages', 'cdie', 'cwalk'
    family = 'b' if style in (5, 6, 7, 9) else 'g'
    return f'g{style}r1', f'{family}{style}a1', f'g{style}d1', 'die', 'walk'


class _SharedData:
    """Actors and sectors use offsets into the same first-use-ordered bank."""

    def __init__(self):
        self.offsets = {}
        self.size = 0

    def add(self, data):
        # Bytes keys compare the entire payload even on a hash collision.
        offset = self.offsets.setdefault(data, self.size)
        if offset == self.size:
            self.size += len(data)
        return offset

    def refs(self, records):
        offsets = [self.add(record) for record in records]
        return pack(f'<{len(offsets)}I', *offsets)


class Fighters:
    def __init__(self, res, decode):
        self.res, self.decode = res, decode
        self.pool = _SharedData()
        self.appearances = table(res, 'appearance')
        self.heads = table(res, 'heads')
        self.items = table(res, 'baseitems')
        self.models, self.textures, self.visuals = {}, {}, {}
        self.blobs = []

    def _model(self, ref):
        if ref not in self.models:
            self.models[ref] = _Model(self.res, ref)
        return self.models[ref]

    def _clips(self, model, style, ranged):
        library = model
        while not library.animations:
            library = self._model(library.super)
        actions = _actions(library, style, ranged)
        clips = []
        for action, name in enumerate(actions):
            source, scale = model, 1
            while name not in source.animations and source.super != 'null':
                scale *= source.scale
                source = self._model(source.super)
            if action == 4 and name not in source.animations:
                break  # Stationary rigs have no authored locomotion.
            clips.append((source.tracks(name, action, action == 1 and not ranged), scale))
        return clips

    def _texture(self, ref, size):
        from pack import tiled

        if (ref, size) not in self.textures:
            if (ref, 3) in self.res.overrides:
                with Image.open(self.res.overrides[ref, 3]) as original:
                    image = ImageOps.flip(original.convert('RGBA'))
                metal = False
            else:
                data = self.res.diffuse(ref)
                image = self.decode(data)
                metal = b'envmaptexture' in data[-512:].lower()
            # PC metal maps store reflectivity, not transparency, in alpha.
            # Bake a little ambient reflection before dropping that channel.
            blade = ref.startswith('w_lsabre')
            if metal:
                ambient = image.getchannel('A').point(lambda a: (255-a)*.30)
                image = image.convert('RGB')
                image.paste((175, 192, 208), mask=ambient)
            elif not blade:
                image = image.convert('RGB')
            image.thumbnail((size, size), Image.Resampling.LANCZOS)
            if blade:
                # The additive halo is on two intersecting planes. Cut out
                # their dark borders for the opaque/alpha-test 3DS shader.
                rgb = np.asarray(image)[:, :, :3].max(2)
                image.putalpha(Image.fromarray((rgb >= 80).astype('uint8')*255))
            self.textures[ref, size] = tiled(image, False, blade)
        return self.textures[ref, size]

    def _costume(self, data, actor, slot):
        if actor is None:
            return 'pmbbm', '', 'pmha01', '', None
        row = self.appearances[actor['appearance_type']]
        body, tex = row['race'], row['racetex']
        head = skin = ''
        outfit = {}
        for i in actor['equip_itemlist']:
            s = uint(data, uint(data, 8)+12*i)
            if (s == 2 and row['modeltype'] == 'b') or (s == 32 and slot == 16):
                outfit[s] = fields(self.res.get(fields(data, i)['equippedres'], 2025))
        if row['modeltype'] == 'b':
            h = self.heads[int(row['normalhead'])]
            head, skin = h['head'], h['alttexture']
            if 2 in outfit:
                armor = outfit[2]
                letter = self.items[armor['baseitem']]['bodyvar']
                body = row['model'+letter] or body
                if row['tex'+letter]:
                    tex = row['tex'+letter] + f"{armor['texturevar']:02}"
        if tex and tex not in self.res.offsets and not any((tex, t) in self.res.overrides for t in (3, 3007)):
            tex = ''  # e.g. the Gand row names the model, not its _d bitmap
        return body, tex, head, skin, outfit.get(32)

    def add(self, data, actor, weapon, variation, slot):
        body, tex, head, skin, other = self._costume(data, actor, slot)
        rig = self._model(body)
        if rig.materials == {tex}:
            tex = ''
        ranged = bool(int(weapon.get('rangedweapon') or 0))
        right = left = ''
        if slot in (16, 32) and variation is not None and 'rhand' in rig.names:
            right = f"{weapon['itemclass']}_{variation:03}"
            if other:
                base = self.items[other['baseitem']]
                left = f"{base['itemclass']}_{other['modelvariation']:03}"
        if right:
            style = {'1': 1, '2': 2, '3': 3, '4': 5, '5': 7, '6': 9}[weapon['weaponwield']]
            if left:
                style = 6 if ranged else 4
        else:
            style = 8 if 'rhand' in rig.names else 5
        return self._intern(body, tex, head, skin, right, left, style, ranged)

    def _intern(self, *key):
        if key not in self.visuals:
            blob = self._export(self._model(key[0]), *key[1:])
            self.visuals[key] = len(self.blobs)
            self.blobs.append(blob)
        return self.visuals[key]

    def _export(self, rig, tex, head, skin, right, left, style, ranged):
        clips = self._clips(rig, style, ranged)
        pose = rig.pose(clips)
        meshes = list(rig.meshes(self.res, pose, tex))
        if head:
            face = self._model(head)
            meshes.extend(face.meshes(self.res, face.pose(clips, pose['headhook']), skin))
        # Keep the authored ground plane of hovering creatures. Exclude
        # extended weapons from the camera bounds and foot contact plane.
        low = np.minimum.reduce([frames[:, :, 2].min(1) for _, _, _, frames in meshes])
        floor = low[0] if low[0] < .25 else 0
        # Some deaths land below the scene floor (especially flying mines).
        # Move the whole rig, including handheld items, up to contact.
        lift = np.maximum(0, floor-low-.025)
        height = max(v[:, 2].max() for _, v, _, _ in meshes)-floor
        radius = np.sqrt(max((v[:, :2]**2).sum(1).max() for _, v, _, _ in meshes))
        muzzle = pose.get('rbullet')
        for part, hook in ((right, 'rhand'), (left, 'lhand')):
            if part:
                item = self._model(part)
                mount = item.pose((), pose[hook])
                meshes.extend(item.meshes(self.res, mount, ''))
                if hook == 'rhand':
                    muzzle = mount.get('bullethook')
        fire = np.zeros(3, '<f')
        if ranged and muzzle is not None:
            fire[:] = muzzle[FIRE, :3, 3]
            fire[2] += lift[FIRE]-floor
        groups = defaultdict(list)
        vertices, offsets = [], []
        nv = 0
        for texture, verts, indices, frames in meshes:
            groups[texture].append(indices + nv)
            frames -= verts[None, :, :3]
            frames[:, :, 2] += lift[:, None]
            verts[:, 2] -= floor
            vertices.append(verts)
            offsets.append(frames)
            nv += len(verts)
        if nv > 65535 or len(groups) > 128:
            raise ValueError(f'{rig.ref} exceeds fighter geometry limits')
        batches, faces, textures = [], [], []
        ni = 0
        for i, (texture, chunks) in enumerate(groups.items()):
            count = sum(chunk.size for chunk in chunks)
            batches.append(pack('<III', ni, count, i))
            faces.extend(chunks)
            ni += count
            textures.append(self._texture(texture, 256 if i == 0 else 128))
        header = pack('<IIII5f', nv, ni, len(batches), len(textures), height, radius, *fire)
        motion = np.concatenate(offsets, axis=1)
        motion *= 4096
        np.rint(motion, out=motion)
        if not (motion.min() >= -32768 and motion.max() <= 32767):
            raise ValueError(f'{rig.ref} exceeds fighter animation range')
        deltas = motion.astype('<i2')
        refs = self.pool.refs(textures)
        poses = [b''.join((pack('<I', count), deltas[start:start+count]))
                 for start, count in zip(START, FRAMES[:len(clips)])]
        if len(clips) < len(FRAMES):
            poses.append(pack('<I', 0))  # Fixed turret: no locomotion keys.
        return b''.join([header, *batches, *vertices, *faces, refs, self.pool.refs(poses)])
