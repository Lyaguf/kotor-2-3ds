#include "paths.h"

static void available(int slot,const char *ref) {
    NcsValue args[]={{.type='i',.i=slot},{.type='s',.s=ref}},result={0};
    assert(membersAction(worldPC(),697,args,2,&result) && result.i);
}

// Several of these conversations are entirely automatic. Check each spoken
// entry while the actor is still on stage, including the remote Dxun updates.
static void (*logEvent)(const char *,const char *,int);
static const char *dialogue;
static const int *entries;
static int lastReply;
static uint32_t speaker,alternate;
static void record(const char *kind,const char *ref,int value) {
    logEvent(kind,ref,value);
    if (strcasecmp(ref,dialogue)) return;
    if (!strcmp(kind,"reply")) lastReply=value;
    if (strcmp(kind,"entry")) return;
    assert(*entries==value);
    ++entries;
    assert(world.speaker==speaker && worldGet(speaker) && !(worldGet(speaker)->flags&WF_HIDDEN));
    if (alternate) {
        uint32_t prev=speaker; speaker=alternate; alternate=prev;
    }
    if (!strcmp(dialogue,"att_rep")) {
        assert(!membersInParty(speaker) && area.actors[speaker].always);
        assert(worldDistance(position(speaker),position(byTag("wp_atton_ebo")))<.1f);
    }
}
static void watch(const char *ref,uint32_t actor,const int *nodes) {
    assert(!conversation);
    logEvent=hooks.trace; hooks.trace=record;
    dialogue=ref; speaker=actor; alternate=0; entries=nodes; lastReply=-1;
}
#define scene(ref,actor,...) watch(ref,actor,(const int[]){__VA_ARGS__,-1})
static void done(int reply) {
    hooks.trace=logEvent;
    assert(!conversation && *entries==-1 && lastReply==reply);
}

static void advice(void) {
    fresh("203tel"); stepAt("from_202TEL");
    available(6,"p_kreia"); assert(membersJoin(6));
    // Chodo's droid has arrived at the Ithorian compound. The break-in
    // trigger primes Kreia's local 37; the opening line must consume it.
    worldSetNumber("203TEL_DroidInt_1",4);
    scene("203kreia",W_NPC+6,9,11,13,14,15);
    // The first same-tag volume is a tiny triangle beside the main corridor.
    uint32_t corridor=worldFind("tr_partybreakin",1,W_TRIGGER);
    WorldObject *t=worldGet(corridor);
    assert(t && t->points>=4);
    WorldPoint a=world.vertices[t->polygon+1],b=world.vertices[t->polygon+3];
    world.objects[worldPC()].pos=(WorldPos){(a.x+b.x)/2,(a.y+b.y)/2,a.z,0};
    settle();
    assert(worldLocal(corridor,36,true) && !worldLocal(W_NPC+6,37,true));
    chooseText("Why is that?");
    chooseText("I don't sense he intends to do us harm");
    chooseText("Chodo needs our help");
    done(17);

    // Falt has identified the credentials needed for B-4D4. Take them
    // by force, then trigger the other opening via Chano's actual death.
    worldSetNumber("202TEL_Falt",4);
    useTag("203_Chano");
    chooseText("droid technician credentials");
    chooseText("no concern of yours");
    chooseText("If you don't give me those credentials");
    chooseText("Men have died for less");
    chooseText("Why postpone the inevitable");
    expectStage("czerkamain",30);
    assert(worldNumber("203TEL_Chano")==3 && worldGet(byTag("203_Chano"))->faction==1);
    scene("203kreia",W_NPC+6,0,2,3,8);
    assert(effectsDamage(worldPC(),byTag("203_Chano"),1000,FX_UNIVERSAL,0)>0);
    settle();
    chooseText("We needed his credentials");
    chooseText("report us to the TSF");
    chooseText("Perhaps you're right");
    done(4);
    assert(worldPC()==W_EXILE && membersInParty(W_NPC+6));
    assert(worldGet(byTag("DroidTechCreds"))->owner==W_EXILE);
    // Only the other route (Luxa's debt collection) should update opo_chano.
    expectStage("opo_chano",0);
}

// Neither Telos module calls attoncut. Stage the two local DLG resources
// away from the crash triggers rather than attaching them to a landing.
static void landing(const char *module,int opening) {
    fresh(module); stepAt("wp_transabort");
    available(0,"p_atton"); assert(membersJoin(0));
    scene("attoncut",W_NPC,opening);
    startTalk("Atton","attoncut");
    done(opening);
    assert(!strcmp(world.module,module) && worldPC()==W_EXILE && membersInParty(W_NPC));
}

static void turnBack(const char *trigger,const char *waypoint,int opening) {
    scene("attstop",W_NPC,opening);
    stepAt(trigger);
    done(opening);
    assert(!strcmp(world.module,"301nar") && worldPC()==W_NPC && world.partySize==1);
    assert(worldDistance(position(worldPC()),position(byTag(waypoint)))<.1f);
}

static void soloAtton(int attack) {
    fresh("301nar"); settle();
    // After the Twin Suns, Atton is the player, not simply party leader.
    available(0,"p_atton");
    NcsValue slot={.type='i',.i=0},result={0};
    assert(membersAction(worldPC(),11,&slot,1,&result) && result.i);
    worldSetNumber("300NAR_Bounty_Attack",attack);
}

static void bounty(void) {
    soloAtton(1);
    available(1,"p_baodur"); available(6,"p_kreia"); available(8,"p_t3m4");
    worldSetNumber("301NAR_Mira_Warning",1);
    worldSetNumber("303NAR_Hanharr_Side",1);
    turnBack("tr_prevent306","WP_atton_306",1);
    if (!restored) turnBack("RedEclipseArrival","WP_atton_302",1);
    // Taking the correct exit brings the warning to the crew and hands
    // control back to the Exile at the docks.
    stepAt("301AttonWarn2");
    waitFrames(100); settle();
    assert(!conversation && !strcmp(world.module,"303nar") && worldPC()==W_EXILE);
    assert(worldNumber("300NAR_Bounty_Attack")==2);

    // Isolated influence branch: both editions pass NPC 10 (Hanharr),
    // threshold 0, not Atton. He isn't normally recruited at this point.
    soloAtton(2);
    available(10,"p_hanharr");
    world.influence[10]=0;
    turnBack("tr_prevent306","WP_atton_306",1);
    world.influence[10]=50;
    turnBack("tr_prevent306","WP_atton_306",2);
}

// Vanilla 301NAR includes these cantina templates but no GIT placements.
// Exercise the original trigger in isolation, including its delayed exit jump.
static void eavesdrop(bool stealth) {
    fresh("301nar"); settle();
    WorldPos p=position(worldPC());
    uint32_t trigger=worldSpawn("newgeneric008",W_TRIGGER,p,0,1);
    uint32_t first=worldSpawn("g_blkvulkgang013",W_CREATURE,p,0,1);
    uint32_t second=worldSpawn("n_duros009",W_CREATURE,p,0,1);
    p.x+=3;
    uint32_t exit=worldSpawn("sw_waypoint050",W_WAYPOINT,p,0,1);
    assert(worldGet(trigger) && first==byTag("VoggaThug1") && second==byTag("VoggaThug2"));
    assert(exit==byTag("WP_SNEAK_MOVE"));
    if (stealth) {
        NcsValue args[]={{.type='i',.i=2},{.type='o',.o=worldPC()}},result={0};
        assert(effectsAction(worldPC(),288,args,2,&result));
        assert(effectsHas(worldPC(),FX_INVISIBLE));
    }
    watch("vogthugs",first,stealth ? (const int[]){3,4,5,6,7,-1} : (const int[]){0,1,2,-1});
    alternate=second;
    assert(worldEvent(trigger,WE_ENTER,worldPC()));
    settle();
    done(stealth ? 7 : 2);
    assert(!worldLocal(first,30,true) && !worldLocal(second,30,true));
    assert(worldNumber("301NAR_Know_G0T0")==stealth);
    expectStage("VoggatheHutt",stealth ? 10 : 0);
    assert(worldDistance(position(worldPC()),position(exit))<.1f);
}

static void reports(void) {
    fresh("401dxn"); settle();
    available(0,"p_atton"); available(6,"p_kreia"); assert(membersJoin(6));
    uint32_t first=byTag("tr_att_rep1");
    for (int i=0;i<2;++i) {
        const char *trigger=i ? "tr_att_rep2" : "tr_att_rep1";
        assert(worldFind("Atton",0,W_CREATURE)==W_INVALID && !worldLocal(first,50+i,true));
        watch("att_rep",W_NPC,i ? (const int[]){0,1,2,-1} : (const int[]){3,4,5,-1});
        stepAt(trigger);
        // tr_att_rep queues the call after 1.5s, then a_update_off waits
        // another 1.1s after the final line to remove the projection.
        waitFrames(30); settle();
        done(4);
        assert(worldLocal(byTag(trigger),40,true) && worldLocal(first,50+i,true));
        assert(!area.actors[W_NPC].always && worldFind("Atton",0,W_CREATURE)==W_INVALID);
        assert((world.available&1) && worldPC()==W_EXILE && membersInParty(W_NPC+6));
    }
}

void cases(void) {
    advice();
    landing("231tel",1);
    landing("261tel",2);
    bounty();
    if (!restored) { eavesdrop(false); eavesdrop(true); }
    reports();
}
