"""Compile one KOTOR II DLG, retaining GFF list indices and link order."""
from struct import Struct, unpack_from

from module import fields, uint


_HEADER = Struct('<4s20I')
_NODE = Struct('<9If8I3fI5f11I')
_LINK = Struct('<4I')
_CALL = Struct('<7I')
_PAIR = Struct('<2I')
_AUTO = 0xffffffff


def _flags(row, *names):
    return sum(1 << bit for bit, name in enumerate(names) if row.get(name))


def write_talk(out, res, data, localized):
    root = fields(data)
    strings = bytearray()
    offsets = {}

    def intern(text):
        if text not in offsets:
            if '\0' in text:
                raise ValueError('Embedded NUL in dialogue string')
            offsets[text] = len(strings)
            strings.extend(text.encode('utf-8'))
            strings.append(0)
        return offsets[text]

    intern('')
    # Call zero denotes an absent script, distinct from a script returning false.
    calls = bytearray(_CALL.size)
    call_ids = {}

    def script(row, action, second):
        name = row.get(('script' if action else 'active') + ('2' if second else ''))
        if not name:
            return 0
        prefix = 'actionparam' if action else 'param'
        arg = row.get(prefix + ('strb' if second else 'stra'), '')
        # The two original Falt offer links miss the underscore in the
        # globalcat name used by delivery and all later checks.
        if name == 'c_global_eq' and arg == '203TEL_DroidInt1':
            arg = '203TEL_DroidInt_1'
        suffix = 'b' if second else ''
        # GFF signed ints arrive from fields() as their unsigned bit patterns.
        values = tuple(row.get(f'{prefix}{i}{suffix}', 0) for i in range(1, 6))
        key = (name, arg, values)
        if key not in call_ids:
            call_ids[key] = len(calls) // _CALL.size
            calls.extend(_CALL.pack(intern(name), intern(arg), *values))
        return call_ids[key]

    links = bytearray()

    def link_list(indices, target_count):
        start = len(links) // _LINK.size
        for i in indices:
            link = fields(data, i)
            if link['index'] >= target_count:
                raise ValueError(f"DLG link {i} targets {link['index']} of {target_count} nodes")
            # In the original medbay, k_getitem sets the container's local
            # 40 before invoking the one-shot tutorial. TSLRCM separates the
            # dialogue's latch from the item pickup latch using local 41.
            if medbay and link.get('active') == 'c_local_set' and link.get('param1') == 40 and link.get('not'):
                link['param1'] = 41
            links.extend(_LINK.pack(link['index'], script(link, False, False),
                                    script(link, False, True), _flags(link, 'not', 'not2', 'logic', 'ischild')))
        return start, len(indices)

    entries, replies = root['entrylist'], root['replylist']
    medbay = len(entries) == 1 and fields(data, entries[0]).get('vo_resref') == '001got_meds001'
    _, starts = link_list(root['startinglist'], len(entries))
    nodes = bytearray()
    animations = bytearray()
    for group, children, target in ((entries, 'replieslist', replies), (replies, 'entrieslist', entries)):
        for i in group:
            n = fields(data, i)
            if medbay and n.get('script') == 'a_local_set' and n.get('actionparam1') == 40:
                n['actionparam1'] = 41
            first = len(animations) // _PAIR.size
            anims = n.get('animlist', ())
            for j in anims:
                a = fields(data, j)
                animations.extend(_PAIR.pack(intern(a['participant']), a['animation']))
            text = localized(data, n['text'], res.tlk)
            ref = uint(data, n['text'] + 4)
            voice_ms = 0
            if ref != _AUTO and uint(res.tlk, 20 + 40*ref) & 4:
                seconds, = unpack_from('<f', res.tlk, 20 + 40*ref + 36)
                if 0 < seconds < _AUTO / 1000:
                    voice_ms = round(seconds * 1000)
            flags = _flags(n, 'nodeunskippable', 'soundexists', 'recordvo', 'recordnovooverri', 'recordnooverri')
            nodes.extend(_NODE.pack(
                intern(text), ref, intern(n.get('speaker', '')), intern(n.get('listener', '')),
                intern(n.get('vo_resref', '')), intern(n.get('sound', '')), intern(n.get('quest', '')),
                n.get('questentry', _AUTO), n.get('plotindex', _AUTO), n.get('plotxppercentage', 1.0),
                n.get('nodeid', _AUTO), n.get('delay', _AUTO), voice_ms, n.get('waitflags', 0),
                n.get('cameraid', _AUTO), n.get('cameraangle', 0), n.get('cameraanimation', _AUTO),
                n.get('camvideffect', _AUTO), n.get('camheightoffset', 0), n.get('tarheightoffset', 0),
                n.get('camfieldofview', -1), n.get('fadetype', 0), n.get('fadelength', 0),
                n.get('fadedelay', 0), *n.get('fadecolor', (0, 0, 0)), n.get('emotion', 0),
                n.get('facialanim', _AUTO), n.get('postprocnode', 0), n.get('alienracenode', 0), flags,
                script(n, True, False), script(n, True, True), *link_list(n[children], len(target)),
                first, len(anims)))

    stunts = bytearray()
    for i in root.get('stuntlist', ()):
        s = fields(data, i)
        stunts.extend(_PAIR.pack(intern(s['participant']), intern(s['stuntmodel'])))
    refs = [intern(root.get(key, '')) for key in ('endconversation', 'endconverabort', 'cameramodel',
                                                  'vo_id', 'ambienttrack')]
    out.write(_HEADER.pack(
        b'DLG1', len(entries), len(replies), starts, len(links) // _LINK.size, len(calls) // _CALL.size,
        len(animations) // _PAIR.size, len(stunts) // _PAIR.size, len(strings), *refs,
        root.get('delayentry', 0), root.get('delayreply', 0), root.get('conversationtype', 0),
        root.get('computertype', 0), root.get('postprocowner', 0), root.get('alienraceowner', 0),
        _flags(root, 'skippable', 'animatedcut', 'unequipitems', 'unequiphitem', 'oldhitcheck', 'recordnovo')))
    for table in (nodes, links, calls, animations, stunts, strings):
        out.write(table)
