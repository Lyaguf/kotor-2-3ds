"""Compile the effective global.jrl into a tag and sparse-stage index."""
from struct import pack
from zlib import crc32

from module import fields, table


def write_logbook(out, res, decode, localized):
    journal = res.get('global', 2056)
    profile = crc32(res.get('001ebo', 2023), crc32(journal, crc32(res.tlk)))
    profile = crc32('\0'.join(res.modules).encode(), profile)
    planets = table(res, 'planetary')
    plots = table(res, 'plot')
    pool = bytearray()
    offsets = {}

    def intern(text):
        if text not in offsets:
            if '\0' in text:
                raise ValueError('Embedded NUL in journal string')
            offsets[text] = len(pool)
            pool.extend(text.encode('utf-8'))
            pool.append(0)
        return offsets[text]

    intern('')
    quests = bytearray()
    stages = bytearray()
    categories = [fields(journal, i) for i in fields(journal)['categories']]
    tags = set()
    count = 0
    for quest in sorted(categories, key=lambda q: q['tag'].lower()):
        tag = quest['tag'].lower()
        if not tag or not tag.isascii() or len(tag) >= 64 or tag in tags:
            raise ValueError(f'Invalid or duplicate journal tag: {tag!r}')
        tags.add(tag)
        name = localized(journal, quest['name'], res.tlk)
        planet = quest['planetid']
        planet_name = ''
        if planet != 0xffffffff:
            ref = int(planets[planet]['name'])
            planet_name = localized(pack('<II', 4, ref), 0, res.tlk)
        plot = quest['plotindex']
        base = 0 if plot == 0xffffffff else int(plots[plot]['xp'])
        entries = [fields(journal, i) for i in quest['entrylist']]
        if not entries or len({row['id'] for row in entries}) != len(entries):
            raise ValueError(f'Empty or duplicate journal stages: {tag}')
        quests.extend(pack('<9I', intern(tag), intern(name), planet, intern(planet_name),
                           plot, base, quest['priority'], count, len(entries)))
        for row in sorted(entries, key=lambda e: e['id']):
            text = localized(journal, row['text'], res.tlk)
            fraction = row['xp_percentage']
            stages.extend(pack('<3IfI', row['id'], intern(text), row['end'], fraction, round(base * fraction)))
        count += len(entries)

    if not 0 < len(tags) <= 256 or count > 8192 or len(pool) > 2*1024*1024:
        raise ValueError('Journal exceeds campaign limits')
    header = pack('<4s4I', b'JRL1', profile, len(tags), count, len(pool))
    checksum = crc32(pool, crc32(stages, crc32(quests, crc32(header))))
    out.write(header)
    out.write(pack('<I', checksum))
    out.writelines((quests, stages, pool))
    print(f'Journal: {len(tags)} quests, {count} stages; save profile {profile:08x}')
