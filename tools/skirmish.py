"""Campaign combat tables and mutable UTI combat properties."""
from ctypes import LittleEndianStructure, c_uint8, c_uint16
from struct import pack

from module import fields, table


class CombatBonus(LittleEndianStructure):
    _fields_ = [(k, c_uint8) for k in ('type', 'sub', 'cost', 'param')]


class CombatObject(LittleEndianStructure):
    _fields_ = ([(k, c_uint8) for k in ('charges', 'chargeCost', 'noDrop', 'capacity')]
                + [('spell', c_uint16), ('balance', c_uint8), ('naturalAC', c_uint8),
                   ('bonus', CombatBonus * 20)])


def combat_item(c, res, data, d, rows):
    c.charges = c.capacity = d.get('charges', 0)
    props = []
    for i in d.get('propertieslist', ()):
        p = fields(data, i)
        if p.get('upgradetype', 255) not in (0, 255):
            continue
        kind, sub = p['propertyname'], p['subtype']
        cost, param = p['costvalue'], p.get('param1value', 0)
        if kind == 10:
            c.spell, c.chargeCost = sub, cost
            continue
        if kind not in (2, 3, 4, 5, 6, 7, 8, 11, 12, 13, 14, 15, 17, 24, 28, 31, 32,
                        38, 39, 40, 41, 49, 51, 55, 56, 68):
            continue
        # Creature hides have many resistances of the same magnitude. Group
        # their damage types as a mask. Some weapons repeat attack/damage rows.
        if kind in (14, 17, 24):
            if kind == 14:
                cost = int(rows(res, 'iprp_immuncost')[cost]['value'] or 0)
            elif kind == 17:
                cost = int(rows(res, 'iprp_resistcost')[cost]['amount'] or 0)
            mask = 1 << sub
            for b in props:
                if b.type == kind and b.cost == cost:
                    b.sub |= mask & 255
                    b.param |= mask >> 8
                    break
            else:
                props.append(CombatBonus(kind, mask & 255, cost, mask >> 8))
        elif kind in (11, 38):
            for b in props:
                if (b.type, b.sub, b.cost) == (kind, sub, cost):
                    b.param += 1
                    break
            else:
                props.append(CombatBonus(kind, sub, cost, 1))
        else:
            props.append(CombatBonus(kind, sub, cost, param))
    if len(props) > len(c.bonus):
        raise ValueError(f'Too many combat properties: {d.get("tag")}')
    for i, b in enumerate(props):
        c.bonus[i] = b


def write_skirmish(out, res, decode, localized):
    def rows(name, count):
        data = table(res, name)
        if len(data) != count:
            raise ValueError(f'Unexpected {name} row count: {len(data)}')
        return data

    out.write(b'SKR1')
    for row in rows('xptable', 50):
        out.write(pack('<51H', *(int(row[str(i)]) for i in range(51))))
    for row in rows('difficultyopt', 4):
        out.write(pack('<f', float(row['multiplier'])))
    for row in rows('autobalance', 6):
        out.write(pack('<7f', *(float(row[k]) for k in ('vpmult', 'tohitmult', 'armormult',
                       'damagemult', 'savemult', 'crmod', 'levelmult'))))
    ac = rows('acbonus', 51)
    for cls in rows('classes', 17):
        out.write(bytes(int(row['bab']) for row in rows(cls['attackbonustable'], 50)))
        out.write(bytes(int(row[cls['armorclasscolumn']]) for row in ac[:50]))
    for row in rows('baseitems', 104):
        out.write(pack('<H8BbB', *(int(row[k] or 0) for k in ('damageflags', 'numdice', 'dietoroll',
                       'critthreat', 'crithitmult', 'maxattackrange', 'weaponwield', 'weaponsize',
                       'weaponmattype', 'dexbonus', 'reqfeat0'))))
    for name, count in (('iprp_damagecost', 15), ('iprp_monstcost', 58)):
        for row in rows(name, count):
            out.write(pack('<BB', int(row['numdice'] or 0), int(row['die'] or 0)))
    for name, count, key in (('creaturesize', 6, 'acattackmod'), ('iprp_onhitdc', 5, 'value'),
                             ('iprp_onhitdur', 9, 'effectchance'), ('iprp_onhitdur', 9, 'durationrounds')):
        out.write(bytes(int(row[key] or 0) & 255 for row in rows(name, count)))
    for row in rows('weaponsounds', 4):
        for key in ('swingshort0', 'swingshort1', 'swingshort2', 'armor0', 'cloth0', 'metal0', 'parry0'):
            out.write(pack('<20s', row[key].encode('ascii')))
    out.write(bytes(1))  # 4-byte alignment of the native table
    # Reuse the Atlas GUI conversion, but map portraits by actual UTC appearance,
    # never by slot (the same slot can hold two different characters).
    from battle import _icons
    with (res.game / 'TexturePacks/swpc_tex_gui.erf').open('rb') as gui:
        portrait, images, commands, index = _icons(res, lambda name: table(res, name), gui, decode)
        out.write(b''.join(commands[:10]))
        actors = {}
        for ref in ('p_t3m4', 'p_atton', 'p_baodur', 'p_disciple', 'p_g0t0', 'p_handmaiden',
                    'p_hanharr', 'p_hk47', 'p_kreia', 'p_mand', 'p_mira', 'p_visas', 'p_remote'):
            actor = fields(res.get(ref, 2027), 0)
            actors[actor['appearance_type']] = portrait(actor, None, None, actor['race'] == 5, None)
        for row in table(res, 'portraits'):
            if row['baseresref'] in ('po_p3cfd', 'po_b4d4') and row['appearancenumber']:
                actors[int(row['appearancenumber'])] = index(row['baseresref'])
        tiles = [pixels for _, pixels in sorted(images.values())]
        out.write(pack('<I', len(actors)))
        for appearance, idx in sorted(actors.items()):
            out.write(pack('<I', appearance))
            out.write(tiles[idx])
