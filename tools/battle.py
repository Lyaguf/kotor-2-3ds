"""Convert the crew and campaign encounters into combat sheets and world placements."""
from functools import cache
from math import atan2
from struct import iter_unpack, pack, unpack_from

from PIL import Image, ImageOps

from module import fields, string, table, uint
from ui import rgb565
from fighters import Fighters
from stages import Stages
from story import samples
from party import ABILITIES, SENTINEL_RANKS, _total


# UTC Equip_ItemList struct types: hands, then natural attacks (right, left, bite).
WEAPONS = (16, 32, 16384, 32768, 65536)
# squad.h: blaster pistol, vibroblade, bare hands. None keeps a UTC's own gear.
LOADOUTS = ('w_blaste_01', 'w_melee_05', '')


def _placements(res, hostile):
    git = res.get(res.area, 2023)
    root = fields(git)
    for i in root['creature list']:
        obj = fields(git, i)
        yield (obj['templateresref'], obj['xposition'], obj['yposition'], obj['zposition'],
               atan2(obj['xorientation'], obj['yorientation']))

    # One recommended wave per encounter, respecting guaranteed and single spawns.
    for i in root['encounter list']:
        obj = fields(git, i)
        data = res.get(obj['templateresref'], 2040)
        encounter = fields(data)
        if not encounter['active'] or encounter['faction'] not in hostile:
            continue
        # The encounter's own position is the trigger, not a spawn. Some
        # scripted encounters have no authored spawn points at all.
        points = obj['spawnpointlist']
        count = min(encounter['reccreatures'], encounter['maxcreatures'], len(points))
        wave, candidates = [], []
        for j in encounter['creaturelist']:
            entry = fields(data, j)
            ref, guaranteed = entry['resref'], entry.get('guaranteedcount', 0)
            wave.extend([ref] * guaranteed)
            if not guaranteed or not entry['singlespawn']:
                candidates.append((ref, entry['singlespawn']))
        while candidates and len(wave) < count:
            wave.extend(ref for ref, _ in candidates)
            candidates = [(ref, once) for ref, once in candidates if not once]
        for ref, point in zip(wave[:count], points):
            spawn = fields(git, point)
            yield ref, spawn['x'], spawn['y'], spawn['z'], spawn['orientation']


def _item(res, ref, rows):
    data = res.get(ref, 2025)
    item = fields(data)
    effects = []
    for i in item['propertieslist']:
        prop = fields(data, i)
        upgrade = prop.get('upgradetype', 255)
        if upgrade != 255 and not (item.get('upgrades', 0) >> upgrade & 1):
            continue  # Lightsaber templates also list every *possible* crystal.
        kind = prop['propertyname']
        if kind in (0, 1, 5, 8, 11, 15, 19, 20, 38, 51):
            cost_id = rows('itempropdef')[kind]['costtableresref']
            cost_table = rows('iprp_costtable')[int(cost_id)]['name']
            cost = rows(cost_table)[prop['costvalue']]
            effects.append((kind, prop['subtype'], cost))
        elif kind == 28:
            effects.append((kind, 0, {}))
    # The null weapon family is used for built-in guns. Their inventory art
    # literally says "Empty Hand", so use the wearer's icon instead.
    variation = None if ref.startswith('g_w_null') else item.get('modelvariation', 1)
    return rows('baseitems')[item['baseitem']], variation, effects


def _sheet(data, actor, rows, item, portrait, fighters, loadout):
    classes = rows('classes')
    if actor is None:
        # The player has no UTC. Use the same level-one Sentinel as party.py.
        sentinel, = (job for job in classes if job['label'] == 'jedisentinel')
        levels = ((sentinel, 1),)
        feats = {i for i, feat in enumerate(rows('feat')) if feat['jsn_granted'] == '1'}
        abilities = [int(sentinel['str']), int(sentinel['dex'])]
        hp, defense, droid = 18, 10, False
    else:
        levels = ((classes[cls['class']], cls['classlevel'])
                  for cls in (fields(data, i) for i in actor['classlist']))
        feats = {fields(data, i)['feat'] for i in actor['featlist']}
        abilities = [actor['str'], actor['dex']]
        # MaxHitPoints includes Constitution. CurrentHitPoints and HitPoints do not.
        hp = actor['maxhitpoints'] - max(0, actor['hitpoints'] - actor['currenthitpoints'])
        defense = 10 + actor['naturalac']
        droid = rows('racialtypes')[actor['race']]['label'] == 'droid'
    stats = actor if actor is not None else sentinel
    attack = total_level = 0
    fortitude = (int(stats['con'])-10)//2 + stats.get('fortbonus', 0)
    reflex = (int(stats['dex'])-10)//2 + stats.get('refbonus', 0)
    will = (int(stats['wis'])-10)//2 + stats.get('willbonus', 0)
    skill_list = stats.get('skilllist', ())
    awareness = (fields(data, skill_list[3])['rank'] if len(skill_list) > 3 else 0) + (int(stats['wis'])-10)//2
    for job, level in levels:
        if level:
            total_level += level
            saves = rows(job['savingthrowtable'])[level-1]
            fortitude += int(saves['fortsave'])
            reflex += int(saves['refsave'])
            will += int(saves['willsave'])
            attack += int(rows(job['attackbonustable'])[level-1]['bab'])
            defense += int(rows('acbonus')[level-1][job['armorclasscolumn']])
    if loadout is None:
        structs = uint(data, 8)
        gear = {uint(data, structs + 12*i): item(fields(data, i)['equippedres'])
                for i in actor['equip_itemlist']}
    else:
        # Human armor and accessory bonuses are applied by the native gear
        # screen. The UTC still supplies the companion's signature costume.
        gear = {16: item(loadout)} if loadout else {}
    slot = next((s for s in WEAPONS if s in gear), None)
    weapon, variation, _ = gear[slot] if slot else ({}, 0, ())
    ranged = bool(int(weapon.get('rangedweapon') or 0))
    dice, sides = int(weapon.get('numdice') or 1), int(weapon.get('dietoroll') or 3)
    threat = int(weapon.get('critthreat') or 1)
    multiplier = int(weapon.get('crithitmult') or 2)
    dex_cap, damage = -1, 0
    extra = []
    for s, (base, _, effects) in gear.items():
        if s in WEAPONS and s != slot:
            continue  # The handheld round resolves the primary attack only.
        if s == 2:
            defense += int(base['baseac'] or 0)
            dex_cap = int(base['dexbonus'] or -1)
        for kind, subtype, cost in effects:
            value = int(cost.get('value') or 0)
            if kind in (0, 19) and subtype < 2:
                abilities[subtype] += value
            elif kind in (1, 20):
                defense += value
            elif kind in (5, 8, 38):
                attack += value
                if kind == 5:
                    damage += value
            elif kind == 15:
                damage += value
            elif kind == 28:
                threat *= 2
            elif kind == 51:  # Natural weapons get their roll from iprp_monstcost.
                dice, sides = int(cost['numdice']), int(cost['die'])
            elif kind == 11:
                if cost['numdice']:
                    extra.append((int(cost['numdice']), int(cost['die'])))
                elif cost['label'].isdigit():
                    damage += int(cost['label'])
    for n, die in extra:
        if die == sides:
            dice += n
        else:  # One die size on the wire; preserve a mixed addend's mean.
            damage += round(n * (die+1) / 2)

    strength, dex = ((max(1, score)-10)//2 for score in abilities)
    # Finesse: Melee Weapons changes Kreia's attack roll, not her damage.
    if not ranged and slot in (16, 32) and 194 in feats:
        attack += max(strength, dex)
    else:
        attack += dex if ranged else strength
    defense += min(dex, dex_cap) if dex_cap >= 0 else dex
    if not ranged:
        damage += strength
    if weapon.get('reqfeat0') and int(weapon['reqfeat0']) not in feats and 93 not in feats:
        attack -= 4
    if weapon.get('focfeat') and int(weapon['focfeat']) in feats:
        attack += 1
    if weapon.get('specfeat') and int(weapon['specfeat']) in feats:
        damage += 2
    paired = 16 in gear and 32 in gear
    if paired or 'double' in weapon.get('label', ''):
        tier = len(feats.intersection((3, 9, 85)))
        attack -= (6, 6, 4, 2)[tier]
        if paired and int(gear[32][0]['weaponsize']) <= 2:
            attack += 2
    elif slot is None or weapon.get('weaponwield') in ('1', '2', '4'):
        dueling = len(feats.intersection((113, 114, 115)))
        attack += dueling
        defense += dueling

    icon = portrait(actor, weapon, variation, droid, slot)
    model = fighters.add(data, actor, weapon, variation, slot)
    stun = total_level + ((int(stats['int'])-10)//2 if ranged else strength)
    push = total_level + 2*(dex if ranged else strength)
    dc = 5 + total_level + (int(stats['wis'])-10)//2 + (int(stats['cha'])-10)//2
    return (hp, attack, defense, dice, sides, 21-threat, multiplier, damage, icon, ranged, droid, model,
            fortitude, stun, push, total_level, reflex, will, dc, awareness)


def _icons(res, rows, gui, decode):
    count, _, keys, entries = unpack_from('<4I', gui.read(32), 16)
    gui.seek(entries)
    offsets = gui.read(count * 8)
    gui.seek(keys)
    textures = {string(n): unpack_from('<II', offsets, 8*i)
                for n, i, _ in iter_unpack('<16sII', gui.read(count * 24))}
    portraits = rows('portraits')
    by_model = {p['appearancenumber']: p['baseresref'] for p in portraits if p['baseresref']}
    images = {}

    def get_icon(actor, weapon, variation, droid, slot):
        if actor is None:
            return index('po_pmha01')
        # Most UTCs have portrait 0. Prefer the actual portrait, then the
        # matching appearance, then this weapon's inventory art or a feat icon.
        choices = [portraits[actor['portraitid']]['baseresref'],
                   by_model.get(str(actor['appearance_type']))]
        if slot in (16, 32) and variation is not None:
            prefix = 'i' + weapon['itemclass']
            choices.extend((f'{prefix}_{variation:03}', prefix+'_001'))
        if droid:
            choices.append('if_droidup01')
        elif slot in (16384, 32768, 65536):
            choices.append('ip_beasttrick')
        else:
            choices.append('if_echstrike01')
        ref = next(n for n in choices if n and
                   ((n, 3) in res.overrides or (n, 3007) in res.overrides or n in textures))
        return index(ref)

    def image_for(ref):
        if (ref, 3) in res.overrides:
            with Image.open(res.overrides[ref, 3]) as original:
                return original.convert('RGBA')
        if (ref, 3007) in res.overrides:
            data = res.get(ref, 3007)
        else:
            offset, size = textures[ref]
            gui.seek(offset)
            data = gui.read(size)
        return ImageOps.flip(decode(data))

    def index(ref):
        if ref not in images:
            image = image_for(ref)
            if not ref.startswith('po_'):
                image = image.crop(image.getchannel('A').getbbox())
                image = ImageOps.pad(image, (32, 32), Image.Resampling.LANCZOS)
            else:
                image = image.resize((32, 32), Image.Resampling.LANCZOS)
            images[ref] = len(images), rgb565(image, True)
        return images[ref][0]

    commands = []
    for ref in ('ib_ranged', 'if_pshot01', 'if_rshot01', 'if_sshot01',
                'i_attack', 'if_pattack01', 'if_flurry01', 'if_crtstrk01',
                'isk_repair', 'ii_medeqpmnt_002', *[rows('spells')[i]['iconresref'] for i in POWERS]):
        icon = image_for(ref).resize((22, 22), Image.Resampling.LANCZOS)
        tile = Image.new('RGB', icon.size, '#06251f')
        tile.paste(icon, mask=icon.getchannel('A'))
        commands.append(rgb565(tile))
    return get_icon, images, commands, index


# Spell numbers are the PC spells.2da row IDs; ordering matches enum Power.
POWERS = (10, 8, 42, 16, 23, 156)


def _abilities(res, rows, localized, picture):
    def name(row):
        return localized(pack('<III', 8, int(row['name']), 0), 0, res.tlk).encode('ascii')[:47]

    for spell in POWERS:
        row = rows('spells')[spell]
        yield pack('<48sI', name(row), int(row['forcepoints']))
    for row in rows('skills'):
        yield pack('<48sHH', name(row), picture(row['icon']), 0)
    for ref in ('p_t3m4', None, 'p_atton', 'p_kreia'):
        if ref:
            data = res.get(ref, 2027)
            actor = fields(data)
            feats = [fields(data, i)['feat'] for i in actor['featlist']]
            powers = {fields(data, j)['spell'] for i in actor['classlist']
                      for j in fields(data, i).get('knownlist0', ())}
            skills = [_total(actor, feats, i, fields(data, j)['rank'])
                      for i, j in enumerate(actor['skilllist'])]
        else:
            feats = [i for i, feat in enumerate(rows('feat')) if feat['jsn_granted'] == '1']
            powers = {10}  # The test Sentinel starts with Heal.
            job = next(row for row in rows('classes') if row['label'] == 'jedisentinel')
            stats = {key: int(job[key]) for key in ABILITIES}
            skills = [_total(stats, feats, i, rank) for i, rank in enumerate(SENTINEL_RANKS)]
        feats = [i for i in feats if rows('feat')[i]['icon']]
        if len(skills) != 8 or len(feats) > 24:
            raise ValueError(f'Unsupported crew ability list for {ref}')
        mask = sum(1 << (i+1) for i, spell in enumerate(POWERS) if spell in powers)
        yield pack('<8bHH', *skills, mask, len(feats))
        for i in feats:
            row = rows('feat')[i]
            yield pack('<48sHH', name(row), picture(row['icon']), i)


def _audio(res):
    refs = ('cb_sh_blast1', 'cb_sh_pwrblast1', 'cb_sw_blade1', 'cb_ht_blastmetal',
            'cb_ht_blastarm1', 'v_imp_heal', 'bf_med_droid', 'bf_normal_metal')
    sounds = [samples(res.get(ref, 4)) for ref in refs]
    sizes = pack('<8I', *(len(clip)//2 for clip in sounds))
    return sizes + b''.join(clip + bytes(-len(clip) % 32) for clip in sounds)


def _crew(res, sheet):
    # CrewActor[CREW_COUNT][LOADOUT_COUNT], with T3's integrated gun locked.
    t3 = res.get('p_t3m4', 2027)
    droid = sheet(t3, fields(t3))
    yield from (droid,) * len(LOADOUTS)
    for ref in (None, 'p_atton', 'p_kreia'):
        data = res.get(ref, 2027) if ref else None
        actor = fields(data) if data else None
        for loadout in LOADOUTS:
            yield sheet(data, actor, loadout)


def write_battles(out, res, localized, decode):
    @cache
    def rows(name):
        return table(res, name)

    @cache
    def item(ref):
        return _item(res, ref, rows)

    def sheet(data, actor, loadout=None):
        name = b'The Exile' if actor is None else localized(data, actor['firstname'], res.tlk).encode('ascii')
        if len(name) >= 48:
            raise ValueError(f'Combat name too long: {name}')
        return pack(record, name, *_sheet(data, actor, rows, item, portrait, fighters, loadout))

    record = '<48sHhhBBBBhHBBI8h'
    areas = {}
    res.select('001ebo')
    fighters = Fighters(res, decode)
    pool = fighters.pool
    stages = Stages(res, decode, pool)
    # Repute has no player column. Row zero supplies both directions.
    player = rows('repute')[0]
    standings = (value for key, value in player.items() if key != 'label')
    hostile = {i for i, value in enumerate(standings, 1) if value and int(value) <= 10}
    try:
        with (res.game / 'TexturePacks/swpc_tex_gui.erf').open('rb') as gui:
            portrait, images, commands, picture = _icons(res, rows, gui, decode)
            crew = list(_crew(res, sheet))
            abilities = list(_abilities(res, rows, localized, picture))
            for module in res.modules:
                res.select(module)
                # Identical resrefs can have different stats, gear and names in each module.
                item.cache_clear()
                templates, records = {}, []
                for ref, x, y, z, bearing in _placements(res, hostile):
                    if ref not in templates:
                        templates[ref] = None
                        try:
                            data = res.get(ref, 2027)
                        except KeyError:
                            continue  # Some shipped GIT placements have no UTC.
                        actor = fields(data)
                        if (actor['factionid'] in hostile and not actor['plot'] and not actor['min1hp']
                                and actor['currenthitpoints'] and actor['maxhitpoints']):
                            templates[ref] = sheet(data, actor)
                    if templates[ref]:
                        records.append(templates[ref] + pack('<4f', x, y, z, bearing))
                stages.add(module)
                areas[module] = records
    finally:
        res.select('001ebo')

    total = sum(map(len, areas.values()))
    if len(areas) > 128 or len(images) > 256 or total > 4096 or any(len(a) > 256 for a in areas.values()):
        raise ValueError('Combat roster exceeds the 3DS limits')
    if len(fighters.blobs) > 256 or len(stages.blobs) > 128:
        raise ValueError('Too many combat models or stages for the native index')
    out.write(pack('<4I', len(areas), len(images), len(fighters.blobs), len(stages.blobs)))
    out.writelines(commands)
    out.writelines(image for _, image in images.values())
    out.writelines(crew)
    out.writelines(abilities)
    for module, records in areas.items():
        out.write(pack('<16sII', module.upper().encode(), len(records), stages.indices[module]))
        out.writelines(records)
    blocks = [*fighters.blobs, *stages.blobs, _audio(res)]
    out.write(pack(f'<{len(blocks)+1}I', pool.size, *map(len, blocks)))
    out.writelines(pool.offsets)
    out.writelines(blocks)
    print(f'Combat: {total} hostiles, {len(stages.blobs)} stages, {len(fighters.blobs)} animated models')
