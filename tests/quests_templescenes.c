#include "paths.h"

// The prison vision is entirely silent. Observe the actual camera entries,
// keeping the harness's script-fault and command-limit checks in place.
static void (*logEvent)(const char *,const char *,int);
static const char *scene;
static unsigned entries[8],seen;
static void record(const char *kind,const char *ref,int value) {
    logEvent(kind,ref,value);
    if (!strcmp(kind,"entry") && !strcasecmp(ref,scene)) {
        assert(seen<COUNT(entries));
        entries[seen++]=value;
    }
}
static void watch(const char *ref) {
    scene=ref; seen=0;
    logEvent=hooks.trace; hooks.trace=record;
}
static void check(const unsigned *expected,unsigned count) {
    assert(seen==count && !memcmp(entries,expected,count*sizeof(*expected)));
    seen=0;
}
#define played(...) check((const unsigned[]){__VA_ARGS__},COUNT(((const unsigned[]){__VA_ARGS__})))

static void logs(void) {
    fresh("410dxn"); waitFrames(160); settle(); // Xarga's delayed landing briefing
    assert(worldGet(worldSpawn("g_i_progspike01",W_ITEM,position(worldPC()),worldPC(),30)));
    useTag("sec_terminal"); chooseText("Slice the computer"); chooseText("Access officer logs");
    watch("holo_cap");
    const char *const logs[]={"254-03","255-13B","255-33"};
    for (unsigned i=0;i<COUNT(logs);++i) {
        chooseText(logs[i]);
        waitFrames(80); settle(); // a_holo_message delays playback four seconds
        if (!i) played(9,10,11,12,13);
        else if (i==1) played(5,6,7,8,13);
        else played(0,1,2,3,4,13);
        assert(conversation && talk_current(conversation)->index==21-i);
        assert(strstr(talk_current(conversation)->text,logs[i]));
        assert(!worldLocal(byTag("sec_terminal"),40+i,true));
    }
    chooseText("Log out"); assert(!conversation);
}

static void available(int npc,const char *ref) {
    NcsValue args[]={{.type='i',.i=npc},{.type='s',.s=ref}},result={.type='i'};
    assert(engineAction(NULL,worldPC(),697,args,2,&result) && result.i);
}
static void precognition(bool handmaiden) {
    fresh("903mal"); settle();
    available(2,"p_mand"); available(9,"p_visas"); available(7,"p_mira");
    if (handmaiden) available(4,"p_handmaiden");
    warp("906mal",NULL); settle();
    watch("pc_precog"); stepAt("tr_pc_precog");
    if (handmaiden) played(0,4,1,2,3);
    else played(4,1,2,3);
    assert(!conversation);
}
static void scouts(void) {
    fresh("403dxn"); settle();
    // Finish Mandalore's introduction to enable his camp patrol.
    chooseText("trying to get to Onderon"); chooseText("prove myself");
    chooseText("nothing you can think of"); chooseText("going to blow up");
    chooseText("see what I can do");
    stepAt("g_mandalore"); assert(!conversation);
    uint32_t mandalore=byTag("g_mandalore");
    watch("mandbark");
    // Signal the PC heartbeat event. k_mandalore_ud checks proximity and
    // rolls d100 before it queues the bark behind Mandalore's patrol.
    game.random=15000; // 93
    NcsValue args[]={{.type='o',.i=mandalore},{.type='i',.i=1001}},result={0};
    assert(engineAction(NULL,mandalore,131,args,2,&result)); // SignalEvent
    for (unsigned i=0;i<3600 && !seen;++i) waitFrames(1);
    settle(); played(0);
    assert(!conversation && !worldLocal(mandalore,60,true));
}
void cases(void) {
    logs();
    if (restored) { precognition(true); precognition(false); scouts(); }
}
