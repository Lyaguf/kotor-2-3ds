"""Compile module-scoped campaign resources for the native event runtime."""
from collections import Counter
from io import BytesIO
from struct import pack, unpack_from
import re
from zlib import crc32

from module import table

NCS, DLG = 2010, 2029
TEMPLATES = (2025, 2027, 2032, 2035, 2040, 2042, 2044, 2051, 2058)
TYPES = dict(void='x', int='i', float='f', object='o', object_id='o', string='s', vector='v',
             action='a', effect='e', event='t', location='l', talent='u')


def actions(res):
    source = res.get('nwscript', 2009).decode('latin1')
    source = re.sub(r'//[^\n]*|/\*.*?\*/', '', source, flags=re.S)
    result = {}
    for ret, name, args in re.findall(r'(?m)^\s*(\w+)\s+(\w+)\s*\(([^)]*)\)\s*;', source):
        parts = re.sub(r'\[[^]]*\]', '', args).split(',')
        sig = TYPES[ret.lower()] + ''.join(TYPES[p.split()[0].lower()] for p in parts if p.strip())
        if len(sig) >= 20 or name in result:
            raise ValueError(f'Unsupported action declaration: {name}')
        result[name] = len(result), sig
    if len(result) != 877 or result.get('StartNewModule', (-1,))[0] != 509:
        raise ValueError('Expected the KotOR II NWScript action table')
    return result


def _bind_spawned_actor(data, declarations):
    # The restored Zhug scene has a switch with `object actor = CreateObject`
    # local to one case, then references that local in *another invocation*.
    # The NCS compiler counted the unexecuted declaration in STORE_STATE and
    # MOVSP. Rebind the missing local using the authored tag before capture;
    # never let the VM read a nonexistent stack slot. Match the instruction
    # pattern rather than patching by file offset or script name.
    def call(name, argc):
        return pack('>BBHB', 5, 0, declarations[name][0], argc)

    tail = (call('CreateObject', 4) + pack('>BBiH', 1, 1, -8, 4) + pack('>BBi', 27, 0, -4))
    capture = pack('>BBII', 44, 16, 0, 12)
    start = data.find(tail)
    if start < 0:
        return data
    start += len(tail)
    if data[start:start+2] != b'\x1d\0' or not data.startswith(capture, start+6):
        return data
    jump = data.rfind(b'\x25\0', 13, start)
    if jump < 0 or jump + unpack_from('>i', data, jump+2)[0] != start+6:
        return data
    # Only repair the two-case, spawn/assign idiom. The new block goes at
    # EOF, keeping every original branch target and closure offset valid.
    assign = pack('>BBiH', 3, 1, -4, 4) + call('AssignCommand', 2)
    if assign not in data[start+6:] or data.count(capture) != 1:
        return data
    before = start-len(tail)-6
    pos = data.rfind(b'\x04\x05', 13, before)
    if pos < 0 or pos+4+unpack_from('>H', data, pos+2)[0] != before:
        return data
    body = bytearray(data)
    body[jump+2:jump+6] = pack('>i', len(body)-jump)
    body += pack('>BBi', 4, 3, 0) + data[pos:before] + call('GetObjectByTag', 2)
    body += pack('>BBi', 29, 0, start+6-len(body))
    body[9:13] = pack('>I', len(body))
    return bytes(body)


# Some NWScript compilers leave switch-scope locals in the frame layout of
# later cases. The dispatch jumps over their RSADDs. Restore those slots on
# direct entry only; ordinary fall-through already executed the declarations.
_CASE = re.compile(rb'(?:\x03\x01\xff\xff\xff\xfc\x00\x04\x04\x03....\x0b\x20\x25\x00....){2,}\x1d\x00....', re.S)


def _switch_frames(data):
    body = None
    for table in _CASE.finditer(data):
        default = table.end()-6
        end = default + unpack_from('>i', data, default+2)[0]
        if (end < default+18 or end+6 > len(data) or
                data[end-12:end-4] != b'\x1d\0\0\0\0\x0c\x1b\0' or
                data[end:end+6] != pack('>BBi', 27, 0, -4)):
            continue
        # The unreachable MOVSP immediately preceding the common break
        # encodes the exact size of the leaked lexical scope.
        scope = -unpack_from('>i', data, end-4)[0]
        jumps = list(range(table.start()+16, default, 22))
        targets = [p + unpack_from('>i', data, p+2)[0] for p in jumps]
        if targets != sorted(targets) or targets[0] != table.end() or targets[-1] >= end:
            continue
        locals_ = []
        branches = []
        for lo, hi in zip(targets, targets[1:]+[end-6]):
            branches.append(bytes(locals_))
            pos = lo
            while pos < hi:
                op, ty = data[pos:pos+2]
                if op == 2:
                    locals_.extend(data[pos:pos+2])
                if op in (1, 3, 33, 38, 39):
                    pos += 8
                elif op == 4 and ty == 5:
                    pos += 4 + unpack_from('>H', data, pos+2)[0]
                elif op in (4, 27, 29, 30, 31, 35, 36, 37, 40, 41):
                    pos += 6
                elif op in (11, 12) and ty == 36:
                    pos += 4
                else:
                    pos += 10 if op == 44 else 5 if op == 5 else 2
            # Locals declared inside a braced case are removed by its own
            # MOVSP before the break, unlike the switch-scope declarations.
            if (hi-lo >= 12 and data[hi-12:hi-10] == b'\x1b\0' and
                    data[hi-6:hi-4] == b'\x1d\0' and data[hi-20:hi-18] != b'\x01\x01'):
                delta = unpack_from('>i', data, hi-10)[0]
                if delta < 0:
                    del locals_[delta//2:]
        if len(locals_)*2 != scope:
            continue
        for jump, target, slots in zip(jumps, targets, branches):
            if not slots:
                continue
            if body is None:
                body = bytearray(data)
            body[jump+2:jump+6] = pack('>i', len(body)-jump)
            body += slots
            body += pack('>BBi', 29, 0, target-len(body))
    if body is None:
        return data
    body[9:13] = pack('>I', len(body))
    return bytes(body)


def _loop_index(data):
    # Restored Khoonda defense uses nested variables named i. The compiler
    # compares the *previous* i to the bound but increments the inner i.
    # Only correct a stale read when the same local drives the object lookup
    # and post-increment and the back edge targets this exact comparison.
    read = lambda delta: pack('>BBiH', 3, 1, delta, 4)
    check = read(-12) + read(-8) + b'\x10\x20\x1f\0'
    head = data.find(check)
    if head < 0 or not data.startswith(b'\x02\x06'+read(-12), head+24):
        return data
    end = head+18+unpack_from('>i', data, head+20)[0]
    step = read(-8) + pack('>BBiBBiBBi', 36, 3, -12, 27, 0, -4, 29, 0, head-end+6)
    if end <= head+24 or data[end-len(step):end] != step:
        return data
    return data[:head] + read(-8) + data[head+8:]


def _shape_breaks(data, declarations):
    # Floating mines stop scanning when GetTag(candidate) matches the droid.
    # Those breaks bypass MOVSP for the faction and, on a successful save,
    # damage locals. The explosion then reads a non-location off the stack.
    # Require the actual iterator loop and use the candidate's stack depth,
    # not a script name, tag, or hard-coded offset.
    def call(name, argc):
        return pack('>BBHB', 5, 0, declarations[name][0], argc)

    first = call('GetFirstObjectInShape', 6)
    if first not in data:
        return data
    assign = first + pack('>BBiHBBi', 1, 1, -8, 4, 27, 0, -4)
    check = pack('>BBiH', 3, 1, -4, 4) + call('GetIsObjectValid', 1)
    start = data.find(assign + check)
    if start < 0:
        return data
    loop = start + len(assign)
    test = re.compile(rb'\x03\x01(....)\x00\x04' + re.escape(call('GetTag', 1)) +
                      rb'\x04\x05(..)([a-zA-Z0-9_]+)\x0b\x23\x1f\x00\x00\x00\x00\x12'
                      rb'\x1d\x00....\x1d\x00\x00\x00\x00\x06', re.S)
    body = None
    for match in test.finditer(data, loop+len(check)):
        if unpack_from('>H', match[2])[0] != len(match[3]):
            continue
        jump = match.end()-12
        end = jump + unpack_from('>i', data, jump+2)[0]
        if not jump < end <= len(data) or data[end-6:end] != pack('>BBi', 29, 0, loop-end+6):
            continue
        if data.find(call('GetNextObjectInShape', 6), loop, end) < 0:
            continue
        cleanup = unpack_from('>i', match[1])[0]+4
        if cleanup >= 0 or cleanup % 4:
            continue
        # The second jump only skips an empty else; its six bytes suffice
        # for MOVSP, preserving all other jumps, closures and save offsets.
        if body is None:
            body = bytearray(data)
        body[jump:jump+12] = pack('>BBiBBi', 27, 0, cleanup, 29, 0, end-jump-6)
    return bytes(body) if body is not None else data


def script(data, declarations):
    if data.startswith(b'NCS V1.0B'):
        if len(data) < 15 or unpack_from('>I', data, 9)[0] != len(data):
            raise ValueError('Invalid NCS extent')
        repaired = _bind_spawned_actor(data, declarations)
        if repaired is not data:
            return repaired
        data = _shape_breaks(data, declarations)
        return _switch_frames(_loop_index(data))
    # Some restored resources are straight-line NWScript source labelled as
    # NCS. Compile calls, literals and local bindings; never execute host code.
    source = re.sub(r'//[^\n]*|/\*.*?\*/', '', data.decode('latin1'), flags=re.S)
    tokens = re.findall(r'"[^"\n]*"|\w+|[^\s]', source)
    pos = 0
    locals_ = {}

    def take(expected=None):
        nonlocal pos
        token = tokens[pos] if pos < len(tokens) else None
        if token is None or expected is not None and token != expected:
            raise ValueError(f'Unexpected NWScript token {token!r}, expected {expected!r}')
        pos += 1
        return token

    def expression(depth):
        token = take()
        if token.isdecimal():
            return 'i', pack('>BBi', 4, 3, int(token))
        if token.startswith('"'):
            text = token[1:-1].encode('latin1')
            return 's', pack('>BBH', 4, 5, len(text)) + text
        if token in locals_:
            kind, offset = locals_[token]
            return kind, pack('>BBih', 3, 1, (offset-depth)*4, 4)
        idx, sig = declarations[token]
        take('(')
        args = []
        count = len(sig)-1
        # First record the argument extents, then compile right-to-left to
        # account for the stack offsets of local reads inside nested calls.
        for i in range(count):
            if i:
                take(',')
            start = pos
            level = 0
            while level or tokens[pos] not in (',', ')'):
                sym = take()
                level += (sym == '(') - (sym == ')')
            args.append((start, pos))
        take(')')
        end = pos
        code = bytearray()
        for i in reversed(range(count)):
            pos_set(args[i][0])
            kind, sub = expression(depth)
            if pos != args[i][1]:
                raise ValueError(f'Invalid expression in {token}')
            if sig[i+1] == 'a' and kind == 'x':
                code += pack('>BBIIBBi', 44, 16, 0, depth*4, 29, 0, len(sub)+8) + sub + b'\x20\0'
            elif kind == sig[i+1]:
                code += sub
                depth += 3 if kind == 'v' else 1
            else:
                raise ValueError(f'Invalid argument {i} to {token}')
        pos_set(end)
        return sig[0], code + pack('>BBHB', 5, 0, idx, count)

    def pos_set(index):
        nonlocal pos
        pos = index

    for token in ('void', 'main', '(', ')', '{'):
        take(token)
    body = bytearray()
    while tokens[pos] != '}':
        declaration = tokens[pos] in ('int', 'string', 'object')
        if declaration:
            expected, name = TYPES[take()], take()
            take('=')
        else:
            expected = 'x'
        kind, chunk = expression(len(locals_))
        if kind != expected:
            raise ValueError('Invalid statement result')
        body += chunk
        if declaration:
            locals_[name] = kind, len(locals_)
        take(';')
    take('}')
    if pos != len(tokens):
        raise ValueError('Uncompiled statements after main')
    if locals_:
        body += pack('>BBi', 27, 0, -4*len(locals_))
    body += b'\x20\0'
    return b'NCS V1.0B' + pack('>I', len(body)+13) + body


def write_tables(out, res):
    for ref, key in [('plot', 'xp'), ('planetary', 'name'), ('tutorial', 'message_pc0'),
                     ('spells', 'forcepoints'), ('traps', 'name'), ('feedbacktext', 'strref')]:
        rows = table(res, ref)
        out.write(pack('<I', len(rows)))
        for row in rows:
            val = row.get(key) or 0
            label = row.get({'spells': 'impactscript', 'traps': 'trapscript'}.get(ref, 'label'), '')
            if ref == 'traps':
                out.write(pack('<20s20s3B17xI', label.encode('ascii'), row['resref'].encode('ascii'),
                               *(int(row[k] or 0) for k in ('setdc', 'detectdcmod', 'disarmdcmod')), int(val)))
            else:
                out.write(pack('<60sI', label.encode('ascii'), int(val) & 0xffffffff))
    rep = table(res, 'repute')
    out.write(pack('<I', len(rep)))
    for row in rep:
        out.write(bytes(int(v or 0) for k, v in row.items() if k != 'label'))


def _link_scenes(directory):
    # Some multi-area scenes ship the actors or script in just one of the
    # involved modules. Share the existing record, never copy payloads or
    # make unrelated same-name resources visible across the entire game.
    def link(kind, target, source, name, original=None):
        if (2, target, 'objects') not in directory or (kind, '', name) in directory:
            return
        record = directory.get((kind, source, original or name))
        if record:
            directory.setdefault((kind, target, name), record)

    for target, source, scripts in (
        ('003ebo', '004ebo', 'a_stopfght a_unlockpms'),
        ('101per', '003ebo', 'c_chkastrogation c_chkt3cand c_t3_message_0'),
        ('102per', '105per', 'a_setseccam'),
        ('152har', '101per', 'c_chkmedlog1 c_chkmedlog2 c_chkmedlog3 c_chkmedlog4 a_setswitch c_endseccam'),
        ('261tel', '203tel', 'c_202batono c_b4d4pc c_mission1status'),
        ('298tel', '299tel', 'a_hk50mertrainat'),
        ('301nar', '003ebo', 'a_attontmp'),
        ('403dxn', '003ebo', 'a_dxun_cs'),
        ('501ond', '003ebo', 'c_on_ebon'),
        ('906mal', '901mal', 'k_def_amb_storm'),
    ):
        for name in scripts.split():
            link(NCS, target, source, name)

    # Nar Shaddaa's cantina reuses the landing pad's Vossk flashbacks.
    for ref in ('n_azanti002', 'p_mira001', 'p_hanharr001',
                *(f'n_gand{i:03}' for i in range(2, 5)), *(f'n_zhug{i:03}' for i in range(8, 17))):
        link(2027, '306nar', '301nar', ref)

    # These DLG condition/action fields and UTC spawn events misspell a
    # resource with the corresponding parameters in the same install.
    link(NCS, '304nar', '', 'k_def_spawn_01', 'k_def_spawn01')
    link(NCS, '306nar', '', 'a_local_notset', 'c_local_notset')
    link(NCS, '351nar', '', 'c_global_fadeout', 'a_global_fadeout')
    link(NCS, '501ond', '', 'c_influence_bt', 'c_influence_bet')
    link(NCS, '601dan', '601dan', 'a_stock_geedadan', 'a_stock_geeda')


class _Payloads:
    """Intern converted records in the output stream, not in memory."""
    def __init__(self, out):
        self.out = out
        self.offsets = {}

    def put(self, kind, data):
        out = self.out
        end = out.tell()
        key = kind, len(data), crc32(data)
        candidates = self.offsets.get(key, ())
        for start in candidates:
            out.seek(start)
            same = out.read(len(data)) == data
            out.seek(end)
            if same:
                return start
        out.write(data)
        self.offsets[key] = (*candidates, end)
        return end


def _encode(writer, *args):
    out = BytesIO()
    writer(out, *args)
    return out.getvalue()


def write_plot(out, res, decode, localized, *, games=True):
    from objects import write_objects, write_template
    from talks import write_talk
    declarations = actions(res)
    directory = {}
    base = out.tell()
    out.write(bytes(16))

    def record(kind, module, name, start, size):
        key = kind, module.lower(), name.lower()
        if key in directory or len(module) >= 12 or len(name) >= 32 or size <= 0:
            raise ValueError(f'Invalid story record: {key}')
        directory[key] = start-base, size

    def save(kind, module, name, writer, *args):
        # Singleton tables and large game banks stream directly into the scene.
        start = out.tell()
        writer(out, *args)
        record(kind, module, name, start, out.tell()-start)

    for _, sig in declarations.values():
        out.write(pack('<20s', sig.encode('ascii')))
    write_tables(out, res)
    from prompts import write_dialog
    save(1, '', 'dialog', write_dialog, res.tlk)
    from members import rules
    from effects import write_effects
    from creation import write_creation
    save(1, '', 'creation', write_creation, res)
    save(1, '', 'effects', write_effects, res)
    save(1, '', 'members', lambda f: f.write(rules(res)))
    # Compile each effective resource in its own module first. Even identical
    # source GFFs can resolve different tables or register localized strings.
    payloads = _Payloads(out)
    for m in res.modules:
        res.select(m)
        data = _encode(write_objects, res, localized)
        record(2, m, 'objects', payloads.put(2, data), len(data))
    res.select('001ebo')
    for m, ref, kind, data in res.effective((*TEMPLATES, NCS, DLG)):
        try:
            if kind == NCS:
                data = script(data, declarations)
            elif kind == DLG:
                data = _encode(write_talk, res, data, localized)
            else:
                data = _encode(write_template, res, localized, ref, kind, data)
            record(kind, m, ref, payloads.put(kind, data), len(data))
        except Exception as exc:
            raise ValueError(f'{m or "shared"}/{ref} ({kind}): {exc}') from exc
    del payloads
    if games:
        from pazaak import write_pazaak
        from turret import write_turret
        from swoop import write_swoop
        from cast import write_cast
        from cinema import write_cinema
        from sheets import write_sheets
        from skirmish import write_skirmish
        from logbook import write_logbook
        for name, writer in [('sheets', write_sheets), ('skirmish', write_skirmish), ('logbook', write_logbook)]:
            res.select('001ebo')
            save(3, '', name, writer, res, decode, localized)
        save(3, '', 'cinema', write_cinema, res, decode, localized)
        for name, writer in [('pazaak', write_pazaak), ('turret', write_turret), ('swoop', write_swoop), ('cast', write_cast)]:
            res.select('001ebo')
            save(3, '', name, writer, res, decode, localized)
    _link_scenes(directory)
    index = out.tell()
    for (kind, module, name), (offset, length) in sorted(directory.items()):
        out.write(pack('<I12s32sII', kind, module.encode(), name.encode(), offset, length))
    end = out.tell()
    out.seek(base)
    out.write(pack('<4s3I', b'PLT2', end-base, index-base, len(directory)))
    out.seek(end)
    res.select('001ebo')
    stats = Counter(kind for kind, _, _ in directory)
    print(f'Campaign: {stats[2]} areas, {stats[NCS]} scripts, {stats[DLG]} conversations, '
          f'{sum(stats[k] for k in TEMPLATES)} templates, {end-base:,} bytes')
