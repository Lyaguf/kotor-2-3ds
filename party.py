"""Compile the prologue droid and starting Sentinel sheets, gear and shared supplies."""
from struct import iter_unpack, pack, unpack_from

from PIL import Image, ImageDraw, ImageOps

from module import fields, string, table
from ui import rgb565


# skills.2da row order. Caution and Gear Head only apply to trained skills.
ABILITIES = ('str', 'dex', 'con', 'int', 'wis', 'cha')
KEY_ABILITY = ('int', 'int', 'dex', 'wis', 'cha', 'int', 'int', 'wis')
SKILL_FEAT = (12, 7, 7, None, None, 12, 12, None)
SENTINEL_RANKS = (3, 0, 0, 3, 3, 2, 4, 3)


def _total(actor, feats, index, rank):
    if not rank and index in (1, 2, 6):  # Demolitions, Stealth, Security require training.
        return 0
    bonus = (actor[KEY_ABILITY[index]] - 10) // 2
    return rank + bonus + int(rank > 0 and SKILL_FEAT[index] in feats)


def _art(out, res, decode, skills, feat_sets):
    portraits = ('po_pt3m4', 'po_pmha01')
    with (res.game / 'TexturePacks/swpc_tex_gui.erf').open('rb') as archive:
        count, _, keys, entries = unpack_from('<4I', archive.read(32), 16)
        archive.seek(entries)
        offsets = archive.read(count * 8)
        archive.seek(keys)
        wanted = set(portraits)
        wanted.update(row['icon'] for rows in (skills, *feat_sets) for row in rows)
        icons = {string(ref): unpack_from('<II', offsets, 8*i)
                 for ref, i, _ in iter_unpack('<16sII', archive.read(count * 24)) if string(ref) in wanted}

        def image(ref):
            if (ref, 3) in res.overrides:
                with Image.open(res.overrides[ref, 3]) as original:
                    return original.convert('RGBA')
            if (ref, 3007) in res.overrides:
                data = res.get(ref, 3007)
            else:
                pos, size = icons[ref]
                archive.seek(pos)
                data = archive.read(size)
            return ImageOps.flip(decode(data))

        def tile(art, size):
            art = art.resize((size, size), Image.Resampling.LANCZOS)
            bg = Image.new('RGB', art.size, '#041613')
            bg.paste(art, mask=art.getchannel('A'))
            out.write(rgb565(bg))

        for ref in portraits:
            tile(image(ref), 64)
        for row in skills:
            tile(image(row['icon']), 14)
        for feats in feat_sets:
            for row in feats:
                tile(image(row['icon']), 20)

    ramp = Image.linear_gradient('L').rotate(90).resize((259, 8))
    out.write(rgb565(ImageOps.colorize(ramp, '#ff3333', '#238aff', '#dbecda')))
    marker = Image.new('RGB', (5, 14), '#041613')
    ImageDraw.Draw(marker).rectangle((1, 1, 3, 12), '#ffdf50')
    out.write(rgb565(marker))


def write_party(out, res, localized, decode):
    res.select('001ebo')
    utc = res.get('p_t3m005', 2027)
    actor = fields(utc)
    job, = (fields(utc, i) for i in actor['classlist'])
    classes = table(res, 'classes')
    droid = classes[job['class']]
    sentinel, = (row for row in classes if row['label'] == 'jedisentinel')
    human = {key: int(sentinel[key]) for key in ABILITIES}
    gear, = (fields(utc, i)['equippedres'] for i in actor['equip_itemlist'])
    hide = res.get(gear, 2025)
    armor = fields(hide)
    properties = [fields(hide, i) for i in armor['propertieslist']]
    droid_feats = [fields(utc, i)['feat'] for i in actor['featlist']]
    ranks = [fields(utc, i)['rank'] for i in actor['skilllist']]
    skills = table(res, 'skills')
    feat_table = table(res, 'feat')
    # Ignore the internal unarmed animation flag; it is not a displayed feat.
    human_feats = [i for i, row in enumerate(feat_table) if row['jsn_granted'] == '1' and row['icon']]
    if (len(ranks) != 8 or tuple(row['keyability'] for row in skills) != KEY_ABILITY or
            len(droid_feats) != 6 or len(human_feats) != 6 or job['classlevel'] != 3 or
            len(properties) != 3 or any(p['propertyname'] != 24 for p in properties)):
        raise ValueError('Unexpected starting skill, feat or equipment list')

    def text(value, size):
        raw = value.encode('ascii')
        if not raw or len(raw) >= size:
            raise ValueError(f'Invalid party text: {value}')
        out.write(pack(f'<{size}s', raw))

    def label(row, size):
        # 2DA names are bare TLK references; encode a LocString with no inline text.
        text(localized(pack('<III', 8, int(row['name']), 0), 0, res.tlk), size)

    def profile(stats, job_row, level, maximum, name, feat_ids, skill_ranks):
        hp_gain = int(job_row['hitdie']) + (stats['con'] - 10) // 2
        points = int(job_row['skillpointbase']) + (stats['int'] - 10) // 2
        out.write(pack('<4B6B', level, maximum, hp_gain, points, *(stats[key] for key in ABILITIES)))
        for i, rank in enumerate(skill_ranks):
            # Training can unlock both the ability modifier and a feat bonus.
            out.write(pack('<Bbb', rank, _total(stats, feat_ids, i, 0), _total(stats, feat_ids, i, 1)-1))
        text(name, 24)
        label(job_row, 32)
        feats = [feat_table[i] for i in feat_ids]
        for row in feats:
            label(row, 48)
        return feats

    droid_rows = profile(actor, droid, job['classlevel'], actor['maxhitpoints'],
                         localized(utc, actor['firstname'], res.tlk), droid_feats, ranks)
    # 20 creation points, including two cross-class Repair ranks. Security 4 + INT 2.
    human_rows = profile(human, sentinel, 1, 18, 'The Exile', human_feats, SENTINEL_RANKS)
    for row in table(res, 'iprp_abilities')[:6]:
        label(row, 24)
    for row in skills:
        label(row, 24)
    immunities = table(res, 'iprp_immunity')
    for prop in properties:
        label(immunities[prop['subtype']], 48)

    for ref in ('g_tresmilhig006', 'g_tresmilhig009'):
        container = res.get(ref, 2044)
        chest = fields(container)
        item, = {fields(container, i)['inventoryres'] for i in chest['itemlist']}
        uti = res.get(item, 2025)
        record = fields(uti)
        text(localized(uti, record['localizedname'], res.tlk), 32)
        text(localized(container, chest['locname'], res.tlk), 48)
        text(localized(uti, record['descidentified'], res.tlk), 256)
    _art(out, res, decode, skills, (droid_rows, human_rows))
