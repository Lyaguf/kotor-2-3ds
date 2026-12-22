"""Validate the native layout and all effective installed object records."""
import argparse
from collections import Counter
from ctypes import alignment, sizeof
from io import BytesIO
from math import atan2, cos, isclose, radians, sin
from pathlib import Path
import shutil
from struct import unpack_from
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE / 'tools'))
from module import fields, table, uint
from objects import (MemberObject, WorldCamera, WorldItem, WorldObject, WorldPoint,
                     WorldPos, write_objects, write_template)
from resources import Resources
from skirmish import CombatBonus, CombatObject
from story import localized


TYPES = {2027: 1, 2025: 2, 2032: 4, 2042: 8, 2058: 32, 2044: 64, 2051: 128, 2040: 256, 2035: 512}
EVENTS = '''ENTER EXIT LOAD START HEARTBEAT USER SPAWN DIALOG USE CLICK OPEN CLOSE FAIL
UNLOCK LOCK DIE DAMAGE NOTICE DISTURB ACQUIRE LOSE ATTACK END_ROUND END_DIALOG BLOCKED
SPELL TRAP DISARM DYING RESPAWN REST LEVEL EXHAUST'''.split()


def check_abi(cc):
    # Compare every offset and extent, not just the total (tail padding or a
    # field-order change could otherwise leave a valid-looking stream length).
    checks = ['#include <stddef.h>', '#include "world.h"']
    for t in (WorldObject, WorldCamera, WorldItem, WorldPos, WorldPoint, MemberObject, CombatObject, CombatBonus):
        name = t.__name__
        checks.append(f'_Static_assert(sizeof({name}) == {sizeof(t)}, "{name} size");')
        checks.append(f'_Static_assert(_Alignof({name}) == {alignment(t)}, "{name} alignment");')
        for field, kind in t._fields_:
            checks.append(f'_Static_assert(offsetof({name}, {field}) == {getattr(t, field).offset} && '
                          f'sizeof((({name}*)0)->{field}) == {sizeof(kind)}, "{name}.{field}");')
    for i, event in enumerate(EVENTS):
        checks.append(f'_Static_assert(WE_{event} == {i}, "{event}");')
    with tempfile.TemporaryDirectory(dir=HERE) as scratch:
        src = Path(scratch) / 'objects_abi.c'
        src.write_text('\n'.join(checks) + '\n')
        compiler = [cc, 'cc'] if Path(cc).stem.lower() == 'zig' else [cc]
        subprocess.run([*compiler, '-I', HERE / 'src', '-std=c11', '-c', src, '-o', src.with_suffix('.o')], check=True)
    print(f'Native ABI: {sizeof(WorldObject)} per object, {sizeof(WorldPoint)} per vertex, '
          f'{sizeof(WorldCamera)} per camera, {sizeof(WorldItem)} per content record')


def check_scripts(o, d):
    expected = Counter(s.encode() for k, s in d.items() if s and k.startswith(('on', 'script', 'mod_on')))
    assert Counter(s.value for s in o.scripts if s.value) == expected, o.ref
    for label, event in (('onenter', 'ENTER'), ('onentered', 'ENTER'), ('scriptonenter', 'ENTER'),
                         ('scriptdialogue', 'DIALOG'), ('scriptspawn', 'SPAWN'), ('onused', 'USE'),
                         ('onfailtoopen', 'FAIL'), ('mod_onacquiritem', 'ACQUIRE'),
                         ('mod_onunaqreitem', 'LOSE'), ('ontraptriggered', 'TRAP')):
        if d.get(label):
            assert o.scripts[EVENTS.index(event)].value == d[label].encode(), (o.ref, label)


def bits(words):
    return {i for i in range(len(words) * 32) if words[i // 32] & (1 << (i % 32))}


def check_template(res, ref, kind, base):
    data = res.get(ref, kind)
    root = fields(data)
    out = BytesIO()
    write_template(out, res, localized, ref, kind, data)
    raw = out.getbuffer()
    count = uint(raw, 0)
    assert len(raw) == 4 + sizeof(WorldObject) + count * sizeof(WorldItem)
    o = WorldObject.from_buffer(raw, 4)
    assert o.ref == ref.encode() and o.type == TYPES[kind] and o.model == o.owner == 0
    assert o.tag == root.get('tag', '').encode() and o.contents == 0 and o.items == count
    assert o.animation == root.get('animationstate', 0)
    check_scripts(o, root)
    items = (WorldItem * count).from_buffer(raw, 4 + sizeof(WorldObject))
    if kind in (2027, 2044, 2051):
        expected = []
        for i in root.get('equip_itemlist', ()):
            mask = uint(data, uint(data, 8) + i * 12)
            row = fields(data, i)
            expected.append((row['equippedres'].encode(), mask, not row.get('dropable')))
        for i in root.get('itemlist', ()):
            row = fields(data, i)
            expected.append((row['inventoryres'].encode(), -1 if row.get('infinite') else 0,
                             kind == 2027 and not row.get('dropable')))
        assert [(a.ref, 1 << a.slot if a.slot >= 0 else a.slot + 1, bool(a.count >> 31))
                for a in items] == expected
        assert all((a.count & 0x7fffffff) == 1 for a in items)
    if kind == 2025:
        b = base[root['baseitem']]
        assert o.baseItem == root['baseitem'] and o.stack == root['stacksize'] and o.cost == root['cost']
        assert o.member.maxStack == int(b['stacking'] or 1)
        assert o.member.slots == int(b['equipableslots'] or '0', 16)
        props = [fields(data, i) for i in root['propertieslist']]
        active = [p for p in props if p.get('upgradetype', 0) in (0, 255)]
        assert bits(o.member.properties) == {p['propertyname'] for p in active}
        assert bits(o.feats) == {p['subtype'] for p in active if p['propertyname'] == 9}
        assert bits(o.spells) == {p['subtype'] for p in active if p['propertyname'] == 10}
        assert o.combat.charges == o.combat.capacity == root.get('charges', 0)
        if any(o.spells):
            assert (o.combat.spell, o.combat.chargeCost) in {
                (p['subtype'], p['costvalue']) for p in active if p['propertyname'] == 10}
        assert o.member.ac == int(b['baseac'] or 0) + sum(p['costvalue'] * (1 if p['propertyname'] == 1 else -1)
                                                       for p in active if p['propertyname'] in (1, 20))
    if kind == 2027:
        classes = [fields(data, i) for i in root['classlist']]
        assert o.level == sum(c['classlevel'] for c in classes)
        assert o.appearance == root['appearance_type'] and o.hp == root['currenthitpoints']
        assert o.combat.balance == root.get('multiplierset', 0)
        assert o.combat.naturalAC == root.get('naturalac', 0)
        assert bits(o.feats) == {fields(data, i)['feat'] for i in root['featlist']}
        assert bits(o.spells) == ({fields(data, i)['spell'] for i in root.get('specabilitylist', ())}
                                  | {fields(data, i)['spell'] for c in classes for i in c.get('knownlist0', ())})
    if kind == 2051:
        assert (o.member.markup, o.member.markdown) == (root['markup'], root['markdown'])
        assert bool(o.member.flags & 64) == bool(root['buysellflag'] & 1)
        assert bool(o.member.flags & 32) == bool(root['buysellflag'] & 2)
    if kind == 2035:
        assert [a.ref for a in items] == [fields(data, i)['sound'].encode() for i in root['sounds']]
    if kind == 2040:
        refs = {fields(data, i)['resref'].encode() for i in root['creaturelist']}
        assert {a.ref for a in items} == refs and all(a.slot == -1 for a in items)


def check_module(res):
    git = res.get(res.area, 2023)
    g = fields(git)
    out = BytesIO()
    write_objects(out, res, localized)
    raw = out.getbuffer()
    counts = unpack_from('<4I', raw)
    n, v, c, k = counts
    offset = 16
    arrays = []
    for kind, count in ((WorldObject, n + 2), (WorldPoint, v), (WorldCamera, c), (WorldItem, k)):
        arrays.append((kind * count).from_buffer(raw, offset))
        offset += sizeof(kind) * count
    assert offset == len(raw)
    objects, vertices, cameras, contents = arrays
    assert (objects[0].type, objects[1].type) == (0x10000, 0x20000)
    check_scripts(objects[0], fields(res.get('module', 2014)))
    check_scripts(objects[1], fields(res.get(res.area, 2012)))
    assert c == len(g['cameralist'])
    for cam, i in zip(cameras, g['cameralist']):
        row = fields(git, i)
        assert cam.id == row['cameraid'] and cam.fov == row['fieldofview']
        assert isclose(cam.pos.z, row['position'][2] + row['height'], abs_tol=0.0001)
        assert isclose(cam.pitch, row['pitch'] - 90, abs_tol=0.0001)
        w, _, _, z = row['orientation']
        # Some restored cameras use scaled quaternions, or zero for no turn.
        norm = w*w + z*z
        dx, dy = (-2*w*z / norm, (w*w-z*z) / norm) if norm else (0, 1)
        assert isclose(cos(radians(cam.pos.yaw)), dx, abs_tol=0.0001)
        assert isclose(sin(radians(cam.pos.yaw)), dy, abs_tol=0.0001)
    # Count by struct ID independent of GIT list order; a waypoint can occur
    # in SoundList and a zero-field entry is not an object.
    types = {1: 4, 4: 1, 5: 32, 6: 512, 7: 256, 8: 8, 9: 64, 11: 128}
    points = 0
    shapes = {}
    for label, indices in g.items():
        if not isinstance(indices, tuple) or label in ('areaproperties', 'cameralist'):
            continue
        for i in indices:
            off = uint(git, 8) + i * 12
            if not uint(git, off + 8):
                continue
            row = fields(git, i)
            kind = types[uint(git, off)]
            ref = row.get('templateresref', row.get('resref')).encode()
            x, y = row.get('x', row.get('xposition')), row.get('y', row.get('yposition'))
            key = kind, ref, x, y
            points += len(row.get('geometry', ())) + len(row.get('spawnpointlist', ()))
            shapes.setdefault(key, []).append(row)
    assert points == v and sum(map(len, shapes.values())) == n
    next_item = 0
    for i in range(2, n + 2):
        o = objects[i]
        key = o.type, o.ref, o.pos.x, o.pos.y
        assert o.model == o.owner == 0
        assert o.contents == next_item and o.contents + o.items <= k
        next_item += o.items
        row = shapes[key].pop(0)
        if 'bearing' in row:
            assert isclose(sin(radians(o.pos.yaw) - row['bearing']), -1)
        if 'tag' in row:
            assert o.tag == row['tag'].encode()
        if 'linkedtomodule' in row:
            assert (o.destination, o.waypoint) == (row['linkedtomodule'].encode(), row['linkedto'].encode())
        if row.get('xorientation') or row.get('yorientation'):
            yaw = atan2(row['yorientation'], row['xorientation'])
            assert isclose(cos(radians(o.pos.yaw) - yaw), 1)
        assert o.points == len(row.get('geometry', ())) and o.polygon + o.points <= v
        for j, p in enumerate(row.get('geometry', ())):
            point = fields(git, p)
            for axis in 'xyz':
                actual = getattr(vertices[o.polygon + j], axis)
                local = point.get('point' + axis, point.get(axis))
                assert isclose(actual, local + getattr(o.pos, axis), abs_tol=0.0001)
        if o.type == 256:
            spawns = [fields(git, p) for p in row.get('spawnpointlist', ())]
            for j in range(o.items):
                slot = contents[o.contents + j].slot
                if spawns:
                    assert 0 <= slot < v
                    assert all(getattr(vertices[slot], a) == spawns[j % len(spawns)][a] for a in 'xyz')
                else:
                    assert slot == -1
    assert next_item == k
    return counts


def check(res):
    base = table(res, 'baseitems')
    totals = [0] * 4
    templates = Counter()
    for area in [None, *res.modules]:
        if area:
            res.select(area)
            totals = [x + y for x, y in zip(totals, check_module(res))]
        keys = res.module if area else res.keys.keys() | res.overrides.keys()
        for ref, kind in keys:
            if kind not in TYPES:
                continue
            if not area and (ref, kind) in res.module:
                # Global resources can be shadowed in the initially selected area.
                for name in res.modules:
                    res.select(name)
                    if (ref, kind) not in res.module:
                        break
            try:
                check_template(res, ref, kind, base)
            except Exception as exc:
                raise ValueError(f'Bad blueprint {area or "global"}/{ref} ({kind})') from exc
            templates[kind] += 1
    print(f'{len(res.modules)} modules: {totals} (objects, vertices, cameras, contents); '
          f'{sum(templates.values())} templates including {templates[2025]} items and {templates[2051]} stores')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game', type=Path, default=Path.cwd())
    parser.add_argument('--mod', type=Path)
    parser.add_argument('--cc', default=shutil.which('cc') or shutil.which('gcc') or shutil.which('clang'))
    args = parser.parse_args()
    if not args.cc:
        parser.error('Supply --cc with a native C11 compiler (or Zig executable)')
    check_abi(args.cc)
    check(Resources(args.game, args.mod))


if __name__ == '__main__':
    main()
