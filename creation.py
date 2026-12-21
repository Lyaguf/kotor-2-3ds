"""Compile the three level-one Exile choices from the effective PC rules."""
from struct import pack

from module import table
from party import ABILITIES


def _class_feats(feats, key):
    # The original and restored tables flag Force Chain for the PC, but
    # 101PER grants it in a_addforcechain. Creation grants War Veteran instead.
    granted = {i for i, f in enumerate(feats) if f[key+'_granted'] == '1' or
               (f[key+'_pc_granted'] == '1' and f['label'] != 'force_chain') or f['label'] == 'war_veteran'}
    # One pick: prerequisites must already be in the starting grant, never
    # another selectable feat. Neither PC ruleset has stat gates at level one.
    choices = {i for i, f in enumerate(feats) if i not in granted and f['name'] and
               f[key+'_list'] in ('0', '1') and int(f['mincharlevel'] or 0) <= 1 and
               all(not f[k] or int(f[k]) in granted for k in ('prereqfeat1', 'prereqfeat2'))}
    recommended, = (i for i in choices if feats[i][key+'_recom'] == '1')
    return recommended, granted, choices


def write_creation(out, res):
    classes = table(res, 'classes')
    skills = table(res, 'skills')
    feats = table(res, 'feat')
    if len(skills) != 8 or len(feats) > 384:
        raise ValueError('Unsupported character creation tables')
    out.write(b'CHR1')
    for label in ('jediguardian', 'jedisentinel', 'jediconsular'):
        index, job = next((i, row) for i, row in enumerate(classes) if row['label'] == label)
        recommended, granted, choices = _class_feats(feats, job['featstable'])
        key = job['skillstable']
        mask = sum((s[key+'_class'] == '1') << i for i, s in enumerate(skills))
        order = sorted(range(8), key=lambda i: int(skills[i][key+'_reco']))
        saves = table(res, job['savingthrowtable'])[0]
        out.write(pack('<H5B3B6B8B', recommended, index, int(job['skillpointbase']), mask,
                       int(job['hitdie']), int(job['forcedie']),
                       *(int(saves[k]) for k in ('fortsave', 'refsave', 'willsave')),
                       *(int(job[k]) for k in ABILITIES), *order))
        for ids in (granted, choices):
            out.write(sum(1 << i for i in ids).to_bytes(48, 'little'))
    for feat in feats:
        out.write(pack('<II', int(feat['name'] or 0), int(feat['description'] or 0)))
    out.write(bytes(8*(384-len(feats))))
