"""Pack rules consumed by scripted effects and talent selection."""
from struct import pack

from module import table


# gameeffects.2da labels, in NWScript constructor order. Cutscene conditions
# deliberately bypass their ordinary counterparts' immunity checks.
IMMUNITY = {
    130: 'entangle', 133: 'death', 148: 'held', 154: 'sleep', 157: 'confused',
    158: 'frightened', 159: 'choke', 161: 'stun', 250: 'poison', 372: 'damageforcepoints',
    391: 'droid_stun', 446: 'ability_decrease', 447: 'attack_decrease',
    448: 'damage_decrease', 449: 'damage_immunity_decrease', 450: 'ac_decrease',
    451: 'movement_speed_decrease', 452: 'saving_throw_decrease', 453: 'skill_decrease',
    454: 'spell_resistance_decrease', 470: 'blasterdeflectiondecrease', 471: 'horrified',
    676: 'psychicstatic', 702: 'lightsaberthrow', 848: 'mind_tricked', 852: 'droid_scramble',
}


def write_effects(out, res):
    def rows(name):
        data = table(res, name)
        out.write(pack('<I', len(data)))
        return data

    def numbers(row, *keys):
        return (int(row.get(key) or 0) for key in keys)

    out.write(b'FXT1')
    for name in ('spells', 'feat', 'skills'):
        for row in rows(name):
            anim = {'throw': 117, 'jump': 123, 'fury': 41, 'monsterfury': 41}.get(row.get('castanim'), 121)
            out.write(pack('<HHHbbBB', int(row['category'] or '0', 0), int(row.get('formmask') or '0', 0),
                           *numbers(row, 'casttime', 'inate', 'usertype', 'maxcr'), anim))
    ranges = {key: float(row['primaryrange']) for key, row in zip('ptsmlw', table(res, 'ranges'))}
    for row in table(res, 'spells'):
        out.write(pack('<IfHbBBBBx', int(row['name'] or 0xffffffff), ranges.get(row['range'], 0),
                       int(row['category'] or '0', 0), int(row['usertype'] or 0),
                       int(row['hostilesetting'] or 0), bool(row['forcepassive']),
                       int(row['itemtargeting'] or 0), '-ge'.index(row['goodevil'])))
    out.write(pack('<22B', *(round(100 * float(row[key])) for row in table(res, 'forceadjust')
                            for key in ('goodcost', 'evilcost'))))
    for row in rows('poison'):
        out.write(pack('<12h', *numbers(row, 'dc_save', 'duration', 'period', 'abil_dur', 'dam_hp', 'dam_fp',
                                        'dam_str', 'dam_dex', 'dam_con', 'dam_int', 'dam_wis', 'dam_chr')))
    for row in rows('forceshields'):
        out.write(pack('<14h', *numbers(row, 'damageflags', 'vulnerflags', 'resistance', 'amount',
                                       'permanent', 'visualeffectdef',
                                       *(f'{key}_{i:02}' for i in range(1, 5) for key in ('appearance', 'visualeffect')))))
    for row in rows('vfx_persistent'):
        out.write(pack('<3f20s20s20s', *(float(row[key] or 0) for key in ('radius', 'width', 'length')),
                       *(row[key].encode('ascii') for key in ('onenter', 'heartbeat', 'onexit'))))
    out.write(pack('<10f', *(float(row['value']) for row in table(res, 'regeneration'))))
    masks = {row['label']: sum(1 << (i - 1) for i, value in enumerate(list(row.values())[1:])
                               if i and value == '1') for row in table(res, 'gameeffects')}
    out.write(pack('<I', len(IMMUNITY)))
    for action, label in IMMUNITY.items():
        out.write(pack('<II', action, masks[label]))
