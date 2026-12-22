"""Compile effective Aurora blueprints and GIT instances into world.h records."""
from ctypes import (LittleEndianStructure, c_char, c_float, c_int16, c_int32,
                    c_uint16, c_uint32)
from math import atan2, degrees
from struct import pack
from weakref import WeakKeyDictionary

from module import fields, table, uint
from skirmish import CombatObject, combat_item


# GFF list label, resource type, ObjectType. Keep GIT order within each list:
# GetObjectByTag can select the nth occurrence of a tag.
_LISTS = {
    'creature list': 2027, 'door list': 2042, 'encounter list': 2040,
    'list': 2025, 'soundlist': 2035, 'storelist': 2051, 'triggerlist': 2032,
    'waypointlist': 2058, 'placeable list': 2044,
}
_TYPES = {2027: 1, 2025: 2, 2032: 4, 2042: 8, 2058: 32, 2044: 64,
          2051: 128, 2040: 256, 2035: 512, 2014: 0x10000, 2012: 0x20000}

# One row per WorldEvent. GFF labels are limited to 16 characters, including
# the original abbreviated and misspelled IFO and UTC labels.
_HOOKS = (
    'onenter onentered scriptonenter mod_oncliententr',
    'onexit scriptonexit mod_onclientleav',
    'mod_onmodload', 'mod_onmodstart',
    'onheartbeat scriptheartbeat mod_onheartbeat',
    'onuserdefined scriptuserdefine mod_onusrdefined',
    'scriptspawn', 'scriptdialogue', 'onused mod_onactvtitem', 'onclick',
    'onopen onopenstore', 'onclosed', 'onfailtoopen', 'onunlock', 'onlock',
    'ondeath scriptdeath mod_onplrdeath', 'ondamaged scriptdamaged',
    'scriptonnotice', 'oninvdisturbed scriptdisturbed',
    'mod_onacquiritem', 'mod_onunaqreitem', 'onmeleeattacked scriptattacked',
    'scriptendround', 'scriptenddialogu onenddialogue', 'scriptonblocked',
    'scriptspellat onspellcastat', 'ontraptriggered', 'ondisarm',
    'mod_onplrdying', 'mod_onspawnbtndn', 'scriptrested mod_onplrrest',
    'mod_onplrlvlup', 'onexhausted',
)
_EVENTS = {label: i for i, row in enumerate(_HOOKS) for label in row.split()}


def _group(kind, names):
    return [(name, kind) for name in names.split()]


class WorldPos(LittleEndianStructure):
    _fields_ = _group(c_float, 'x y z yaw')


class WorldPoint(LittleEndianStructure):
    _fields_ = _group(c_float, 'x y z')


class WorldCamera(LittleEndianStructure):
    _fields_ = [('id', c_uint32), ('pos', WorldPos), ('pitch', c_float), ('fov', c_float)]


class WorldItem(LittleEndianStructure):
    _fields_ = [('ref', c_char * 20), ('count', c_uint32), ('slot', c_int32)]


class MemberObject(LittleEndianStructure):
    _fields_ = ([('challenge', c_float)] + _group(c_int32, 'gold bonusFP')
                + [('slots', c_uint32), ('properties', c_uint32 * 4)]
                + _group(c_int16, 'markup markdown reqFeat damage ac flags')
                + [('stats', c_int16 * 6), ('skills', c_int16 * 8), ('saves', c_int16 * 3),
                   ('maxStack', c_uint16)])


class WorldObject(LittleEndianStructure):
    _fields_ = ([('ref', c_char * 20), ('tag', c_char * 64), ('name', c_char * 96),
                 ('talk', c_char * 20), ('destination', c_char * 12), ('waypoint', c_char * 64),
                 ('key', c_char * 40), ('scripts', c_char * 20 * len(_HOOKS)), ('pos', WorldPos)]
                + _group(c_uint32, 'type flags appearance model owner stack baseItem cost')
                + _group(c_int32, 'hp maxHP fp maxFP level xp alignment gender race subrace faction dc')
                + [('stats', c_int16 * 6), ('skills', c_int16 * 8), ('saves', c_int16 * 3),
                   ('classes', c_int16 * 3), ('levels', c_int16 * 3)]
                + _group(c_int16, 'slot animation trap size ai npc reserved')
                + _group(c_uint32, 'polygon points contents items')
                + [('feats', c_uint32 * 12), ('spells', c_uint32 * 12), ('member', MemberObject),
                   ('combat', CombatObject)])


# The class, appearance and equipment tables are shared by all modules. Avoid
# retaining an installation (including its entire TLK) after packing it.
_TABLES = WeakKeyDictionary()


def _rows(res, ref):
    if (ref, 2017) in res.module:
        return table(res, ref)
    tables = _TABLES.get(res)
    if tables is None:
        tables = _TABLES[res] = {}
    if ref not in tables:
        tables[ref] = table(res, ref)
    return tables[ref]


def _string(value, size=20):
    raw = value.encode('utf-8')
    if len(raw) >= size or b'\0' in raw:
        raise ValueError(f'Cannot store {value!r} in a {size}-byte C string')
    return raw


def _name(data, row, localized, tlk):
    if 'firstname' in row:
        return ' '.join(localized(data, row[k], tlk) for k in ('firstname', 'lastname') if k in row).strip()
    for key in ('localizedname', 'locname', 'name', 'mod_name'):
        if key in row:
            return localized(data, row[key], tlk)
    return ''


def _set(bits, index):
    bits[index // 32] |= 1 << (index % 32)


def _creature(o, res, data, d):
    o.appearance = d['appearance_type']
    o.size = int(_rows(res, 'appearance')[o.appearance]['sizecategory'])
    o.race, o.subrace, o.gender = d['race'], d.get('subraceindex', 0), d['gender']
    o.alignment = d['goodevil']
    o.hp, o.maxHP = d['currenthitpoints'], d['maxhitpoints']
    o.fp, o.maxFP = d['currentforce'], d['forcepoints']
    o.member.challenge = d['challengerating']
    o.member.gold = d.get('gold', 0)
    o.combat.balance = d.get('multiplierset', 0)
    o.combat.naturalAC = d.get('naturalac', 0)
    o.stats[:] = [d[k] for k in ('str', 'dex', 'con', 'int', 'wis', 'cha')]
    for n, i in enumerate(d['skilllist']):
        o.skills[n] = fields(data, i)['rank']
    o.saves[:] = [d[k] for k in ('fortbonus', 'refbonus', 'willbonus')]
    for n, i in enumerate(d['classlist']):
        row = fields(data, i)
        cls, level = row['class'], row['classlevel']
        o.classes[n], o.levels[n] = cls, level
        o.level += level
        if level:
            saves = _rows(res, _rows(res, 'classes')[cls]['savingthrowtable'])[level - 1]
            for j, key in enumerate(('fortsave', 'refsave', 'willsave')):
                o.saves[j] += int(saves[key])
        for j in row.get('knownlist0', ()):
            _set(o.spells, fields(data, j)['spell'])
    for i in d.get('specabilitylist', ()):
        _set(o.spells, fields(data, i)['spell'])
    for i in d['featlist']:
        _set(o.feats, fields(data, i)['feat'])
    if o.faction in (1, 3, 6):
        o.flags |= 16384  # WF_HOSTILE


def _item(o, res, data, d):
    o.baseItem, o.cost = d['baseitem'], d['cost']
    o.appearance = d.get('modelvariation', 0)
    combat_item(o.combat, res, data, d, _rows)
    base = _rows(res, 'baseitems')[o.baseItem]
    m = o.member
    m.slots = int(base['equipableslots'] or '0', 0)
    m.maxStack = int(base['stacking'] or '1')
    m.reqFeat = int(base['reqfeat0'] or '-1')
    m.damage = int(base['numdice'] or '0') * (int(base['dietoroll'] or '0') + 1)
    m.ac = int(base['baseac'] or '0')
    m.flags = (d.get('identified', 0) | (0 if m.slots else 2)
               | (4 if base['rangedweapon'] == '1' else 0)
               | (8 if base['weaponwield'] in ('3', '5', '6') else 0)
               | (128 if base['droidorhuman'] == '1' else 256 if base['droidorhuman'] == '2' else 0))
    for i in d['propertieslist']:
        p = fields(data, i)
        if p.get('upgradetype', 255) not in (0, 255):
            continue
        prop, sub = p['propertyname'], p['subtype']
        _set(m.properties, prop)
        if prop == 9:  # Bonus feats refer directly to feat.2da, not iprp_feats.
            _set(o.feats, sub)
        elif prop == 10:
            _set(o.spells, sub)
        elif prop in (0, 1, 19, 20, 21, 27, 34, 36):
            cost = _rows(res, 'iprp_costtable')[p['costtable']]['name']
            value = int(_rows(res, cost)[p['costvalue']]['value'])
            if prop in (0, 19):
                m.stats[sub] += value
            elif prop in (1, 20):
                m.ac += value
            elif prop in (21, 36):
                m.skills[sub] += value
            elif sub:
                m.saves[sub - 1] += value
            else:  # SAVING_THROW_ALL
                for j in range(3):
                    m.saves[j] += value


def _inventory(data, d, items, creature):
    # The high bit of the count encodes noDrop for creature-owned stacks.
    # Containers and store stock are transferable even without a Dropable field.
    def add(row, key, slot):
        count = 0x80000001 if creature and not row.get('dropable') else 1
        items.append(WorldItem(_string(row[key]), count, slot))
    for i in d.get('equip_itemlist', ()):
        # The GFF struct ID is a slot *mask*, NWScript takes the bit number.
        # A zero mask has no equipment slot, but the object is still carried.
        mask = uint(data, uint(data, 8) + 12 * i)
        add(fields(data, i), 'equippedres', mask.bit_length() - 1)
    for i in d.get('itemlist', ()):
        row = fields(data, i)
        add(row, 'inventoryres', -2 if row.get('infinite') else -1)


def _encounter(o, data, d, items, spawn, count):
    o.level = d['reccreatures']
    rows = [fields(data, i) for i in d['creaturelist']]
    # The first level entries drive the encounter. Keep the remaining choices
    # too, but don't duplicate a SingleSpawn entry when filling out the group.
    if len(rows) < o.level:
        repeat = [row for row in rows if not row['singlespawn']]
        if repeat:
            rows.extend(repeat[n % len(repeat)] for n in range(o.level - len(rows)))
    for n, row in enumerate(rows):
        items.append(WorldItem(_string(row['resref']), 1, spawn + n % count if count else -1))


_FLAGS = {'plot': 1, 'min1hp': 2, 'locked': 4, 'useable': 16, 'active': 16, 'trapflag': 32,
          'hasinventory': 64, 'willnotrender': 128, 'static': 256, 'keyrequired': 512,
          'autoremovekey': 1024, 'notblastable': 1048576}


def _object(res, localized, ref, kind, data, d, items, spawn=0, count=0):
    o = WorldObject()
    o.type, o.ref = _TYPES[kind], _string(ref)
    o.slot = o.npc = -1
    o.tag = _string(d.get('tag', d.get('mod_tag', '')), 64)
    o.name = _string(_name(data, d, localized, res.tlk), 96)
    o.talk = _string(d.get('conversation', ''))
    o.key = _string(d.get('keyname', ''), 40)
    o.waypoint = _string(d.get('linkedto', ''), 64)
    o.stack = d.get('stacksize', 1)
    o.faction = d.get('factionid', d.get('faction', 0))
    o.appearance = d.get('generictype', d.get('appearance', 0))
    o.animation = d.get('animationstate', 0)
    o.trap = d.get('traptype', 0)
    o.dc = d.get('openlockdc', d.get('disarmdc', 0))
    for key, value in d.items():
        if value:
            if key in _EVENTS:
                o.scripts[_EVENTS[key]].value = _string(value)
            elif key in _FLAGS:
                o.flags |= _FLAGS[key]
    if kind in (2027, 2051):
        o.flags |= 64  # WF_INVENTORY
    if kind == 2042:
        o.flags |= 16  # Doors don't have a Useable field.
    o.contents = len(items)
    if d:
        if kind == 2027:
            _creature(o, res, data, d)
        elif kind == 2025:
            _item(o, res, data, d)
        elif kind in (2042, 2044):
            o.hp, o.maxHP = d['currenthp'], d['hp']
            o.saves[:] = [d.get(k, 0) for k in ('fort', 'ref', 'will')]
            if (kind == 2042 and d.get('openstate', o.animation) in (1, 2)) or (kind == 2044 and o.animation == 1):
                o.flags |= 8  # WF_OPEN
        elif kind == 2051:
            o.member.markup, o.member.markdown = d['markup'], d['markdown']
            trade = d['buysellflag']
            o.member.flags = (64 if trade & 1 else 0) | (32 if trade & 2 else 0)
        elif kind == 2040:
            _encounter(o, data, d, items, spawn, count)
        elif kind == 2035:
            o.level, o.dc = d['volume'], round(d['maxdistance'])
            for i in d['sounds']:
                items.append(WorldItem(_string(fields(data, i)['sound']), 1, -1))
            if d['sounds']:
                o.talk = items[o.contents].ref
        if kind in (2027, 2044, 2051):
            _inventory(data, d, items, kind == 2027)
    o.items = len(items) - o.contents
    return o


def _position(d):
    if 'bearing' in d:
        return WorldPos(d['x'], d['y'], d['z'], degrees(d['bearing']) - 90)
    yaw = degrees(atan2(d.get('yorientation', 0), d.get('xorientation', 0)))
    return WorldPos(d['xposition'], d['yposition'], d['zposition'], yaw)


def _camera(d):
    x, y, z = d['position']
    # The camera quaternion starts at +Y; pitch is measured from straight down.
    w, _, _, qz = d['orientation']
    pos = WorldPos(x, y, z + d['height'], 90 + 2 * degrees(atan2(qz, w)))
    return WorldCamera(d['cameraid'], pos, d['pitch'] - 90, d['fieldofview'])


def _instance(res, localized, kind, git, d, templates, vertices, items):
    ref = d['resref'] if kind == 2051 else d['templateresref']
    key = ref, kind
    if key not in templates:
        try:
            data = res.get(*key)
        except KeyError:
            # Some shipped GIT records have no blueprint at all. In particular
            # waypoints still carry complete instance tags, names and locations.
            templates[key] = None, {}
        else:
            templates[key] = data, fields(data)
    data, root = templates[key]
    pos = _position(d)
    polygon = len(vertices)
    for i in d.get('geometry', ()):
        p = fields(git, i)
        if kind == 2032:
            vertices.append(WorldPoint(pos.x + p['pointx'], pos.y + p['pointy'], pos.z + p['pointz']))
        else:
            vertices.append(WorldPoint(pos.x + p['x'], pos.y + p['y'], pos.z + p['z']))
    # Encounter spawn points, unlike its polygon, are already in world space.
    spawn = len(vertices)
    for i in d.get('spawnpointlist', ()):
        p = fields(git, i)
        vertices.append(WorldPoint(p['x'], p['y'], p['z']))
    o = _object(res, localized, ref, kind, data, root, items, spawn, len(vertices) - spawn)
    o.pos = pos
    o.polygon, o.points = polygon, spawn - polygon
    if 'tag' in d:
        o.tag = _string(d['tag'], 64)
    if 'localizedname' in d:
        o.name = _string(_name(git, d, localized, res.tlk), 96)
    if 'appearance' in d:
        o.appearance = d['appearance']
    if 'linkedto' in d:
        o.waypoint = _string(d['linkedto'], 64)
    o.destination = _string(d.get('linkedtomodule', ''), 12)
    return o


def write_template(out, res, localized, ref, kind, data):
    items = []
    o = _object(res, localized, ref, kind, data, fields(data), items)
    out.write(pack('<I', len(items)))
    out.write(o)
    for item in items:
        out.write(item)


def write_objects(out, res, localized):
    objects, vertices, items = [], [], []
    templates = {}
    module = res.get('module', 2014)
    entry = fields(module)
    mod = _object(res, localized, res._selected, 2014, module, entry, items)
    mod.pos = WorldPos(entry['mod_entry_x'], entry['mod_entry_y'], entry['mod_entry_z'],
                       degrees(atan2(entry['mod_entry_dir_y'], entry['mod_entry_dir_x'])))
    data = res.get(res.area, 2012)
    area = _object(res, localized, res.area, 2012, data, fields(data), items)
    git = res.get(res.area, 2023)
    root = fields(git)
    structs = uint(git, 8)
    for label, kind in _LISTS.items():
        for i in root.get(label, ()):
            offset = structs + 12 * i
            if not uint(git, offset + 8):  # Empty struct (e.g. 301NAR), no instance.
                continue
            # A waypoint (struct type 5) can be filed under SoundList.
            actual = 2058 if kind == 2035 and uint(git, offset) == 5 else kind
            objects.append(_instance(res, localized, actual, git, fields(git, i), templates, vertices, items))
    cameras = [_camera(fields(git, i)) for i in root.get('cameralist', ())]
    out.write(pack('<4I', len(objects), len(vertices), len(cameras), len(items)))
    out.write(mod)
    out.write(area)
    for records in (objects, vertices, cameras, items):
        for record in records:
            out.write(record)
