"""Compile the opening 001EBO interactions and their PC resources for story.c."""
from struct import pack, unpack_from
import math
import unicodedata
from zlib import crc32

import numpy as np

from module import fields, nearest_room, uint
from prompts import ENGLISH
from typography import clean


def dialog_text(data, pos, tlk):
    ref = uint(data, pos + 4)
    if ref == 0xffffffff:
        raw = data[pos+20:pos+20+uint(data, pos+16)] if uint(data, pos+8) else b''
    else:
        if ref >= uint(tlk, 12):
            raise ValueError(f'Talk table has no string {ref}; check the selected mod and language')
        if ref in ENGLISH:
            return ENGLISH[ref]
        start, size = unpack_from('<II', tlk, 20 + 40*ref + 28)
        start += uint(tlk, 16)
        raw = tlk[start:start+size]
    text = clean(raw.decode('cp1252', 'replace')).replace('«', '"').replace('»', '"')
    return unicodedata.normalize('NFKD', text).encode('ascii', 'ignore').decode()


def localized(data, pos, tlk):
    from language import track
    text = dialog_text(data, pos, tlk).replace('<CUSTOM30>', '1')
    text = text.replace('<FullName>', 'the Exile').replace('<FirstName>', 'the Exile')
    if text.startswith(('the Exile', '[the Exile')):
        text = text.replace('the Exile', 'The Exile', 1)
    return track(uint(data, pos + 4), text)


def samples(data):
    import miniaudio
    # KOTOR's streamed speech has a dummy 58-byte RIFF header before the MP3.
    if data[:8] == b'RIFF2\x00\x00\x00':
        data = data[58:]
    return miniaudio.decode(data, nchannels=1, sample_rate=22050,
                            output_format=miniaudio.SampleFormat.SIGNED16).samples.tobytes()


def write_journal(out, res, tlk):
    journal = res.get('global', 2056)
    identity = crc32(res.get('001ebo', 2023), crc32(journal, crc32(tlk)))
    identity = crc32('\0'.join(res.modules).encode(), identity)
    pool = bytearray()
    offsets = {}

    def intern(text):
        if text not in offsets:
            offsets[text] = len(pool)
            pool.extend(text.encode('ascii'))
            pool.append(0)
        return offsets[text]

    entries = []
    categories = fields(journal)['categories']
    for index in categories:
        quest = fields(journal, index)
        tag = intern(quest['tag'].lower())
        title = intern(localized(journal, quest['name'], tlk))
        for child in quest['entrylist']:
            stage = fields(journal, child)
            text = intern(localized(journal, stage['text'], tlk))
            entries.append(pack('<5I', tag, title, stage['id'], text, stage['end']))
    out.write(pack('<3I', identity, len(entries), len(pool)))
    out.writelines(entries)
    out.write(pool)
    print(f'Journal: {len(categories)} quests, {len(entries)} stages; save profile {identity:08x}')


# Corresponds to enum Line. Empty slots are unvoiced choices and item labels.
DIALOGUES = (
    ('intro', (11, 15, 21), ()), ('plscylsp', (2, 0), ()),
    ('comcon', (3, 5, 6, 7, 1, 8, 0), (2, 3, 1)),
    ('pilotdr', (0,), ()), ('glxy_map', (0,), ()),
)


def write_voices(path, res, source):
    """Build only alternate spoken lines, never an additional copy of the scene."""
    if not source.is_dir():
        raise ValueError(f'Voice folder not found: {source}')
    files = {p.stem.lower(): p for p in source.rglob('*.wav')}
    clips = []
    for ref, entries, replies in DIALOGUES:
        dlg = res.get(ref, 2029)
        nodes = fields(dlg)['entrylist']
        for index in entries:
            voice = files.get((fields(dlg, nodes[index]).get('vo_resref') or '').lower())
            clips.append(samples(voice.read_bytes()) if voice else b'')
        clips.extend([b''] * len(replies))
    clips.append(b'')
    if not any(clips):
        raise ValueError('No matching voice files. Select StreamVoice or its 001 subfolder.')
    if sum(map(len, clips)) > 180*44100:
        raise ValueError('Voice pack exceeds the three-minute dialogue buffer')
    temporary = path.with_suffix('.tmp')
    with temporary.open('wb') as out:
        out.write(pack('<4sI', b'DVO1', len(clips)))
        out.write(pack(f'<{len(clips)}I', *(len(clip)//2 for clip in clips)))
        for clip in clips:
            out.write(clip)
            out.write(bytes(-len(clip) % 32))
    temporary.replace(path)
    print(f'{sum(map(bool, clips))} voice overrides in {path}; other lines retain original audio')


def write_story(out, res, floors):
    tlk = res.tlk
    git = res.get('001ebo', 2023)
    area = fields(git)
    cameras = {c['cameraid']: c for c in (fields(git, i) for i in area['cameralist'])}
    # Prefer the English installation over any alternate Workshop recordings.
    voices = {p.stem.lower(): p for root in reversed(res.roots) for p in (root / 'StreamVoice/001').rglob('*.wav')}
    stations = {}
    for group, kind in [('door list', 2042), ('placeable list', 2044)]:
        for index, i in enumerate(area[group]):
            place = fields(git, i)
            data = res.get(place['templateresref'], kind)
            template = fields(data)
            dlg = template.get('conversation')
            if dlg not in ('plscylsp', 'comcon', 'pilotdr', 'glxy_map'):
                continue
            pos = np.array([place[k] for k in ('x', 'y')])
            title = localized(data, template['locname'], tlk).encode()
            stations[dlg] = pack('<2fI40s', *pos, nearest_room(floors, pos), title[:39])
            if dlg == 'pilotdr':
                gate = index
            elif dlg == 'plscylsp':
                item = fields(data, template['itemlist'][0])['inventoryres']
                uti = res.get(item, 2025)
                spike = localized(uti, fields(uti)['localizedname'], tlk)

    records, shots, audio = [], [], bytearray()

    def line(text, sound=b''):
        encoded = text.strip().encode()
        if len(encoded) >= 384:
            raise ValueError(f'Dialogue too long: {text}')
        records.append(pack('<384sII', encoded, len(audio)//2, len(sound)//2))
        audio.extend(sound)
        audio.extend(bytes(-len(audio) % 32))

    # Order is the Line enum in story.c. Use the controller branches, not PC mouse prompts.
    for ref, entries, replies in DIALOGUES:
        dlg = res.get(ref, 2029)
        root = fields(dlg)
        for i in entries:
            entry = fields(dlg, root['entrylist'][i])
            text = localized(dlg, entry['text'], tlk)
            if ref == 'comcon' and i in (3, 5):
                text = text.split('\n\n')[0]
            if ref == 'plscylsp' and i == 2:
                text = text.replace(' by pressing A', '')
            if ref == 'intro':
                # Only the playable part of the prologue is available; omit the skip-to-Peragus prompt.
                text = text.split('\n\n')[0]
                camera = cameras[entry['cameraid']]
                pos = np.array(camera['position'])
                room = nearest_room(floors, pos)
                pos[2] += camera['height']
                w, _, _, z = camera['orientation']
                yaw = -2 * math.atan2(z, w)
                pitch = math.radians(camera['pitch'] - 90)
                target = pos + (math.sin(yaw), math.cos(yaw), math.tan(pitch))
                shots.append(pack('<6fIf', *pos, *target, room, camera['fieldofview']))
            voice = voices.get(entry.get('vo_resref', '').lower())
            sound = samples(voice.read_bytes()) if voice else b''
            if not sound and ref == 'comcon' and i in (6, 7, 8):
                effect = {6: 'flock', 7: 'slock', 8: 'slct1'}[i]
                sound = samples(res.get('p_t3-m4_' + effect, 4))
            line(text, sound)
        for i in replies:
            reply = fields(dlg, root['replylist'][i])
            line(localized(dlg, reply['text'], tlk))
    line(spike)
    out.write(pack('<4I', gate, int(bool(res.mod)), len(records), len(audio)//2))
    out.writelines(stations[k] for k in ('plscylsp', 'comcon', 'pilotdr', 'glxy_map'))
    out.writelines(shots)
    out.writelines(records)
    out.write(audio)
    write_journal(out, res, tlk)
    print(f'{len(records)} story lines, {len(shots)} cameras, {len(audio)/44100:.1f}s audio')
