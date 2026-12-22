"""Compile the two equipment grids and selectable starter kits from the PC game."""
from struct import iter_unpack, pack, unpack_from

from PIL import Image, ImageOps

from module import fields, string, table
from ui import rgb565


# One-based item IDs persist in Squad. Keep the weapon and armor block first:
# inventory also displays the original descriptions for these nine items.
ITEMS = (
    'w_blaste_01', 'w_melee_05', 'mininglaser',
    'g_a_clothes01', 'a_light_x02', 'a_robe_02', 'a_light_02', 'd_armor_01', 'd_armor_03',
    'd_t3m4_01', 'd_device_02', 'd_shield_01', 'd_tool_01', 'd_tool_07',
    'd_interface_05', 'd_interface_07',
    'a_helmet_08', 'a_helmet_14', 'a_gloves_08', 'a_gloves_14',
    'a_band_c01', 'a_shield_01', 'a_band_x02', 'a_belt_11', 'a_belt_15',
    'e_imp1_03', 'e_imp1_05',
)
# PC Equip_ItemList bits in the row order of equip_p.gui.
SLOTS = (512, 1, 8, 128, 2, 256, 32, 1024, 16)
HUMAN = 0b1110
DROID = 0b0001
WEARER = {'a_light_x02': 1 << 2, 'a_band_c01': 1 << 1, 'mininglaser': DROID}


def _bonuses(data, item, base):
    # The combat sheet has no consumable-device action. Fold the starter
    # shields/repulsor into Defense and T3's shock arm into damage instead.
    attack = damage = hp = 0
    defense = int(base['baseac'] or 0)
    for i in item['propertieslist']:
        prop = fields(data, i)
        if prop.get('upgradetype', 255) != 255:
            continue
        kind, sub, value = prop['propertyname'], prop['subtype'], prop['costvalue']
        # For these UTIs, iprp_bonuscost and iprp_meleecost have value == row.
        if kind == 38:
            attack += value
        elif kind == 1:
            defense += value
        elif kind == 0:
            if sub == 0:  # Strength
                damage += (value + 1) // 2
            elif sub == 1:  # Dexterity
                defense += (value + 1) // 2
            elif sub == 2:  # Constitution
                hp += 3 * value
        elif kind == 10:
            if sub == 278:  # Droid Shock Arm
                damage += 1
            elif sub in (99, 110, 124):
                defense += 1
    return hp, attack, defense, damage


def write_gear(out, res, localized, decode):
    rows = table(res, 'baseitems')
    with (res.game / 'TexturePacks/swpc_tex_gui.erf').open('rb') as gui:
        count, _, keys, entries = unpack_from('<4I', gui.read(32), 16)
        gui.seek(entries)
        offsets = gui.read(count * 8)
        gui.seek(keys)
        icons = {string(name): unpack_from('<II', offsets, 8*i)
                 for name, i, _ in iter_unpack('<16sII', gui.read(count * 24))}

        def image(ref):
            if (ref, 3) in res.overrides:
                with Image.open(res.overrides[ref, 3]) as original:
                    return original.convert('RGBA')
            if (ref, 3007) in res.overrides:
                data = res.get(ref, 3007)
            else:
                pos, size = icons[ref]
                gui.seek(pos)
                data = gui.read(size)
            return ImageOps.flip(decode(data))

        source = image('uibit_eqp_itm1')
        frame = ImageOps.colorize(source.convert('L'), '#041613', '#42c3a1')
        frame.putalpha(source.getchannel('A'))
        border = Image.new('RGB', (40, 40), '#041613')
        scaled = frame.resize(border.size, Image.Resampling.LANCZOS)
        border.paste(scaled, mask=scaled)

        def art(ref):
            original = image(ref)
            original = original.crop(original.getbbox())
            for size, panel in ((22, Image.new('RGB', (22, 22), '#041613')), (32, border.copy())):
                icon = ImageOps.contain(original, (size, size), Image.Resampling.LANCZOS)
                panel.paste(icon, ((panel.width-icon.width)//2, (panel.height-icon.height)//2), icon)
                out.write(rgb565(panel))

        def text(data, offset, size):
            raw = localized(data, offset, res.tlk).encode('ascii')
            if not raw or len(raw) >= size:
                raise ValueError(f'Invalid equipment text: {raw!r}')
            out.write(pack(f'<{size}s', raw))

        out.write(pack('<H', len(ITEMS)))
        for prefix, weapon in (('i', 'hand'), ('id', 'weap')):
            for suffix in ('implant', 'head', 'hands', 'forearm_l', 'armor', 'forearm_r',
                           weapon+'_l', 'belt', weapon+'_r'):
                art(prefix+suffix)
        for index, ref in enumerate(ITEMS, 1):
            data = res.get(ref, 2025)
            item = fields(data)
            base = rows[item['baseitem']]
            mask = int(base['equipableslots'], 0)
            slots = sum(1 << i for i, bit in enumerate(SLOTS) if mask & bit)
            members = WEARER.get(ref, DROID if base['droidorhuman'] == '2' else HUMAN)
            if ref == 'mininglaser':
                slots = 1 << 8  # T3's fixed primary, not a second hand-held gun.
            if index <= 9:
                text(data, item['descidentified'], 320)
            out.write(pack('<HH4B', slots, members, *_bonuses(data, item, base)))
            text(data, item['localizedname'], 40)
            category = base['itemclass']
            variant = item['texturevar' if category.startswith('a_') else 'modelvariation']
            art(f'i{category}_{variant:03d}')
