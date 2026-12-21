#pragma once
#include "paths.h"

// Follow the same playable encounters from campaign and checkpoint tests.
// Match the PC ReplyList only when its condition offers this choice.
static void answers(const int *ids) {
    while (*ids>=0) {
        unsigned i=0;
        if (conversation) for (;i<talk_count(conversation);++i)
            if (talk_choice(conversation,i)->index==(unsigned)*ids) break;
        choose(i); ++ids;
    }
}
#define reply(...) answers((const int[]){__VA_ARGS__,-1})

static void defeat(const char *tag) {
    // All three warehouse guards share a tag, even after a kill.
    unsigned index=0;
    uint32_t id;
    do {
        id=worldFind(tag,index++,W_CREATURE);
        assert(worldGet(id));
    } while (world.objects[id].flags&WF_DEAD);
    assert(effectsDamage(worldPC(),id,1000,FX_UNIVERSAL,0)>0);
    assert(!worldGet(id) || world.objects[id].flags&WF_DEAD);
    settle();
}
static void clearRoom(void) {
    for (unsigned i=W_FIRST;i<world.count;++i) {
        WorldObject *o=worldGet(i);
        if (o && o->type==W_CREATURE && o->faction==1 && !(o->flags&WF_DEAD))
            assert(effectsDamage(worldPC(),i,1000,FX_UNIVERSAL,0)>0);
    }
    settle();
}

static void (*logEvent)(const char *,const char *,int);
static bool precog,kreia,miraEnd,hanEnd,attonEnd;
static void recordHideout(const char *kind,const char *ref,int value) {
    logEvent(kind,ref,value);
    if (strcmp(kind,"entry") || strcasecmp(world.module,"305nar")) return;
    if (!strcasecmp(ref,"305preco")) precog=true;
    if (!strcasecmp(ref,"305kreia")) kreia=true;
    if (!strcasecmp(ref,"miraend")) miraEnd=true;
    if (!strcasecmp(ref,"hanend")) hanEnd=true;
    if (!strcasecmp(ref,"attenter")) attonEnd=true;
}
static void invitation(bool han) {
    waitFrames(130); settle();
    reply(5,21,25,19);
    assert(worldNumber("300NAR_Visquis_Call") && worldNumber("300NAR_Bounty_Attack")==1);
    assert(worldNumber("301NAR_Goto_Jekk")==1);
    stepAt("301AttonHelp"); reply(19,24);
    assert(!strcasecmp(world.module,"303nar"));
    stepAt(han?"tr_hanharrconv":"tr_miraconv");
    if (han) reply(9,12,16); else reply(25,31,36);
    assert(worldNumber("303NAR_Hanharr_Side")==han);
    assert(!strcasecmp(world.module,"306nar"));
    waitFrames(100); settle();
    assert(worldPC()==W_NPC);
    defeat("TwinSun1"); defeat("TwinSun2");
    waitFrames(180); settle();
    assert(worldNumber("306_DEAD_TWIN_SUNS")==2);
    assert(worldNumber("300NAR_Bounty_Attack")==2);
}

static void jekkJekkTarr(bool han) {
    waitFrames(100); settle();
    if (han) stepAt("tr_303miraatt_conv");
    else reply(68,69,75,78);
    waitFrames(100); settle();
    assert(!strcasecmp(world.module,"304nar") && worldPC()==W_NPC+7);
    assert(worldNumber("G_PER_In_Space_Suit"));
    stepAt("tr_visquisconv"); useTag("Visquis");
    waitFrames(100); settle();
    assert(worldPC()==W_EXILE && worldNumber("304NAR_Visquis_Meet")==2);
    expectStage("LostJedi",40);
    // The Jekk'Jekk Tarr door and the transition beyond share a tag.
    assert(world.objects[byTag("TO_304NAR")].flags&WF_OPEN);
    WorldObject *exit=worldGet(worldFind("TO_304NAR",0,W_TRIGGER));
    assert(exit && exit->points==4);
    WorldPoint a=world.vertices[exit->polygon],b=world.vertices[exit->polygon+2];
    world.objects[worldPC()].pos=(WorldPos){(a.x+b.x)/2,(a.y+b.y)/2,(a.z+b.z)/2,0};
    settle(); stepAt("tr_visquisconv");
    reply(14,17,25);
    assert(world.objects[W_EXILE].spells[270/32]&(1u<<(270%32)));
    clearRoom(); stepAt("tr_visleaveconv"); useTag("TwilekAtt"); reply(11,14);
    useTag("TO_305NAR"); waitFrames(80); settle();
    assert(!strcasecmp(world.module,"305nar") && worldNumber("305NAR_Intro")==1);
    stepAt("305Precog");
    assert(precog==!restored);
}

static void arena(bool han) {
    useTag("HighSecurityDoorInterior");
    reply(han?26:23,han?27:24);
    waitFrames(80); settle();
    assert(worldPC()==W_NPC+(han?10:7));
    defeat(han?"Mira2":"Hanharr2");
    reply(han?9:15);
    defeat("KHoundA1"); defeat("KHoundA2"); defeat("KHoundA3");
    // Loot the beast tender, not one of the other MidCorpse containers.
    uint32_t key=byTag("Beasttenderkeycard");
    uint32_t corpse=world.objects[key].owner;
    world.objects[worldPC()].pos=position(corpse);
    useObject(corpse);
    assert(interaction.kind==REQ_CONTAINER && interaction.actor==corpse);
    assert(membersTransfer(key,worldPC()));
    useTag("DoorRing");
    assert(world.objects[byTag("DoorRing")].flags&WF_OPEN);
    useTag("305term"); reply(1,4);
    waitFrames(100); settle();
    assert(worldPC()==W_EXILE && worldNumber("305NAR_PC_Saved"));
    assert(!(world.objects[byTag("DoorRing")].flags&WF_OPEN));
}

static void rescueParty(void) {
    // In TSLRCM the second crossing creates 305back and the vision leads
    // to Atton and Bao-Dur in the restored version of the landing pad.
    stepAt("305Precog"); waitFrames(100); settle();
    assert(precog && !strcasecmp(world.module,"350nar") && worldPC()==W_NPC);
    reply(5);
    assert(membersInParty(W_NPC+1) && membersInParty(W_NPC+6));
    clearRoom();
    useTag("Duros"); reply(67,12,15);
    expectStage("EbonHawkIDSignature",20);
    useTag("tt32"); reply(43,47,50,52);
    expectStage("DroidRetrieval",10);
    assert(worldNumber("301NAR_ID_Quest")==2 && worldNumber("301NAR_Droid_Quest")==2);

    // tr_305.utt is not placed. The docks approach actually fires
    // pm_remove, which sends Atton back to the waypoint created above.
    stepAt("pm_remove"); waitFrames(80); settle();
    assert(!strcasecmp(world.module,"305nar") && !strcasecmp(world.previous,"350nar"));
    assert(world.objects[byTag("305back")].type==W_WAYPOINT && !membersInParty(W_NPC+6));
}

static void capture(bool han) {
    // On the restored Mira path attenter opens DoorRing on the way back.
    if (!restored || han) useTag("DoorRing");
    assert(worldNumber("305NAR_Visquis_Attack")==1);
    reply(6,18,han?52:54);
    waitFrames(180); settle();
    if (restored && !han) {
        reply(4,6);
        chooseText("We need to find"); // rescue him / her
    }
    waitFrames(100); settle();
    assert(kreia && hanEnd==han && attonEnd==(restored && !han) && miraEnd==(!restored && !han));
    assert(!strcasecmp(world.module,"303nar") && !strcasecmp(world.previous,"305nar"));
    assert(worldPC()==W_NPC && conversation && !strcasecmp(game.dialogue,han?"hanapt":"miraapt"));
    if (!han) reply(43,48,51,54,57,59);
    else if (restored) reply(21,26,34);
    else reply(24,29,37);
    assert(worldPC()==W_NPC+8 && worldNumber("303NAR_T3M4_Solo"));
}

// Keep the real apartment state, party and ship ID quest across both
// warehouse handoffs; no independent warp or scripted conversation start.
static void warehouse(bool han) {
    stepAt("tr_t3m4solo"); expectStage("droid_warehouse",restored?12:10);
    useTag("C7E3"); reply(6,7,9);
    useTag("C6E3"); reply(13,14,15,0,4,5,6,7);
    useTag("C7E3"); reply(0,2); defeat("C7E3"); waitFrames(120);
    expectStage("droid_warehouse",40); reply(9,12);
    useTag("Door_Controls"); reply(86,94,99,118);
    stepAt("tr_t3m4warehouse"); reply(2,3,4,5);
    stepAt("tr_hk50attack"); reply(3,4,5);
    for (int i=0;i<3;++i) { defeat("HK50"); waitFrames(150); }
    stepAt("tr_t3m4exit"); expectStage("droid_warehouse",60);
    assert(worldNumber("303NAR_Got_Codes")==1 && !worldNumber("303NAR_T3M4_Solo"));
    stepAt("tr_post305conv");
    reply(han?(restored?13:16):37);
    expectStage("EbonHawkIDSignature",restored?25:26);
    assert(world.available & world.selectable & (1u<<(han?10:7)));
    if (restored) { stepAt("TO_301NAR"); useTag("Duros"); reply(60); }
    else reply(62);
    reply(52,39,43);
    expectStage("EbonHawkIDSignature",40);
    assert(!strcasecmp(world.module,"351nar"));
    assert(worldNumber("351NAR_Party1")==0 && worldNumber("351NAR_Party2")==8);
    assert(worldNumber("351NAR_Power")==10);
}
static inline void hideout(bool han) {
    logEvent=hooks.trace; hooks.trace=recordHideout;
    precog=kreia=miraEnd=hanEnd=attonEnd=false;
    invitation(han); jekkJekkTarr(han); arena(han);
    if (restored) rescueParty();
    capture(han); warehouse(han);
    hooks.trace=logEvent;
}

static unsigned films;
static bool rescued;
static void recordYacht(const char *kind,const char *ref,int value) {
    logEvent(kind,ref,value);
    if (!strcmp(kind,"entry")) {
        if (!strcasecmp(ref,"miraend2")) miraEnd=true;
        if (!strcasecmp(ref,"hanend")) hanEnd=true;
        if (!strcasecmp(ref,"rescuecs")) rescued=true;
    }
    if (!strcmp(kind,"request") && value==REQ_MOVIE && !strcasecmp(ref,"NarMov07")) ++films;
}
static void rescue(void) {
    useTag("g0t0kevin"); reply(1); // download Shutdown before rescuing the Exile
    for (unsigned i=W_FIRST;i<world.count;++i) {
        WorldObject *o=worldGet(i);
        if (o && !strcasecmp(o->tag,"g0t0turret")) assert(effectsDamage(worldPC(),i,1000,FX_UNIVERSAL,0)>0);
    }
    settle(); assert(worldNumber("351NAR_TurretCount")==6);
    useTag("AudienceDoor"); assert(rescued && worldPC()==W_EXILE);
}
// Several consoles share the same tag; the bridge also changes tag in TSLRCM.
static void console(const char *dlg) {
    for (unsigned i=W_FIRST;i<world.count;++i) {
        WorldObject *o=worldGet(i);
        if (o && !strcasecmp(o->talk,dlg)) {
            world.objects[worldPC()].pos=o->pos;
            useObject(i); return;
        }
    }
    fprintf(stderr,"No owner for %s\n",dlg); abort();
}
static void release(void) {
    console("console03"); reply(1,22);
    chooseText("Switch docking"); chooseText("Return to main"); chooseText("Log out");
    // Unlock power distribution, upload Shutdown, then run it on the bridge.
    console("console01"); reply(1,2,15,7,8,15,14,16,19,0);
    assert(worldNumber("351NAR_Ebon_Released")==1);
}
static inline void escape(bool han) {
    logEvent=hooks.trace; hooks.trace=recordYacht;
    miraEnd=hanEnd=rescued=false; films=0;
    waitFrames(100); settle();
    reply(16,25,31,38,44,49,75,76,73,65);
    rescue();
    stepAt("351_MiraEnd_Dlg");
    assert(!films && !worldNumber("351NAR_Ebon_Released") && !strcasecmp(world.module,"351nar"));
    release();
    assert(!films && !conversation);
    stepAt("351_MiraEnd_Dlg");
    assert(films==1 && worldNumber("351NAR_G0T0_Ship")==1);
    assert(!strcasecmp(world.module,"007ebo"));
    waitFrames(80); settle();
    assert(hanEnd==han && miraEnd==!han);
    if (han) reply(3,6,11);
    assert(conversation && !strcasecmp(game.dialogue,"g0t0"));
    reply(195,200);
    assert(world.available & world.selectable & (1u<<3));
    reply(209);
    assert(films==1 && !strcasecmp(world.module,"303nar") && !strcasecmp(world.previous,"007ebo"));
    assert(conversation && !strcasecmp(game.dialogue,"zezkaiel"));
    reply(6,65,69,75,88,92);
    expectStage("LostJedi",45);
    // TSLRCM adds the global setter to Zez's post-training entry 144.
    if (restored) assert(worldNumber("300NAR_ZezKaiEll")==1);
    assert(!conversation && !world.inDialog && worldPC()==W_EXILE);
    hooks.trace=logEvent;
}
