#include "paths.h"

static void (*record)(const char *,const char *,int);
static const char *dialogue;
static int opening,lines;
static uint32_t squad[3];

static void observe(const char *kind,const char *ref,int index) {
    record(kind,ref,index);
    if (strcmp(kind,"entry") || strcasecmp(ref,dialogue)) return;
    assert(game.scriptObject==squad[0] && lines<3);
    // The alternate diagnostic at 9 rejoins 0's exchange with HK502.
    int branch=opening==9 ? 0 : opening;
    assert(index==(lines ? branch+lines : opening));
    assert(world.speaker==squad[lines==2 && branch!=6 ? 0 : lines]);
    assert(world.listener==(index==1 || index==2 ? squad[index-1] : worldPC()));
    ++lines;
}

static void ambush(const char *trigger,const char *ref,int entry,int encounters,bool hk) {
    assert(!conversation && worldPC()==W_EXILE && membersInParty(W_NPC+5)==hk);
    assert(worldNumber("000_HK_50_Encounter")==encounters);
    bool tracking=worldNumber("000_HK47_Sensor")>=1;
    squad[0]=byTag("HK501"); squad[1]=byTag("HK502"); squad[2]=byTag("HK503");
    assert(!strcasecmp(world.objects[squad[0]].talk,ref));
    for (unsigned i=0;i<COUNT(squad);++i) assert(!(world.objects[squad[i]].flags&(WF_HOSTILE|WF_DEAD)));
    dialogue=ref; opening=entry; lines=0;
    record=hooks.trace; hooks.trace=observe;
    stepAt(trigger);
    hooks.trace=record;
    assert(lines==3 && !conversation && !worldGet(worldFind(trigger,0,W_TRIGGER)));
    engageSquad();
    assert(world.combat && world.unescapable && !membersInParty(W_NPC+5));
    assert(worldNumber("000_HK_50_Encounter")==encounters);
    expectStage("hkfactory",tracking ? (encounters<3 ? 20+10*encounters : 40) : 0);
    int signals=encounters;
    for (unsigned i=0;i<COUNT(squad);++i) assert(world.objects[squad[i]].flags&WF_HOSTILE);
    for (unsigned i=0;i<COUNT(squad);++i) {
        // Exercise both death scripts as the final kill. Leave a full
        // heartbeat between casualties: the survivors check their dead allies.
        uint32_t id=squad[hk ? i : 2-i];
        assert(effectsDamage(worldPC(),id,10000,FX_UNIVERSAL,0)>0);
        if (i<2) waitFrames(130);
        assert(!worldGet(id) || world.objects[id].flags&WF_DEAD);
        if (tracking && id==squad[0]) ++signals;
        assert(worldNumber("000_HK_50_Encounter")==signals);
        assert(world.unescapable==(i<2));
    }
    settle();
    assert(!conversation && membersInParty(W_NPC+5)==hk);
    assert(worldNumber("000_HK_Torture")==(signals>=3));
}

static void docks(void) {
    worldSetBoolean("201_FIRST_ENTER",true);
    warp("201tel","from_202TEL"); settle();
}

static void quiet(const char *trigger) {
    stepAt(trigger);
    assert(!conversation && worldGet(worldFind(trigger,0,W_TRIGGER)));
    assert(!worldGet(worldFind("HK501",0,W_CREATURE)));
}

static void beforeMilestones(void) {
    // Before the yacht, the escape from Iziz and the defense of Khoonda
    // these same crossings must not stage (or consume) an ambush.
    fresh("003ebo"); settle();
    worldSetBoolean("301_FIRST_ENTER",true);
    warp("301nar",NULL); settle(); quiet("tr_hk_atk1");
    stepAt("TO_303NAR"); assert(!strcasecmp(world.module,"303nar"));
    quiet("tr_hk_atk");
    worldSetBoolean("501_FIRST_ENTER",true);
    warp("501ond","From_502OND"); settle(); quiet("tr_hk_end");
    worldSetBoolean("601_FIRST_ENTER",true);
    warp("601dan","From_602DAN"); settle(); quiet("tr_hk_atk");
}

static void parts(void) {
    // No ambush on the way out of Citadel Station. On returning without
    // a sensor the squad supplies a repair part, not a factory signal.
    fresh("003ebo"); settle(); docks(); quiet("tr_hk_atk");
    assert(!worldNumber("201TEL_HK50_spawn"));
    warp("003ebo",NULL); settle();
    worldSetNumber("262TEL_Escape_Telos",1); docks();
    assert(worldNumber("201TEL_HK50_spawn")==1);
    ambush("tr_hk_atk","201hk50",6,0,false);
    assert(worldNumber("000_HK_Part")==1);
    uint32_t part=byTag("hkpart02");
    assert(membersTransfer(part,worldPC()) && world.objects[part].owner==worldPC());
}

static void iziz(int encounters,bool hk) {
    worldSetBoolean("501_FIRST_ENTER",true);
    worldSetNumber("502OND_End_First",2);
    warp("501ond","From_502OND"); settle();
    expectStage("escape_merchant",90);
    assert(membersInParty(W_NPC+2) && worldNumber("501OND_HK50_spawn")==1);
    ambush("tr_hk_end","hk501",hk ? 9 : 3,encounters,hk);
}

static void khoonda(int encounters,bool hk) {
    worldSetBoolean("601_FIRST_ENTER",true);
    worldSetNumber("602DAN_End",1);
    warp("601dan","From_602DAN"); settle();
    assert(worldNumber("601DAN_HK50_Spawn")==1);
    ambush("tr_hk_atk","601hk50",hk ? 0 : 3,encounters,hk);
}

static void available(int npc,const char *ref) {
    NcsValue args[]={{.type='i',.i=npc},{.type='s',.s=ref}},out={.type='i'};
    assert(engineAction(NULL,worldPC(),697,args,2,&out) && out.i);
}

static void hunt(bool hk) {
    fresh("003ebo"); settle();
    available(5,"p_hk47"); assert(membersJoin(5));
    useTag("HK47"); chooseText("questions"); chooseText("not an interrogation"); chooseText("Enough with");
    chooseText("Sith hunting"); chooseText("striking from"); chooseText("say that again");
    chooseText("sonic imprint"); chooseText("here you go"); chooseText("shortly before");
    chooseText("destroy it"); chooseText("never mind");
    expectStage("hkfactory",10); assert(worldNumber("000_HK47_Sensor")==2);
    if (!hk) assert(membersLeave(5));
    worldSetNumber("262TEL_Escape_Telos",1); docks();
    assert(worldNumber("201TEL_HK50_spawn")==1);
    ambush("tr_hk_atk","201hk50",hk ? 0 : 6,0,hk);

    // Both Nar Shaddaa squads replace bounty hunters after Goto's yacht.
    worldSetBoolean("301_FIRST_ENTER",true);
    worldSetNumber("351NAR_G0T0_Ship",1);
    worldSetNumber("351NAR_Ebon_Released",1);
    warp("303nar","FROM_305NAR"); settle();
    assert(conversation && !strcasecmp(game.dialogue,"zezkaiel"));
    chooseText("questions I want answered"); chooseText("Where are all the Jedi");
    chooseText("all I wished to know"); chooseText("you blamed them");
    chooseText("urge you to reconsider"); chooseText("anything you can teach");
    expectStage("LostJedi",45);
    assert(worldNumber("303NAR_HK_Spawn")==1);
    ambush("tr_hk_atk","303hk50",hk ? 0 : 6,1,hk);
    stepAt("TO_301NAR");
    assert(!strcasecmp(world.module,"301nar") && worldNumber("301NAR_HK_Spawn")==1);
    ambush("tr_hk_atk1","301hk50",hk ? 0 : 6,2,hk);

    // The fourth squad has distinct openings at exactly three signals.
    if (hk) { iziz(3,true); khoonda(4,true); }
    else { khoonda(3,false); iziz(4,false); }

    // Extra battles must not lose the interrogation queued by the third.
    available(0,"p_atton");
    warp("003ebo",NULL); waitFrames(200); settle();
    expectStage("hkfactory",90);
    assert(!conversation && worldNumber("000_HK_Torture")==2 && worldNumber("262TEL_HK_Factory")==1);
}

void cases(void) {
    if (!restored) return;
    beforeMilestones(); parts(); hunt(true); hunt(false);
}
