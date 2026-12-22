#include "ncs.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint8_t *data; uint32_t size; } Script;
static Script condition, clear_talk, hangar, attack, jump, face, sion;
static NcsHost host;
static char **signatures;
static uint32_t count;
static int talk, left, dead, ebon, faction, attacks, jumps, locks, facings, moves, effects;
static NcsClosure *queue[8];
static uint32_t owners[8], queued;

enum { CALLER=12, PC=31, ATTON=43, POINT=77, SION=81, DEST=94 };

static const char *signature(void *user, uint16_t id) {
    (void)user;
    return id < count ? signatures[id] : NULL;
}

static int execute(const Script *s) {
    NcsResult r;
    assert(s->data);
    if (!ncs_run(&host, s->data, s->size, CALLER, 20000, &r)) {
        fprintf(stderr, "Fault at %u: %s\n", r.pc, r.error);
        abort();
    }
    return r.value;
}

static int resume(NcsClosure *closure, uint32_t owner) {
    NcsResult r;
    if (!ncs_resume(&host, closure, owner, 20000, &r)) {
        fprintf(stderr, "Closure fault at %u: %s\n", r.pc, r.error);
        abort();
    }
    return r.value;
}

static void later(NcsClosure *closure, uint32_t owner) {
    assert(queued < sizeof(queue)/sizeof(*queue));
    owners[queued] = owner;
    queue[queued++] = ncs_retain(closure);
}

static bool dispatch(void *user, uint32_t self, uint16_t id, const NcsValue *a,
                     uint8_t argc, NcsValue *ret) {
    (void)user;
    assert(argc == strlen(signatures[id])-1);
    switch (id) {
        case 578: // GetGlobalBoolean
            assert(!strcmp(a[0].s, "G_NPC_talk"));
            ret->i = talk;
            break;
        case 579: // SetGlobalBoolean; a nested run observes the new global
            assert(!strcmp(a[0].s, "G_NPC_talk"));
            talk = a[1].i;
            assert(execute(&condition) == talk);
            break;
        case 581: // SetGlobalNumber
            if (!strcmp(a[0].s, "107PER_MG_LEFT")) left = a[1].i;
            else if (!strcmp(a[0].s, "107PER_MG_DEAD")) dead = a[1].i;
            else if (!strcmp(a[0].s, "107PER_MG_EBON")) ebon = a[1].i;
            else return false;
            break;
        case 6: resume(a[1].a, a[0].o); break; // AssignCommand
        case 7: // DelayCommand
            assert(self == CALLER && (a[0].f == 0.2f || a[0].f == 1.0f));
            later(a[1].a, self);
            break;
        case 294: later(a[0].a, self); break; // ActionDoCommand
        case 9: assert(self == CALLER || self == SION); break;
        case 548: ret->o = PC; break;
        case 200: // GetObjectByTag
            assert(a[1].i == 0);
            if (!strcmp(a[0].s, "Atton")) ret->o = ATTON;
            else if (!strcmp(a[0].s, "DarthSion")) ret->o = SION;
            else if (!strcmp(a[0].s, "WP_PC_1") || !strcmp(a[0].s, "wp_pc_sion") ||
                     !strcmp(a[0].s, "wp_sion")) ret->o = POINT;
            else return false;
            break;
        case 412: // ChangeToStandardFaction
            assert(a[0].o == ATTON);
            faction = a[1].i;
            break;
        case 37: // ActionAttack
            assert(self == ATTON && a[0].o == PC && !a[1].i);
            attacks++;
            break;
        case 197: // GetWaypointByTag
            assert(!strcmp(a[0].s, "WP_PC_Council"));
            ret->o = POINT;
            break;
        case 196: // ActionJumpToObject
            assert(self == PC && a[0].o == POINT && a[1].i);
            jumps++;
            break;
        case 213: assert(a[0].o == POINT); ret->o = DEST; break;
        case 223: // GetPositionFromLocation
            assert(a[0].o == DEST);
            ret->v[0] = 1.25f; ret->v[1] = -3; ret->v[2] = 7;
            break;
        case 143: // SetFacingPoint
            assert(self == PC && a[0].v[0] == 1.25f && a[0].v[1] == -3 && a[0].v[2] == 7);
            facings++;
            break;
        case 505: assert(self == PC && a[0].o == PC && a[1].i); locks++; break;
        case 768: assert(a[0].i == 1); ret->i = 0; break;
        case 451: assert(a[0].i == 50); ret->o = 98; break;
        case 220: // ApplyEffectToObject
            assert(a[0].i == 1 && a[1].o == 98 && a[2].o == SION && a[3].f == 10.0f);
            effects++;
            break;
        case 21: assert(a[0].o == DEST && !a[1].i); moves++; break;
        case 28: assert(a[0].o == POINT); ret->f = 53; break;
        case 10: assert(self == PC && a[0].f == 53); facings++; break;
        case 60: ret->s = a[0].s; break; // already uppercase; result aliases argument
        default: fprintf(stderr, "Unexpected action %u\n", id); return false;
    }
    return true;
}

static void mark_effect(void *user, char type, uint32_t handle) {
    assert(type == 'e' && handle == 98);
    ++*(unsigned *)user;
}

static void roundtrip(void) {
    FILE *f = tmpfile();
    assert(f && fputc(42, f) == 42);
    for (uint32_t i = 0; i < queued; i++) {
        assert(ncs_save(f, queue[i]));
        ncs_release(queue[i]);
    }
    long end = ftell(f);
    assert(end > 1 && fputc(99, f) == 99);
    rewind(f);
    assert(fgetc(f) == 42);
    for (uint32_t i = 0; i < queued; i++) {
        queue[i] = ncs_load(f);
        assert(queue[i]);
    }
    assert(ftell(f) == end && fgetc(f) == 99 && !ncs_load(f));
    // Reject damaged data and impossible lengths without resuming anything.
    assert(!fseek(f, end-1, SEEK_SET));
    int last = fgetc(f);
    assert(last != EOF && !fseek(f, end-1, SEEK_SET));
    assert(fputc(last ^ 1, f) != EOF && !fseek(f, 1, SEEK_SET));
    for (uint32_t i = 1; i < queued; i++) {
        NcsClosure *intact = ncs_load(f);
        assert(intact);
        ncs_release(intact);
    }
    assert(!ncs_load(f));
    assert(!fseek(f, 5, SEEK_SET) && fputc(255, f) != EOF && !fseek(f, 1, SEEK_SET));
    assert(!ncs_load(f));
    fclose(f);
}

static void drain(Script *source) {
    // Deliberately invalidate the caller's original script before any scheduled
    // command runs. Commands can enqueue another command while being resumed.
    memset(source->data, 0, source->size);
    roundtrip();
    unsigned marked = 0;
    for (uint32_t i = 0; i < queued; i++) ncs_visit_handles(queue[i], mark_effect, &marked);
    // Only the restored Sion cutscene captures a movement effect in each command.
    assert(marked == (source == &sion && effects ? queued : 0));
    for (uint32_t i = 0; i < queued; i++) {
        resume(queue[i], owners[i]);
        ncs_release(queue[i]);
    }
    queued = 0;
}

static void gameplay(bool restored) {
    talk = 1;
    assert(execute(&condition) == 1);
    execute(&clear_talk);
    assert(!talk && !execute(&condition));
    left = dead = ebon = -1;
    execute(&hangar);
    assert(left == 25 && dead == 0 && ebon == 0);
    execute(&jump);
    assert(jumps == 1);
    execute(&attack);
    assert(queued == 2 && !attacks && !faction);
    drain(&attack);
    assert(attacks == 1 && faction == 1);
    if (restored) {
        execute(&face);
        assert(queued == 1 && locks == 1 && !facings);
        drain(&face);
        assert(facings == 1);
    }
    int before = facings;
    execute(&sion);
    // TSLRCM additionally slows Sion before starting the same delayed moves.
    assert(queued == 3 && effects == (restored ? 1 : 0));
    drain(&sion);
    assert(facings == before+1 && moves == 2);
}

static void edges(void) {
    NcsResult r;
    uint8_t code[] = {
        'N','C','S',' ','V','1','.','0','B',0,0,0,0,
        4,5,0,1,'X', 42,0, 4,5,0,1,'Y', // global X, SAVEBP, local Y
        44,16,0,0,0,4,0,0,0,4, 29,0,0,0,0,39,
        39,1,255,255,255,252,0,4, 3,1,255,255,255,248,0,4,
        20,35, 5,0,0,60,1, 4,5,0,2,'X','Y', 11,35, 32,0,
        5,0,1,38,1, 27,0,255,255,255,252, 43,0, 32,0
    };
    code[12] = sizeof(code);
    assert(ncs_validate(&host, code, sizeof(code), &r));
    assert(ncs_run(&host, code, sizeof(code), 12, 100, &r));
    memset(code, 0, sizeof(code));
    roundtrip();
    assert(queued == 1 && resume(queue[0], 91) == 1 && resume(queue[0], 92) == 1);
    ncs_release(queue[0]);
    queued = 0;

    // Vector components occupy separate 4-byte words. Scale [1,2,3], then
    // extract y via DESTRUCT and compare it to a mixed int/float expression.
    uint8_t vector[] = {
        'N','C','S',' ','V','1','.','0','B',0,0,0,0,
        4,4,63,128,0,0, 4,4,64,0,0,0, 4,4,64,64,0,0,
        4,4,64,64,0,0, 22,59, 33,1,0,12,0,4,0,4,
        4,3,0,0,0,8, 4,4,64,0,0,0, 21,37, 11,33, 32,0
    };
    vector[12] = sizeof(vector);
    assert(ncs_run(&host, vector, sizeof(vector), 1, 40, &r) && r.value == 1);

    // SELF must be resolved at invocation, not treated as an object with ID 0.
    uint8_t objects[] = {'N','C','S',' ','V','1','.','0','B',0,0,0,29,
                         4,6,0,0,0,0, 4,6,0,0,0,1, 11,34, 32,0};
    assert(ncs_run(&host, objects, sizeof(objects), PC, 40, &r) && r.value == 0);
    assert(ncs_run(&host, objects, sizeof(objects), NCS_OBJECT_INVALID, 40, &r) && r.value == 1);

    // Restored cutscenes break past the cleanup of object locals. The
    // previous frame's result must survive, even when a string is spilled.
    uint8_t spill[] = {'N','C','S',' ','V','1','.','0','B',0,0,0,0,
                       4,5,0,5,'A','t','t','o','n',4,5,0,5,'a','t','t','o','n',11,35,
                       42,0,4,6,0,0,0,0,4,5,0,1,'X',43,0,32,0};
    spill[12]=sizeof(spill);
    assert(ncs_run(&host,spill,sizeof(spill),PC,40,&r) && r.value==1);

    // Integer initializers must still stop at each instruction boundary.
    uint8_t init[] = {'N','C','S',' ','V','1','.','0','B',0,0,0,37,
                      2,3,4,3,255,255,255,249,1,1,255,255,255,248,0,4,27,0,255,255,255,252,32,0};
    const uint32_t stops[] = {15,21,29,35};
    for (unsigned i=0; i<4; ++i) {
        assert(!ncs_run(&host, init, sizeof(init), PC, i+1, &r));
        assert(r.steps == i+1 && r.pc == stops[i]);
    }
    assert(ncs_run(&host, init, sizeof(init), PC, 5, &r) && r.value == -7 && r.steps == 5);
    init[26] = 252; // Copy to the temporary itself, leaving the global zero.
    assert(ncs_run(&host, init, sizeof(init), PC, 5, &r) && r.value == 0);

    uint8_t loop[] = {'N','C','S',' ','V','1','.','0','B',0,0,0,19,29,0,0,0,0,0};
    assert(!ncs_run(&host, loop, sizeof(loop), 1, 37, &r));
    assert(r.steps == 37 && r.pc == 13 && r.error);
    loop[18] = 3;
    assert(!ncs_validate(&host, loop, sizeof(loop), &r) && r.pc == 13);
    loop[13] = 4; loop[14] = 5; loop[15] = 1;
    assert(!ncs_run(&host, loop, sizeof(loop), 1, 40, &r) && !r.steps);
    loop[13] = 27; loop[14] = 0; memset(loop+15, 255, 3); loop[18] = 252;
    assert(!ncs_run(&host, loop, sizeof(loop), 1, 40, &r) && r.pc == 13);
    uint8_t div[] = {'N','C','S',' ','V','1','.','0','B',0,0,0,29,
                     4,3,0,0,0,1, 4,3,0,0,0,0, 23,32, 32,0};
    assert(!ncs_run(&host, div, sizeof(div), 1, 40, &r) && r.pc == 25 && r.steps == 3);
}

static uint32_t number(FILE *f) {
    uint32_t n;
    assert(fread(&n, 4, 1, f) == 1);
    return n;
}

int main(int argc, char **argv) {
    assert(argc == 3);
    FILE *f = fopen(argv[1], "rb");
    assert(f);
    count = number(f);
    signatures = calloc(count, sizeof(*signatures));
    assert(signatures);
    for (uint32_t i = 0; i < count; i++) {
        uint32_t n = number(f);
        signatures[i] = calloc(n+1, 1);
        assert(signatures[i] && fread(signatures[i], 1, n, f) == n);
    }
    host = (NcsHost){NULL, signature, dispatch};
    struct { const char *key; Script *script; } examples[] = {
        {"/c_npctalk", &condition}, {"/a_npctalk", &clear_talk}, {"107per/a_hangar_load", &hangar},
        {"/a_102attattack", &attack}, {"/a_262jmppc", &jump}, {"298tel/a_facehk", &face},
        {"903mal/a_sion", &sion}, {NULL, NULL}
    };
    char key[40];
    unsigned scripts = 0, instructions = 0, sources = 0;
    while (fread(key, 1, sizeof(key), f) == sizeof(key)) {
        uint32_t n = number(f);
        uint8_t *data = malloc(n);
        assert(data && fread(data, 1, n, f) == n);
        NcsResult result;
        if (!ncs_validate(&host, data, n, &result)) {
            // Workshop 907mal mislabels an NSS source file as NCS. It must not
            // be interpreted as executable bytes.
            if (strcmp(key, "907mal/a_turnkreia") || n < 11 || memcmp(data, "void main()", 11)) {
                fprintf(stderr, "%s at %u: %s\n", key, result.pc, result.error);
                return 1;
            }
            sources++;
        } else {
            instructions += result.steps;
            scripts++;
            for (int i = 0; examples[i].key; i++) if (!strcmp(key, examples[i].key)) {
                *examples[i].script = (Script){data, n};
                data = NULL;
                break;
            }
        }
        free(data);
    }
    assert(feof(f));
    fclose(f);
    gameplay(!strcmp(argv[2], "tslrcm"));
    edges();
    for (int i = 0; examples[i].key; i++) free(examples[i].script->data);
    for (uint32_t i = 0; i < count; i++) free(signatures[i]);
    free(signatures);
    printf("Decoded %u NCS (%u instructions), rejected %u NSS; script and fault tests passed\n",
           scripts, instructions, sources);
    return 0;
}
