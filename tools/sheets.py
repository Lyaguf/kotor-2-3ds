"""Indexed PC item cards, progression rules and workbench recipes for sheets.c."""
from struct import iter_unpack, pack, unpack_from

from PIL import Image, ImageOps

from module import fields, string, table
from ui import rgb565


# Upgrade type bits follow upgradetypes.2da. Color is a sixth saber socket,
# indexed separately by upcrystals.2da, not a power crystal from upgrade.2da.
def _sockets(base, row, level):
    if not level:
        return 0
    if 8 <= base <= 10:
        return 0x100f
    if int(row['equipableslots'] or '0', 0) & 2:
        return 0xc00 if level >= 2 else 0x800
    if row['rangedweapon'] == '1':
        return 0x10 | (0x40 if level >= 2 else 0) | (0x20 if level >= 3 else 0)
    if int(row['equipableslots'] or '0', 0) & 16:
        return 0x180 | (0x200 if level >= 2 else 0)
    return 0


def _icon_index(path):
    with path.open('rb') as gui:
        count, _, keys, entries = unpack_from('<4I', gui.read(32), 16)
        gui.seek(entries)
        offsets = gui.read(count * 8)
        gui.seek(keys)
        return {string(name): unpack_from('<II', offsets, 8*i)
                for name, i, _ in iter_unpack('<16sII', gui.read(count * 24))}


def _faces(res, available):
    appearances = table(res, 'appearance')
    heads = table(res, 'heads')
    faces = ([], [])

    def model(ref):
        return all((ref, kind) in res.keys or (ref, kind) in res.overrides for kind in (2002, 3008))

    # Keep portraits.2da order within each sex. The small and large bodies
    # are aliases of the same head, not extra choices (and can repeat IDs).
    for row in table(res, 'portraits'):
        if row['forpc'] != '1' or row['sex'] not in ('0', '1'):
            continue
        ref = row['baseresref']
        if not available(ref) or not row['appearancenumber']:
            continue
        primary = int(row['appearancenumber'])
        body = appearances[primary]
        if not body['normalhead'] or not model(body['modela']) or not model(heads[int(body['normalhead'])]['head']):
            continue
        aliases = []
        for key in ('appearance_s', 'appearance_l'):
            alt = int(row[key] or primary)
            aliases.append(alt if appearances[alt]['normalhead'] == body['normalhead'] else primary)
        faces[int(row['sex'])].append((ref, primary, *aliases))
    if not all(faces):
        raise ValueError('Missing selectable PC portraits')
    return faces


def _icons(out, res, decode, path, index, icons, faces):
    with path.open('rb') as gui:
        def image_for(ref):
            if (ref, 3) in res.overrides:
                with Image.open(res.overrides[ref, 3]) as original:
                    return original.convert('RGBA')
            if (ref, 3007) in res.overrides:
                return ImageOps.flip(decode(res.get(ref, 3007)))
            pos, size = index[ref]
            gui.seek(pos)
            return ImageOps.flip(decode(gui.read(size)))

        for ref in icons:
            image = image_for(ref)
            tile = Image.new('RGB', (36, 36), '#041613')
            image = ImageOps.contain(image.crop(image.getbbox()), tile.size, Image.Resampling.LANCZOS)
            tile.paste(image, ((36-image.width)//2, (36-image.height)//2), image)
            out.write(rgb565(tile))
        for group in faces:
            for ref, *_ in group:
                image = image_for(ref)
                for side in (32, 96):
                    out.write(rgb565(image.resize((side, side), Image.Resampling.LANCZOS)))


def write_sheets(out, res, decode, localized):
    pool = bytearray()
    offsets = {}
    path = res.game / 'TexturePacks/swpc_tex_gui.erf'
    index = _icon_index(path)
    icons = {}

    def available(ref):
        return ref in index or (ref, 3) in res.overrides or (ref, 3007) in res.overrides

    def icon(*refs):
        for ref in refs:
            if available(ref):
                return icons.setdefault(ref, len(icons)+1)
        return 0

    def intern(text):
        if text not in offsets:
            offsets[text] = len(pool)
            pool.extend(text.replace('\r', '').encode('utf-8'))
            pool.append(0)
        return offsets[text]

    def tlk(ref):
        return intern(localized(pack('<II', 4, int(ref)), 0, res.tlk)) if ref else 0

    intern('')
    classes = table(res, 'classes')
    skills = table(res, 'skills')
    feats = table(res, 'feat')
    spells = table(res, 'spells')
    npcs = table(res, 'npc')[:12]
    gains = table(res, 'featgain')
    powers = table(res, 'classpowergain')
    attrs = table(res, 'iprp_abilities')
    if (len(classes), len(skills), len(attrs), len(gains), len(powers)) != (17, 8, 6, 50, 50):
        raise ValueError('Unsupported campaign character rules')
    rules = bytearray()
    for cls in classes:
        key = cls['featgain']
        mask = sum((s[cls['skillstable']+'_class'] == '1') << i for i, s in enumerate(skills))
        rules.extend(pack('<IBB50B50B2x', tlk(cls['name']), int(cls['skillpointbase']), mask,
                          *(int(x[key+'_reg'] or 0) + int(x[key+'_bon'] or 0) for x in gains),
                          *(int(x.get(key) or 0) for x in powers)))
    rules.extend(pack('<6I', *(tlk(t['name']) for t in attrs)))
    faces = _faces(res, available)
    for prefix, weapon in (('i', 'hand'), ('id', 'weap')):
        for suffix in ('implant', 'head', 'hands', 'forearm_l', 'armor', 'forearm_r',
                       weapon+'_l', 'belt', weapon+'_r'):
            rules.extend(pack('<H', icon(prefix+suffix)))

    force_column = dict(zip(('jgd', 'jcn', 'jsn', 'jwm', 'jma', 'jwa', 'sma', 'sld', 'sas'),
                            ('guardian', 'consular', 'sentinel', 'weapmstr', 'jedimaster',
                             'watchman', 'marauder', 'sithlord', 'assassin')))
    for kind, rows in (('skill', skills), ('feat', feats), ('power', spells)):
        for row in rows:
            requires = []
            levels, special = [255]*17, [0]*12
            flags = 0
            if kind == 'skill':
                flags = int(row['droidcanuse']) | int(row['npccanuse']) << 1
            elif kind == 'feat':
                requires = [int(row[k]) for k in ('prereqfeat1', 'prereqfeat2') if row[k]]
                special = [int(row.get(n['tag']) or 0) for n in npcs]
                for i, cls in enumerate(classes):
                    key = cls['featstable']
                    if row[key+'_list'] in ('0', '1'):
                        levels[i] = int(row['mincharlevel'] or 0)
            else:
                flags = int(row['hostilesetting'] or 0) | int(row['itemtargeting'] or 0) << 1
                if row['usertype'] == '1':
                    requires = [int(v) for v in row['prerequisites'].split('_') if v]
                    for i, cls in enumerate(classes):
                        key = force_column.get(cls['featstable'])
                        if key and row[key] not in ('', '-1'):
                            levels[i] = int(row[key])
            rules.extend(pack('<II3H17B12BB4x', tlk(row['name']), tlk(row.get('description') or row.get('spelldesc')),
                              icon(row.get('icon') or row.get('iconresref', '')), *(requires+[65535]*(2-len(requires))),
                              *levels, *special, flags))

    bases = table(res, 'baseitems')
    upgrades = {d['template']: int(d['upgradetype']) for d in table(res, 'upgrade') if d['template']}
    party = {npc['tag']: i+1 for i, npc in enumerate(table(res, 'npc')[:13])}
    party[''] = 0
    pc_limits = table(res, 'iprp_pc')
    attributes = table(res, 'iprp_attribcost')
    colors = {d['template']: tuple(d[k] for k in ('longmdlvar', 'doublemdlvar', 'shortmdlvar'))
              for d in table(res, 'upcrystals') if d['template']}
    sabers = {ref: color for color, variants in colors.items() for ref in variants if ref}
    # Indices start at 1: a zero-filled W_ITEM has no installed modifications.
    items = sorted((ref, module, data) for module, ref, _, data in res.effective((2025,)))
    shared = {ref: i for i, (ref, module, _) in enumerate(items, 1) if not module}
    recipes = []
    chemical = set()
    for name in ('itemcreate', 'itemcreatemira', 'chemicalcreate', 'tutitemcreate'):
        for row in table(res, name):
            ref = row['label']
            if ref not in shared:  # Unshipped blueprints in chemicalcreate.2da
                continue
            if name == 'chemicalcreate':
                chemical.add(ref)
            recipes.append(pack('<HBB20s20s', shared[ref], int(row['base_skill']),
                                int(row.get('skill') or row['skilllevel']), name.encode(),
                                row.get('overridetag', '').encode()))
    for ref, module, data in items:
        d = fields(data)
        base = d['baseitem']
        row = bases[base]
        level = d.get('upgradelevel', 0)
        name = localized(data, d['localizedname'], res.tlk)
        desc = localized(data, d['descidentified'], res.tlk) if 'descidentified' in d else ''
        if not desc and 'description' in d:
            desc = localized(data, d['description'], res.tlk)
        cls = row['itemclass']
        variant = d.get('texturevar', d.get('modelvariation', 0))
        art = icon(f'i{cls}_{variant:03d}', row['defaulticon'])
        mod = 12 if ref in colors else upgrades.get(ref, -1)
        sockets = _sockets(base, row, level) if mod < 0 else 0
        spike = 0
        limits = {k: 0 for k in (43, 44, 45, 60, 61, 62)}
        needs = []
        con = 0
        for idx in d['propertieslist']:
            p = fields(data, idx)
            if p.get('upgradetype', 255) not in (0, 255):
                continue
            prop, sub = p['propertyname'], p['subtype']
            if prop in limits:
                if prop == 62:
                    sub = party[pc_limits[sub]['expectedtag']]
                limits[prop] |= 1 << sub
            elif prop == 57:
                needs.append(sub)
            elif prop == 69 and sub == 2:
                con = int(attributes[p['costvalue']]['value'])
            elif prop == 37 and base == 59:
                spike = p['costvalue']
        rules.extend(pack('<20s12sIII6H6B2x', ref.encode(), module.encode(), intern(name), intern(desc),
                          d.get('addcost', d['cost']), art, sockets, shared.get(sabers.get(ref), 0),
                          *(shared.get(v, 0) for v in colors.get(ref, ('', '', ''))),
                          base, level, mod+1, spike, ref in chemical, variant))
        rules.extend(pack('<3I2H2H4B', limits[44], limits[45], int(row['denysubrace'] or '0', 0),
                          limits[61], limits[62], *(needs+[65535]*(2-len(needs))),
                          limits[43], limits[60], con, 0))
    out.write(pack('<4s6IH2B', b'SHT3', len(items), len(feats), len(spells), len(recipes), len(pool), len(icons),
                   bool(res.mod), len(faces[0]), len(faces[1])))
    out.write(rules)
    out.writelines(recipes)
    for group in faces:
        for _, primary, small, large in group:
            out.write(pack('<3H', primary, small, large))
    out.write(pool)
    _icons(out, res, decode, path, index, icons, faces)
