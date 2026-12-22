#include "ncs.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

_Static_assert(sizeof(float) == 4, "NCS requires 32-bit floats");

enum {
    CPDOWNSP = 1, RSADD, CPTOPSP, CONST, ACTION, LOGAND, LOGOR, INCOR, EXCOR,
    BOOLAND, EQUAL, NEQUAL, GEQ, GT, LT, LEQ, SHLEFT, SHRIGHT, USHRIGHT,
    ADD, SUB, MUL, DIV, MOD, NEG, COMP, MOVSP, STORE_STATEALL, JMP, JSR, JZ,
    RETN, DESTRUCT, NOT, DECSP, INCSP, JNZ, CPDOWNBP, CPTOPBP, DECBP, INCBP,
    SAVEBP, RESTOREBP, STORE_STATE, NOP
};
enum {
    INT = 3, FLOAT, STRING, OBJECT, EFFECT = 0x10, EVENT, LOCATION, TALENT,
    II = 0x20, FF, OO, SS, STRUCT, IF, FI, EE = 0x30, TT, LL, UU,
    VV = 0x3a, VF, FV
};

enum { HEADER = 13, MAX_SLOTS = 65536 };
static const char types[] = {
    [INT]='i', [FLOAT]='f', [STRING]='s', [OBJECT]='o',
    [EFFECT]='e', [EVENT]='t', [LOCATION]='l', [TALENT]='u'
};
static const char bad_stack[] = "Invalid stack access";
static const char bad_type[] = "Unexpected operand type";
static const char no_memory[] = "Out of memory";
static const char overflow[] = "NCS stack overflow";
static const char zero_divisor[] = "Division by zero";
static const char bad_target[] = "Invalid instruction target";

static uint16_t u16(const uint8_t *p) {
    return (uint16_t)(p[0] << 8 | p[1]);
}

static uint32_t u32(const uint8_t *p) {
    return (uint32_t)u16(p) << 16 | u16(p + 2);
}

static bool header(const uint8_t *bytes, uint32_t size, NcsResult *out) {
    *out = (NcsResult){0};
    if (!bytes || size < HEADER + 2 || memcmp(bytes, "NCS V1.0B", 9) || u32(bytes + 9) != size) {
        out->error = "Invalid NCS V1.0 header or size";
        return false;
    }
    out->pc = HEADER;
    return true;
}

// Instruction offsets, byte counts and float representations are big endian.
static uint32_t width(const uint8_t *p, uint32_t left) {
    if (left < 2) return 0;
    unsigned op = p[0], t = p[1];
    uint32_t n;
    switch (op) {
        case CPDOWNSP: case CPTOPSP: case CPDOWNBP: case CPTOPBP:
            if (t != 1 || left < 8 || ((u32(p+2) | u16(p+6)) & 3)) return 0;
            return 8;
        case RSADD: return t < sizeof(types) && types[t] ? 2 : 0;
        case CONST:
            if (t < INT || t > OBJECT || left < 4) return 0;
            n = t == STRING ? 4u + u16(p+2) : 6u;
            break;
        case ACTION: return !t && left >= 5 ? 5 : 0;
        case LOGAND: case LOGOR: case INCOR: case EXCOR: case BOOLAND:
        case SHLEFT: case SHRIGHT: case USHRIGHT: case MOD: return t == II ? 2 : 0;
        case EQUAL: case NEQUAL:
            if (t == STRUCT) return left >= 4 && u16(p+2) && !(u16(p+2) & 3) ? 4 : 0;
            return (t >= II && t <= SS) || (t >= EE && t <= UU) ? 2 : 0;
        case GEQ: case GT: case LT: case LEQ: return t == II || t == FF ? 2 : 0;
        case ADD: case SUB: case MUL: case DIV:
            if (t == II || t == FF || t == IF || t == FI) return 2;
            if (op == ADD && t == SS) return 2;
            return (op <= SUB ? t == VV : t == VF || t == FV) ? 2 : 0;
        case NEG: return t == INT || t == FLOAT ? 2 : 0;
        case COMP: case NOT: return t == INT ? 2 : 0;
        case MOVSP: case DECSP: case INCSP: case DECBP: case INCBP:
            return t == (op == MOVSP ? 0 : INT) && left >= 6 && !(u32(p+2) & 3) ? 6 : 0;
        case JMP: case JSR: case JZ: case JNZ: return !t && left >= 6 ? 6 : 0;
        case RETN: case SAVEBP: case RESTOREBP: case NOP: return !t ? 2 : 0;
        case DESTRUCT:
            if (t != 1 || left < 8 || ((u16(p+2) | u16(p+4) | u16(p+6)) & 3)) return 0;
            return u16(p+4) + u16(p+6) <= u16(p+2) ? 8 : 0;
        case STORE_STATEALL: return 2;
        case STORE_STATE: return left >= 10 && !((u32(p+2) | u32(p+6)) & 3) ? 10 : 0;
        default: return 0;
    }
    return n <= left ? n : 0;
}

static uint32_t target(const uint8_t *p, uint32_t pc, uint32_t size) {
    int64_t delta = *p == STORE_STATE || *p == STORE_STATEALL ? p[1] : (int32_t)u32(p+2);
    int64_t pos = pc + delta;
    return pos >= HEADER && pos <= size - 2 ? (uint32_t)pos : 0;
}

static const char *signature(const NcsHost *host, const uint8_t *p) {
    if (!host || !host->signature) return NULL;
    const char *sig = host->signature(host->user, u16(p+2));
    return sig && sig[0] && strlen(sig + 1) >= p[4] ? sig : NULL;
}

static bool validate(const NcsHost *host, const void *bytes, uint32_t size, NcsResult *out,
                     uint32_t entry, uint32_t globals, uint32_t locals) {
    if (!header(bytes, size, out)) return false;
    bool found = entry == 0;
    const uint8_t *code = bytes;
    // First pass marks instruction boundaries; second catches jumps into operands.
    uint8_t *starts = calloc(size / 8 + 1, 1);
    if (!starts) { out->error = no_memory; return false; }
    for (int pass = 0; pass < 2 && !out->error; pass++) {
        for (uint32_t pc = HEADER; pc < size;) {
            out->pc = pc;
            const uint8_t *p = code + pc;
            uint32_t n = width(p, size - pc);
            if (!n) { out->error = "Invalid or truncated instruction"; break; }
            if (!pass) {
                starts[pc/8] |= 1u << (pc % 8);
                out->steps++;
                if (*p == ACTION && host && !signature(host, p)) {
                    out->error = "Unknown action or invalid argument count";
                    break;
                }
            } else if ((*p >= STORE_STATEALL && *p <= JZ) || *p == JNZ || *p == STORE_STATE) {
                uint32_t dest = target(p, pc, size);
                if (!dest || !(starts[dest/8] & (1u << (dest % 8)))) {
                    out->error = bad_target;
                    break;
                }
                // A saved command must point to a real store instruction's
                // continuation and match its declared capture ranges.
                if (dest == entry && (*p == STORE_STATEALL ||
                    (*p == STORE_STATE && u32(p+2)/4 == globals && u32(p+6)/4 == locals)))
                    found = true;
            }
            pc += n;
        }
    }
    free(starts);
    if (!found && !out->error) out->error = "Invalid stored action";
    return !out->error;
}

bool ncs_validate(const NcsHost *host, const void *bytes, uint32_t size, NcsResult *out) {
    return validate(host, bytes, size, out, 0, 0, 0);
}

// One cell per four *script* bytes, independent of host pointer width. Strings
// are immutable; copying a stack range or snapshot only shares their storage.
typedef struct {
    uint32_t refs;
    size_t len;
    char text[];
} String;

typedef struct {
    char type;
    union { int32_t i; uint32_t o; float f; String *s; };
} Cell;

typedef struct {
    uint32_t refs, size;
    uint8_t code[];
} Program;

struct NcsClosure {
    Program *program;
    uint32_t refs, pc, bp, count;
    Cell cells[];
};

typedef struct {
    const NcsHost *host;
    const uint8_t *code;
    Program *program;
    uint32_t self, size, sp, bp, depth, capacity, frame_capacity, arg_capacity;
    Cell *stack;
    uint32_t *frames;
    NcsValue *args;
    NcsClosure *pending;
} Machine;

static String *string_new(const void *src, size_t len) {
    if (len > SIZE_MAX - sizeof(String) - 1) return NULL;
    String *s = malloc(sizeof(*s) + len + 1);
    if (!s) return NULL;
    s->refs = 1;
    s->len = len;
    if (src) memcpy(s->text, src, len);
    s->text[len] = '\0';
    return s;
}

static const char *text(const Cell *c) {
    return c->s ? c->s->text : "";
}

static void drop(Cell *c) {
    if (c->type == 's' && c->s && !--c->s->refs) free(c->s);
}

static void truncate_stack(Machine *m, uint32_t sp) {
    while (m->sp > sp) drop(&m->stack[--m->sp]);
}

static void copy_cells(Cell *dst, const Cell *src, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        dst[i] = src[i];
        if (dst[i].type == 's' && dst[i].s) dst[i].s->refs++;
    }
}

static const char *reserve(Machine *m, uint32_t more) {
    if (more > MAX_SLOTS - m->sp) return overflow;
    if (m->sp + more <= m->capacity) return NULL;
    uint32_t cap = m->capacity ? m->capacity : 32;
    while (cap < m->sp + more) cap *= 2;
    Cell *s = realloc(m->stack, cap * sizeof(*s));
    if (!s) return no_memory;
    m->stack = s;
    m->capacity = cap;
    return NULL;
}

static void free_program(Program *program) {
    if (program && !--program->refs) free(program);
}

NcsClosure *ncs_retain(NcsClosure *closure) {
    if (closure) closure->refs++;
    return closure;
}

void ncs_release(NcsClosure *closure) {
    if (!closure || --closure->refs) return;
    free_program(closure->program);
    for (uint32_t i = 0; i < closure->count; i++) drop(&closure->cells[i]);
    free(closure);
}

void ncs_visit_handles(const NcsClosure *closure,
                       void (*visit)(void *user, char type, uint32_t handle), void *user) {
    if (!closure) return;
    for (uint32_t i = 0; i < closure->count; i++) {
        const Cell *cell = closure->cells + i;
        switch (cell->type) {
            case 'e': case 't': case 'l': case 'u':
                visit(user, cell->type, cell->o);
                break;
        }
    }
}

// Save records have a big-endian byte count, script size, entry, BP and SP,
// followed by the original NCS and typed cells. Strings are length-prefixed;
// no native layout, pointers or refcounts are persisted. A trailing FNV-1a
// checksum detects accidental damage to the code, metadata or cell values.
enum { RECORD_HEADER = 24, RECORD_MAX = 8 * 1024 * 1024 };

static void encode(uint8_t *dst, uint32_t n) {
    dst[0] = (uint8_t)(n >> 24);
    dst[1] = (uint8_t)(n >> 16);
    dst[2] = (uint8_t)(n >> 8);
    dst[3] = (uint8_t)n;
}

static uint32_t checksum(uint32_t hash, const uint8_t *bytes, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) hash = (hash ^ bytes[i]) * UINT32_C(16777619);
    return hash;
}

bool ncs_save(FILE *file, const NcsClosure *c) {
    if (!file || !c) return false;
    uint32_t size = c->program->size;
    uint32_t total = RECORD_HEADER + 4 + 5*c->count;
    if (size > RECORD_MAX - total) return false;
    total += size;
    for (uint32_t i = 0; i < c->count; i++) {
        const Cell *cell = c->cells+i;
        if (cell->type == 's' && cell->s) {
            if (cell->s->len > RECORD_MAX - total) return false;
            total += (uint32_t)cell->s->len;
        } else if (!cell->type || !strchr("ifosetlu", cell->type)) return false;
    }
    uint8_t h[RECORD_HEADER] = {'N','C','Q','1'};
    encode(h+4, total);
    encode(h+8, size);
    encode(h+12, c->pc);
    encode(h+16, c->bp);
    encode(h+20, c->count);
    if (fwrite(h, 1, sizeof(h), file) != sizeof(h) ||
        fwrite(c->program->code, 1, size, file) != size) return false;
    uint32_t hash = checksum(UINT32_C(2166136261), h, sizeof(h));
    hash = checksum(hash, c->program->code, size);
    for (uint32_t i = 0; i < c->count; i++) {
        const Cell *cell = c->cells+i;
        uint32_t bits;
        switch (cell->type) {
            case 's': bits = cell->s ? (uint32_t)cell->s->len : 0; break;
            case 'f': memcpy(&bits, &cell->f, sizeof(bits)); break;
            case 'i': bits = (uint32_t)cell->i; break;
            default: bits = cell->o; break;
        }
        h[0] = (uint8_t)cell->type;
        encode(h+1, bits);
        if (fwrite(h, 1, 5, file) != 5) return false;
        hash = checksum(hash, h, 5);
        if (cell->type == 's' && bits) {
            if (fwrite(cell->s->text, 1, bits, file) != bits) return false;
            hash = checksum(hash, (const uint8_t *)cell->s->text, bits);
        }
    }
    encode(h, hash);
    return fwrite(h, 1, 4, file) == 4;
}

NcsClosure *ncs_load(FILE *file) {
    uint8_t h[RECORD_HEADER];
    if (!file || fread(h, 1, sizeof(h), file) != sizeof(h) || memcmp(h, "NCQ1", 4)) return NULL;
    uint32_t total = u32(h+4), size = u32(h+8), entry = u32(h+12);
    uint32_t bp = u32(h+16), count = u32(h+20);
    if (total > RECORD_MAX || size > total || size < HEADER+2 || entry < HEADER ||
        bp > count || count > MAX_SLOTS || total - size < RECORD_HEADER + 4 + 5*count) return NULL;
    uint32_t strings = total - size - RECORD_HEADER - 4 - 5*count;
    Program *program = malloc(sizeof(*program) + size);
    if (!program) return NULL;
    program->size = size;
    program->refs = 1;
    NcsResult r;
    if (fread(program->code, 1, size, file) != size ||
        !validate(NULL, program->code, size, &r, entry, bp, count-bp)) {
        free(program);
        return NULL;
    }
    uint32_t hash = checksum(UINT32_C(2166136261), h, sizeof(h));
    hash = checksum(hash, program->code, size);
    NcsClosure *c = malloc(sizeof(*c) + count*sizeof(Cell));
    if (!c) { free(program); return NULL; }
    c->program = program;
    c->refs = 1;
    c->pc = entry;
    c->bp = bp;
    c->count = 0;
    while (c->count < count) {
        if (fread(h, 1, 5, file) != 5) goto fail;
        hash = checksum(hash, h, 5);
        uint32_t bits = u32(h+1);
        Cell *cell = c->cells + c->count++;
        cell->type = (char)h[0];
        switch (cell->type) {
            case 'i': cell->i = (int32_t)bits; break;
            case 'f': memcpy(&cell->f, &bits, sizeof(bits)); break;
            case 'o': case 'e': case 't': case 'l': case 'u': cell->o = bits; break;
            case 's':
                cell->s = NULL;
                if (bits > strings) goto fail;
                strings -= bits;
                if (bits) {
                    cell->s = string_new(NULL, bits);
                    if (!cell->s || fread(cell->s->text, 1, bits, file) != bits) goto fail;
                    hash = checksum(hash, (const uint8_t *)cell->s->text, bits);
                }
                break;
            default: goto fail;
        }
    }
    if (!strings && fread(h, 1, 4, file) == 4 && u32(h) == hash) return c;
fail:
    ncs_release(c);
    return NULL;
}

static const char *capture(Machine *m, const uint8_t *p, uint32_t pc) {
    uint32_t entry = target(p, pc, m->size);
    if (!entry) return bad_target;
    uint32_t globals = *p == STORE_STATE ? u32(p+2)/4 : m->bp;
    uint32_t locals = *p == STORE_STATE ? u32(p+6)/4 : m->sp - m->bp;
    if (m->bp > m->sp || globals > m->bp || locals > m->sp - m->bp) return bad_stack;
    // The host may unload the script before any scheduled command executes.
    // Make one private code image on first capture, shared by all descendants.
    if (!m->program) {
        size_t bytes = sizeof(Program) + (size_t)m->size;
        if (bytes < m->size) return no_memory;
        m->program = malloc(bytes);
        if (!m->program) return no_memory;
        m->program->refs = 1;
        m->program->size = m->size;
        memcpy(m->program->code, m->code, m->size);
    }
    NcsClosure *c = malloc(sizeof(*c) + (globals + locals) * sizeof(Cell));
    if (!c) return no_memory;
    c->program = m->program;
    c->program->refs++;
    c->refs = 1;
    c->pc = entry;
    c->bp = globals;
    c->count = globals + locals;
    if (globals) copy_cells(c->cells, m->stack + m->bp - globals, globals);
    if (locals) copy_cells(c->cells + globals, m->stack + m->sp - locals, locals);
    ncs_release(m->pending);
    m->pending = c;
    return NULL;
}

static const char *action(Machine *m, const uint8_t *p) {
    const char *sig = signature(m->host, p);
    if (!sig || !m->host->action) return "Unknown action or invalid argument count";
    uint32_t argc = p[4], sp = m->sp;
    if (argc > m->arg_capacity) {
        NcsValue *args = realloc(m->args, argc * sizeof(*args));
        if (!args) return no_memory;
        m->args = args;
        m->arg_capacity = argc;
    }
    // The compiler pushes arguments right-to-left. The action pseudo-argument
    // is in the state register, not in a stack slot. Keep string arguments live
    // until after copying the callback result (which can alias an argument).
    bool consumes_state = false;
    for (uint32_t i = 0; i < argc; i++) {
        NcsValue *v = &m->args[i];
        v->type = sig[i+1];
        if (v->type == 'a') {
            if (consumes_state || !m->pending) return "Missing stored action";
            consumes_state = true;
            v->a = m->pending;
        } else if (v->type == 'v') {
            if (sp < 3) return bad_stack;
            sp -= 3;
            for (int j = 0; j < 3; j++) {
                if (m->stack[sp+j].type != 'f') return bad_type;
                v->v[j] = m->stack[sp+j].f;
            }
        } else {
            if (!sp) return bad_stack;
            Cell *c = &m->stack[--sp];
            if (c->type != v->type) return "Action argument type mismatch";
            switch (v->type) {
                case 's': v->s = text(c); break;
                case 'i': v->i = c->i; break;
                case 'f': v->f = c->f; break;
                case 'o': case 'e': case 't': case 'l': case 'u': v->o = c->o; break;
                default: return "Invalid action signature";
            }
        }
    }
    char type = sig[0];
    NcsValue result = {.type = type};
    if (!m->host->action(m->host->user, m->self, u16(p+2), m->args, (uint8_t)argc, &result))
        return "Action handler failed";
    if (result.type != type) return "Action return type mismatch";
    Cell value = {.type = type, .s = NULL};
    switch (type) {
        case 'x': case 'v': break;
        case 's':
            if (result.s && *result.s) {
                value.s = string_new(result.s, strlen(result.s));
                if (!value.s) return no_memory;
            }
            break;
        case 'f': value.f = result.f; break;
        case 'i': value.i = result.i; break;
        case 'o': case 'e': case 't': case 'l': case 'u': value.o = result.o; break;
        default: return "Invalid action result signature";
    }
    if (consumes_state) {
        ncs_release(m->pending);
        m->pending = NULL;
    }
    truncate_stack(m, sp);
    if (type == 'x') return NULL;
    const char *error = reserve(m, type == 'v' ? 3 : 1);
    if (error) { drop(&value); return error; }
    if (type == 'v') {
        for (int i = 0; i < 3; i++) m->stack[m->sp++] = (Cell){.type='f', .f=result.v[i]};
    } else m->stack[m->sp++] = value;
    return NULL;
}

static const char *compare(Machine *m, const uint8_t *p) {
    uint32_t count = p[1] == STRUCT ? u16(p+2)/4 : 1;
    if (m->sp < 2*count) return bad_stack;
    Cell *a = m->stack + m->sp - 2*count, *b = a + count;
    if (p[1] != STRUCT) {
        char type = p[1] >= EE ? types[EFFECT + p[1] - EE] : "ifos"[p[1] - II];
        if (a->type != type) return bad_type;
    }
    bool equal = true;
    for (uint32_t i = 0; i < count; i++) {
        if (a[i].type != b[i].type) return bad_type;
        switch (a[i].type) {
            case 's': equal = !strcasecmp(text(a+i), text(b+i)); break;
            case 'f': equal = a[i].f == b[i].f; break;
            case 'i': equal = a[i].i == b[i].i; break;
            default: equal = a[i].o == b[i].o; break;
        }
        if (!equal) break;
    }
    truncate_stack(m, m->sp - 2*count);
    m->stack[m->sp++] = (Cell){.type='i', .i=(*p == EQUAL) == equal};
    return NULL;
}

static const char *binary(Machine *m, unsigned op, unsigned t) {
    if (t >= VV) {
        uint32_t count = t == VV ? 6 : 4;
        if (m->sp < count) return bad_stack;
        Cell *a = m->stack + m->sp - count;
        for (uint32_t i = 0; i < count; i++) if (a[i].type != 'f') return bad_type;
        float first = a[0].f;
        for (int i = 0; i < 3; i++) {
            float x = t == FV ? first : a[i].f;
            float y = t == VF ? a[3].f : a[(t == FV ? 1 : 3) + i].f;
            if (op == DIV && !y) return zero_divisor;
            a[i].f = op == ADD ? x+y : op == SUB ? x-y : op == MUL ? x*y : x/y;
        }
        m->sp -= count - 3;
        return NULL;
    }
    if (m->sp < 2) return bad_stack;
    Cell *a = m->stack + m->sp - 2, *b = a+1;
    if (t == SS) {
        if (a->type != 's' || b->type != 's') return bad_type;
        if (!a->s) *a = *b;
        else if (b->s) {
            size_t x = a->s->len, y = b->s->len;
            if (x > SIZE_MAX - y) return no_memory;
            String *s = string_new(NULL, x+y);
            if (!s) return no_memory;
            memcpy(s->text, text(a), x);
            memcpy(s->text+x, text(b), y);
            drop(a);
            drop(b);
            a->s = s;
        }
    } else if (t == II) {
        if (a->type != 'i' || b->type != 'i') return bad_type;
        int32_t x = a->i, y = b->i;
        uint32_t u = (uint32_t)x, shift = (uint32_t)y & 31;
        switch (op) {
            case LOGAND: a->i = x && y; break;
            case LOGOR: a->i = x || y; break;
            case INCOR: a->i = x | y; break;
            case EXCOR: a->i = x ^ y; break;
            case BOOLAND: a->i = x & y; break;
            case GEQ: a->i = x >= y; break;
            case GT: a->i = x > y; break;
            case LT: a->i = x < y; break;
            case LEQ: a->i = x <= y; break;
            case SHLEFT: a->i = (int32_t)(u << shift); break;
            // Aurora's two right shifts round towards zero and down respectively.
            case SHRIGHT: a->i = (int32_t)(x < 0 ? 0u - ((0u-u) >> shift) : u >> shift); break;
            case USHRIGHT: a->i = (int32_t)(x < 0 ? ~(~u >> shift) : u >> shift); break;
            case ADD: a->i = (int32_t)(u + (uint32_t)y); break;
            case SUB: a->i = (int32_t)(u - (uint32_t)y); break;
            case MUL: a->i = (int32_t)(u * (uint32_t)y); break;
            case DIV: case MOD:
                if (!y) return zero_divisor;
                if (x == INT32_MIN && y == -1) return "Integer division overflow";
                a->i = op == DIV ? x / y : x % y;
                break;
        }
    } else {
        if (a->type != (t == IF ? 'i' : 'f') || b->type != (t == FI ? 'i' : 'f')) return bad_type;
        float x = t == IF ? (float)a->i : a->f, y = t == FI ? (float)b->i : b->f;
        if (op >= GEQ && op <= LEQ) {
            a->type = 'i';
            a->i = op == GEQ ? x >= y : op == GT ? x > y : op == LT ? x < y : x <= y;
        } else {
            if (op == DIV && !y) return zero_divisor;
            a->type = 'f';
            a->f = op == ADD ? x+y : op == SUB ? x-y : op == MUL ? x*y : x/y;
        }
    }
    m->sp--;
    return NULL;
}

static const char *push_frame(Machine *m, uint32_t pc) {
    if (m->depth == MAX_SLOTS) return overflow;
    if (m->depth == m->frame_capacity) {
        uint32_t cap = m->frame_capacity ? m->frame_capacity * 2 : 16;
        uint32_t *frames = realloc(m->frames, cap * sizeof(*frames));
        if (!frames) return no_memory;
        m->frames = frames;
        m->frame_capacity = cap;
    }
    m->frames[m->depth++] = pc;
    return NULL;
}

static const char *execute(Machine *m, uint32_t limit, NcsResult *out) {
    if (!limit) limit = 1000000;
    while (out->steps < limit) {
        uint32_t pc = out->pc;
        const uint8_t *p = m->code + pc;
        uint32_t n = width(p, m->size - pc);
        if (!n) return "Invalid or truncated instruction";
        uint32_t next = pc + n, sp = m->sp;
        unsigned op = p[0], t = p[1];
        out->steps++;
        const char *error = NULL;
        switch (op) {
            case RSADD: case CONST: {
                error = reserve(m, 1);
                if (error) return error;
                // The compiler initializes integer globals with RSADD, CONST,
                // CPDOWNSP -8,4, MOVSP -4. AI scripts repeat this hundreds of
                // times per actor. Keep the original step and stack limits.
                static const uint8_t assign[] = {
                    CPDOWNSP,1,255,255,255,248,0,4, MOVSP,0,255,255,255,252
                };
                if (op == RSADD && t == INT && limit-out->steps >= 3 && sp < MAX_SLOTS-1 &&
                    m->size-pc >= 8+sizeof(assign) && p[2] == CONST && p[3] == INT &&
                    !memcmp(p+8, assign, sizeof(assign))) {
                    m->stack[m->sp++] = (Cell){.type='i', .i=(int32_t)u32(p+4)};
                    out->steps += 3;
                    next = pc + 8 + sizeof(assign);
                    break;
                }
                Cell c = {.type=types[t], .s=NULL};
                if (t == STRING) {
                    if (op == CONST && u16(p+2)) {
                        c.s = string_new(p+4, u16(p+2));
                        if (!c.s) return no_memory;
                    }
                } else if (t == OBJECT) {
                    c.o = op == CONST && !u32(p+2) ? m->self : NCS_OBJECT_INVALID;
                } else if (t == FLOAT) {
                    uint32_t bits = op == CONST ? u32(p+2) : 0;
                    memcpy(&c.f, &bits, sizeof(bits));
                } else if (t == INT) c.i = op == CONST ? (int32_t)u32(p+2) : 0;
                else c.o = 0;
                m->stack[m->sp++] = c;
                break;
            }
            case CPDOWNSP: case CPTOPSP: case CPDOWNBP: case CPTOPBP: {
                uint32_t base = op >= CPDOWNBP ? m->bp : sp;
                uint32_t pos = base + (int32_t)u32(p+2)/4, count = u16(p+6)/4;
                if (base > sp || pos > base || count > base - pos) return bad_stack;
                if (!count) break;
                if (op == CPTOPSP || op == CPTOPBP) {
                    error = reserve(m, count);
                    if (error) return error;
                    copy_cells(m->stack+sp, m->stack+pos, count);
                    m->sp += count;
                } else if (pos != sp - count) {
                    // The destination is below the source, including for overlap.
                    for (uint32_t i = 0; i < count; i++) {
                        drop(m->stack+pos+i);
                        copy_cells(m->stack+pos+i, m->stack+sp-count+i, 1);
                    }
                }
                break;
            }
            case ACTION: error = action(m, p); break;
            case EQUAL: case NEQUAL: error = compare(m, p); break;
            case LOGAND: case LOGOR: case INCOR: case EXCOR: case BOOLAND:
            case GEQ: case GT: case LT: case LEQ: case SHLEFT: case SHRIGHT: case USHRIGHT:
            case ADD: case SUB: case MUL: case DIV: case MOD: error = binary(m, op, t); break;
            case NEG: case COMP: case NOT: {
                if (!sp) return bad_stack;
                Cell *c = &m->stack[sp-1];
                if (c->type != types[t]) return bad_type;
                if (t == FLOAT) c->f = -c->f;
                else if (op == NEG) c->i = (int32_t)(0u - (uint32_t)c->i);
                else c->i = op == NOT ? !c->i : ~c->i;
                break;
            }
            case MOVSP: {
                int32_t delta = (int32_t)u32(p+2)/4;
                if (delta < -(int32_t)sp) return bad_stack;
                if (delta > 0) {
                    error = reserve(m, (uint32_t)delta);
                    if (error) return error;
                    memset(m->stack+sp, 0, (size_t)delta * sizeof(Cell));
                    m->sp += delta;
                } else truncate_stack(m, sp + delta);
                break;
            }
            case STORE_STATEALL: case STORE_STATE: error = capture(m, p, pc); break;
            case JMP: case JSR: case JZ: case JNZ:
                if (op == JZ || op == JNZ) {
                    if (!sp) return bad_stack;
                    if (m->stack[sp-1].type != 'i') return bad_type;
                    if ((m->stack[--m->sp].i != 0) != (op == JNZ)) break;
                }
                if (op == JSR) error = push_frame(m, next);
                next = target(p, pc, m->size);
                if (!next) return bad_target;
                break;
            case RETN:
                if (!m->depth) {
                    if (sp && m->stack[sp-1].type == 'i') out->value = m->stack[sp-1].i;
                    return NULL;
                }
                next = m->frames[--m->depth];
                break;
            case DESTRUCT: {
                uint32_t size = u16(p+2)/4, offset = u16(p+4)/4, keep = u16(p+6)/4;
                if (size > sp) return bad_stack;
                uint32_t start = sp-size;
                truncate_stack(m, start+offset+keep);
                for (uint32_t i = 0; i < offset; i++) drop(m->stack+start+i);
                if (offset && keep) memmove(m->stack+start, m->stack+start+offset, keep * sizeof(Cell));
                m->sp = start+keep;
                break;
            }
            case DECSP: case INCSP: case DECBP: case INCBP: {
                uint32_t base = op >= DECBP ? m->bp : sp;
                uint32_t pos = base + (int32_t)u32(p+2)/4;
                if (base > sp || pos >= base) return bad_stack;
                Cell *c = m->stack + pos;
                if (c->type != 'i') return bad_type;
                c->i = (int32_t)((uint32_t)c->i + (op == INCSP || op == INCBP ? 1u : UINT32_MAX));
                break;
            }
            case SAVEBP:
                error = reserve(m, 1);
                if (error) return error;
                // BP points just past the globals, before the saved BP word.
                m->stack[m->sp++] = (Cell){.type='i', .i=(int32_t)m->bp};
                m->bp = sp;
                break;
            case RESTOREBP:
                // A break can bypass the cleanup of switch-scope locals.
                // The saved BP is at the anchor, not in the last local.
                if (m->bp>=sp || m->stack[m->bp].type!='i' ||
                    (uint32_t)m->stack[m->bp].i>m->bp) return "Invalid saved base pointer";
                truncate_stack(m,m->bp+1);
                m->bp = (uint32_t)m->stack[--m->sp].i;
                break;
            case NOP: break;
        }
        if (error) return error;
        out->pc = next;
    }
    return "Instruction limit reached";
}

static bool run(Machine *m, uint32_t limit, NcsResult *out) {
    out->error = execute(m, limit, out);
    truncate_stack(m, 0);
    free(m->stack);
    free(m->frames);
    free(m->args);
    ncs_release(m->pending);
    free_program(m->program);
    return !out->error;
}

bool ncs_run(const NcsHost *host, const void *bytes, uint32_t size, uint32_t self,
             uint32_t limit, NcsResult *out) {
    if (!header(bytes, size, out)) return false;
    Machine m = {.host=host, .self=self, .code=bytes, .size=size};
    return run(&m, limit, out);
}

bool ncs_resume(const NcsHost *host, const NcsClosure *closure, uint32_t self,
                uint32_t limit, NcsResult *out) {
    *out = (NcsResult){0};
    if (!closure) { out->error = "Missing stored action"; return false; }
    Machine m = {.host=host, .self=self, .program=closure->program, .bp=closure->bp};
    out->pc = closure->pc;
    out->error = reserve(&m, closure->count);
    if (out->error) return false;
    copy_cells(m.stack, closure->cells, closure->count);
    m.sp = closure->count;
    m.program->refs++;
    m.code = m.program->code;
    m.size = m.program->size;
    return run(&m, limit, out);
}
