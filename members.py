"""Convert the selected campaign's character rules to the native members record."""
from struct import pack

from module import table


def rules(res):
    classes = table(res, 'classes')
    feats = table(res, 'feat')
    xp = table(res, 'exptable')
    npc = table(res, 'npc')
    skills = table(res, 'skills')
    influence = {row['tag']: int(row['baseinfluence']) for row in table(res, 'influence')}
    playable = sum(1 << i for i, row in enumerate(table(res, 'racialtypes')) if row['playerrace'] == '1')
    if len(classes) != 17 or len(feats) > 384 or len(xp) < 50 or len(npc) != 15 or len(skills) != 8:
        raise ValueError('unsupported party progression table dimensions')
    result = bytearray(pack('<4s50II', b'MBR1', *(int(row['xp']) for row in xp[:50]), playable))
    result.extend(influence[row['tag']] for row in npc[:12])
    result.extend(int(row['percentxp']) for row in npc)
    result.append(0)
    abilities = ('str', 'dex', 'con', 'int', 'wis', 'cha')
    result.extend(abilities.index(row['keyability']) for row in skills)
    result.extend(int(row['untrained']) for row in skills)
    for row in classes:
        result.extend((int(row['hitdie']), int(row['forcedie'])))
        saves = table(res, row['savingthrowtable'])
        if len(saves) < 50:
            raise ValueError(f"short saving throw table: {row['savingthrowtable']}")
        for level in saves[:50]:
            result.extend(int(level[key]) for key in ('fortsave', 'refsave', 'willsave'))
        prefix = row['featstable']
        grants = bytearray(384)
        for i, feat in enumerate(feats):
            if feat[prefix + '_list'] == '3':
                grants[i] = max(0, int(feat[prefix + '_granted'] or 0))
        result.extend(grants)
    return bytes(result)
