"""Compile KOTOR II's two follower battles and the GIT-driven hangar defence."""
from collections import defaultdict
from math import cos, radians
from struct import pack, unpack_from

import numpy as np

from fighters import Fighters, FRAMES, _Model, _rotation, _tree
from module import fields, table, uint


MODULES = ('107per', '421dxn', '505ond')
FIGHTER, BOARDER, EXTRA, BARREL = range(4)
NONE = 0xffffffff


def _layout(res):
    lines = res.get(res.area, 3000).decode('latin1').lower().splitlines()
    start = next(i+1 for i, line in enumerate(lines) if 'trackcount' in line)
    return {name: np.array(xyz, '<f') for name, *xyz in
            (line.split() for line in lines[start:start+int(lines[start-1].split()[1])])}


def _track(model, origin):
    """Evaluate the whole MDL parent chain, including the Onderon banking hook."""
    mdl = model.mdl
    anim = model.animations['track']
    duration, = unpack_from('<f', mdl, anim+80)
    times = np.linspace(0, duration, round(duration*30)+1)
    controls = {}
    for node, name, _ in _tree(mdl, uint(mdl, anim+40)):
        ctrl, count, _, data = unpack_from('<4I', mdl, node+56)
        for i in range(count):
            kind, _, rows, key, value, cols = unpack_from('<I4HB', mdl, ctrl+16*i)
            if kind not in (8, 20):
                continue
            keys = np.frombuffer(mdl, '<f', rows, data+4*key)
            phase = np.interp(times, keys, np.arange(rows))
            a = phase.astype(int)
            b = np.minimum(a+1, rows-1)
            t = (phase-a).astype('<f')[:, None]
            offset = data+4*value
            if kind == 8:
                spline = cols in (9, 19)
                points = np.frombuffer(mdl, '<9f' if spline else '<3f', rows, offset)
                start, end = points[a, :3], points[b, :3]
                if spline:
                    left = start + points[a, 6:]
                    right = end + points[b, 3:6]
                    pos = ((1-t)**3*start + 3*t*(1-t)**2*left +
                           3*t*t*(1-t)*right + t**3*end)
                else:
                    pos = (1-t)*start + t*end
                controls[name, kind] = pos
            else:
                if cols == 2:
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
                q = left*(1-t) + right*t
                controls[name, kind] = _rotation(q / np.linalg.norm(q, axis=1, keepdims=True))
    poses = {}
    for node, name, parent in model.nodes:
        pose = np.broadcast_to(np.eye(4, dtype='<f'), (len(times), 4, 4)).copy()
        pose[:, :3, 3] = np.frombuffer(mdl, '<f', 3, node+16)
        if (name, 8) in controls:
            pose[:, :3, 3] += controls[name, 8]
        pose[:, :3, :3] = controls.get((name, 20), _rotation(np.frombuffer(mdl, '<f', 4, node+28)))
        poses[name] = poses[parent] @ pose if parent else pose
        if name == 'modelhook':
            hook = poses[name]
            hook[:, :3, 3] += origin
            return duration, hook[:, :3, [3, 0, 1]].transpose(0, 2, 1).copy()
    raise ValueError(f'{model.ref}: missing modelhook')


def _bind(model):
    return model.pose((), np.eye(4, dtype='<f')[None])


def _visual(lib, model, soldier=None):
    # The hangar soldiers use the full inherited rifle skeleton, including the
    # equipped UTI on rhand. Other models are moved rigidly by their track.
    lengths = [0., 0., 0.]
    clips = []
    if soldier:
        for action, animation in enumerate(('runrf', 'b7a1', 'die')):
            source, scale = model, 1
            while animation not in source.animations:
                scale *= source.scale
                source = lib._model(source.super)
            clips.append((source.tracks(animation, action), scale))
            lengths[action], = unpack_from('<f', source.mdl, source.animations[animation]+80)
    pose = model.pose(clips) if clips else _bind(model)
    parts = list(model.meshes(lib.res, pose, ''))
    if soldier:
        rifle = lib._model(soldier)
        parts.extend(rifle.meshes(lib.res, rifle.pose((), pose['rhand']), ''))
    counts = FRAMES[:3] if clips else (1, 0, 0)
    # Omit billboard crosshairs, flares and glass; the live sight and muzzle
    # flash are projected by turret.c instead of baking their idle poses.
    skip = {'mgf_glass01', 'mgf_gunflare', 'mgf_target02', 'mgf_target04', 'per_target'}
    groups = defaultdict(list)
    total = sum(len(v) for tex, v, _, _ in parts if tex not in skip)
    if not 0 < total <= 65536:
        raise ValueError(f'{model.ref}: invalid turret vertex count {total}')
    verts = np.empty((sum(counts), total, 7), '<f')
    start = 0
    for tex, v, faces, positions in parts:
        if tex in skip:
            continue
        block = verts[:, start:start+len(v)]
        block[:, :, :3] = positions
        block[:, :, 3:] = v[:, 3:]
        groups[tex].append(faces + start)
        start += len(v)
    if not np.isfinite(verts).all():
        raise ValueError(f'{model.ref}: invalid vertices')
    batches, textures, indices = [], [], []
    for tex, pieces in groups.items():
        additive = tex.startswith(('mgf_led', 'mgf_hud', 'mgf_bluethrust', 'lmg_jet'))
        batches.append(pack('<II', sum(f.size for f in pieces), additive))
        textures.append(lib._texture(tex, 256 if not indices else 128))
        indices.extend(pieces)
    header = pack('<6I3f', total, sum(f.size for f in indices), len(batches), *counts, *lengths)
    return b''.join([header, *batches, verts, *indices, *textures])


def _xyz(row):
    return np.array([row[k+'position'] for k in 'xyz'], '<f')


def _hangar(res, lib, visual, targets, tracks, frames):
    git = res.get(res.area, 2023)
    root = fields(git)
    waypoints = {w['tag'].lower(): _xyz(w) for w in (fields(git, i) for i in root['waypointlist'])}
    # The four WP_NN_MM chains are selected by k_sith_spawn's d4(). Each
    # ends inside the SithExit trigger, not at the last walkmesh triangle.
    routes = defaultdict(dict)
    for tag, pos in waypoints.items():
        if tag.startswith('wp_') and tag[3:5].isdigit():
            _, route, step = tag.split('_')
            routes[int(route)][int(step)] = pos
    for route in sorted(routes):
        points = [waypoints['wp_target_enter'], *[p for _, p in sorted(routes[route].items())]]
        tracks.append(pack('<IIf', len(frames), len(points), 0))
        frames.extend(pack('<3f24x', *pos) for pos in points)
    script = res.get('a_hangar_timer', 2010)
    if script[23:25] != b'\x04\x03':
        raise ValueError('Unrecognized hangar spawn script')
    count, = unpack_from('>I', script, 25)
    delay = script.index(b'\x05\x00\x00\x07\x02', script.index(b'g_sithtroop008'))
    if script[delay-6:delay-4] != b'\x04\x04':  # CONSTF before DelayCommand
        raise ValueError('Unrecognized hangar spawn interval')
    interval, = unpack_from('>f', script, delay-4)
    speeds = table(res, 'creaturespeed')
    actors = {}

    def soldier(ref, role, spawn, delay):
        if ref not in actors:
            utc = res.get(ref, 2027)
            actor = fields(utc)
            appearance = lib.appearances[actor['appearance_type']]
            equipped = fields(utc, actor['equip_itemlist'][0])['equippedres']
            weapon = fields(res.get(equipped, 2025))
            rifle = f"{lib.items[weapon['baseitem']]['itemclass']}_{weapon['modelvariation']:03}"
            model = visual(appearance['race'], rifle)
            actors[ref] = (model, actor['currenthitpoints'], float(appearance['hitradius']),
                           float(speeds[actor['walkrate']]['runrate']))
        model, hp, radius, speed = actors[ref]
        targets.append(pack('<6I6f', role, 0, model, 0, 0, hp, delay, radius, speed, *spawn))

    for i in range(count):
        soldier('g_sithtroop008', BOARDER, waypoints['wp_target_enter'], .5+i*interval)
    for i in root['creature list']:
        instance = fields(git, i)
        ref = instance['templateresref']
        if fields(res.get(ref, 2027))['tag'].lower() == 'extrasith':
            soldier(ref, EXTRA, _xyz(instance), 0.)
    places = table(res, 'placeables')
    for i in root['placeable list']:
        instance = fields(git, i)
        template = fields(res.get(instance['templateresref'], 2044))
        pos = [instance[k] for k in 'xyz']
        if template['tag'].lower() == 'targetdummy':
            dummy = pos
        if template['onuserdefined'] == 'a_barrelexplode':
            model = visual(places[template['appearance']]['modelname'])
            targets.append(pack('<6I6f', BARREL, 0, model, 0, 0, template['currenthp'],
                                0., .39, 0., *pos))
    poison = table(res, 'poison')[12]
    return dummy, [float(poison[k]) for k in ('period', 'duration', 'dam_hp')]


def _write_map(out, res, decode, localized):
    are = res.get(res.area, 2012)
    area = fields(are)
    game = fields(are, area['minigame'])
    player = fields(are, game['player'])
    lib = Fighters(res, decode)
    layout = _layout(res)
    targets, tracks, frames, guns, models = [], [], [], [], {}
    frame_count = 0

    def visual(ref, rifle=None):
        return models.setdefault((ref, rifle), len(models))

    def banks(owner, mounts):
        for index in owner['gun_banks']:
            bank = fields(are, index)
            bullet = fields(are, bank['bullet'])
            mount = mounts[f"gunbank{bank['bankid']}"][0, :3, 3]
            gun, muzzle = NONE, mount
            if bank['gun_model'] != 'mgg_null':
                gun = visual(bank['gun_model'])
                muzzle = mount + _bind(lib._model(bank['gun_model']))['bullethook0'][0, :3, 3]
            # The infantry gun uses units/ms, unlike the follower guns.
            speed = bullet['speed'] * (1000 if not game['enemies'] else 1)
            guns.append(pack('<II13f', gun, bullet['damage'], speed, bullet['lifespan'],
                             bullet['rate_of_fire'], bank.get('sensing_radius', 0),
                             cos(radians(bank.get('horiz_spread', 0))),
                             cos(radians(bank.get('vert_spread', 0))), bank.get('inaccuracy', 0),
                             *mount, *muzzle))

    origin = layout[player['track']] + _bind(lib._model(player['track']))['modelhook'][0, :3, 3]
    camera = _bind(lib._model(player['camera']))['camerahook'][0, :3, 3]
    hull = NONE
    for i in player['models']:
        part = fields(are, i)
        ref = part['model']
        model = lib._model(ref)
        if 'gunbank0' in model.names:
            cockpit = visual(ref)
            banks(player, _bind(model))
        elif not part['rotatingmodel']:
            hull = visual(ref)
    title = localized(are, area['name'], res.tlk)
    loss = ''
    duration = reserve = 0
    dummy = poison = (0., 0., 0.)
    if not game['enemies']:
        dummy, poison = _hangar(res, lib, visual, targets, tracks, frames)
        frame_count = len(frames)
    else:
        heart = res.get(fields(res.get('module', 2014))['mod_onheartbeat'], 2010)
        hit = res.get(fields(are, player['scripts'])['ondamage'], 2010)
        # k_*_modheart stores the escape timeout as its global float. The
        # damage scripts end the fight below the 2,000-HP reserve, not at 0.
        if heart[23:25] != b'\x04\x04':
            raise ValueError('Unrecognized turret timer')
        duration, = unpack_from('>f', heart, 25)
        reserve, = unpack_from('>I', hit, hit.index(b'\x05\x00\x02\x68\x01\x04\x03')+7)
        bark = hit.index(b'\x05\x00\x02\xd0\x05\x04\x03', hit.index(b'Invisible'))+7
        ref, = unpack_from('>I', hit, bark)
        loss = localized(pack('<II', 0, ref), 0, res.tlk)
        for i in game['enemies']:
            enemy = fields(are, i)
            ref = fields(are, enemy['models'][0])['model']
            targets.append(pack('<6I6f', FIGHTER, len(tracks), visual(ref), len(guns),
                                len(enemy['gun_banks']), enemy['hit_points'], 0., enemy['sphere_radius'],
                                0., 0., 0., 0.))
            banks(enemy, _bind(lib._model(ref)))
            track = enemy['track']
            seconds, path = _track(lib._model(track), layout[track])
            tracks.append(pack('<IIf', frame_count, len(path), seconds))
            frames.append(path)
            frame_count += len(path)
    strings = [(s+'\0').encode('utf-8') for s in (title, loss)]
    yaw_min, yaw_max = ((0., 0.) if player['tunnelinfinite'][2] else
                        (radians(player['tunnelzneg']), radians(player['tunnelzpos'])))
    out.write(pack('<12I25f', len(targets), len(tracks), frame_count, len(guns), len(models),
                   len(player['gun_banks']), cockpit, hull, player['hit_points'], reserve,
                   *map(len, strings), *origin, *camera, *dummy,
                   game['near_clip'], game['far_clip'], radians(game['cameraviewangle']),
                   yaw_min, yaw_max, radians(player['tunnelxneg']), radians(player['tunnelxpos']),
                   radians(player['start_offset_x']), -radians(player['start_offset_z']),
                   radians(game['movementpersec']), radians(game['lateralaccel']),
                   player['sphere_radius'], duration, *poison))
    for chunks in (strings, targets, tracks, frames, guns):
        out.writelines(chunks)
    for ref, rifle in models:
        out.write(_visual(lib, lib._model(ref), rifle))


def write_turret(out, res, decode, localized):
    """Write a self-relative directory; only the selected arena is loaded."""
    start, previous = out.tell(), res._selected
    out.write(pack('<4sI', b'TUR1', len(MODULES)))
    out.write(bytes(16*len(MODULES)))
    try:
        for i, module in enumerate(MODULES):
            res.select(module)
            offset = out.tell()
            _write_map(out, res, decode, localized)
            end = out.tell()
            out.seek(start+8+16*i)
            out.write(pack('<8sII', module.encode('ascii'), offset-start, end-offset))
            out.seek(end)
    finally:
        if previous is None:
            res.select_global()
        else:
            res.select(previous)
