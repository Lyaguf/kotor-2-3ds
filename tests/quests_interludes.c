#include "paths.h"

// Observe the original automatic replies; settle() must never have to choose
// anything for the Exile during any of these three cutaways.
static WorldHooks original;
static unsigned citadel, hand, disciple;
static float started, slain;
static bool doors, handCheck, discipleCheck, resumed;
static bool attonPlan, skipFallen;

static void record(const char *kind,const char *ref,int value) {
    original.trace(kind,ref,value);
    if (!strcmp(kind,"script")) {
        if (!strcasecmp(ref,"tr_handvisas")) handCheck=true;
        if (!strcasecmp(ref,"tr_attondisciple")) discipleCheck=true;
        if (hand==1 && !strcasecmp(ref,"delayed") && value==W_NPC+9 &&
            world.clock-started>=3.19f && world.clock-started<3.3f) resumed=true;
        return;
    }
    bool entry=!strcmp(kind,"entry");
    if (!entry && strcmp(kind,"reply")) return;
    if (!strcasecmp(ref,"902boss") && entry && !value) {
        assert(world.clock-slain>=3.99f && world.clock-slain<4.2f);
        doors=true;
    }
    if (entry && !strcasecmp(ref,"907krepart")) {
        assert(!strcmp(world.module,"907mal"));
        if (value==3) {
            assert(world.speaker==W_NPC);
            attonPlan=true;
        }
        // Visas and Handmaiden died in 908MAL. No Disciple on this route.
        // The first eligible link after Atton is the silent party-plan cue.
        if (attonPlan && !skipFallen && value!=3) {
            assert(value==37);
            skipFallen=true;
        }
        assert(value!=4 && value!=7 && value!=8 && value!=6 && value!=5);
    }
    if (!strcasecmp(ref,"225attkreia")) {
        assert(!strcmp(world.module,"225tel") && worldPC()==W_EXILE);
        if (entry) {
            assert(value==(int)citadel);
            ++citadel;
            assert(world.speaker==((value==1 || value==4) ? W_NPC : byTag("Kreia")));
            started=world.clock;
        } else if (value==0 || value==1 || value==5) {
            // Kreia's opening, Atton's answer and the final fade cannot be skipped.
            assert(world.clock-started>1.0f);
        }
    } else if (!strcasecmp(ref,"903hand")) {
        assert(!strcmp(world.module,"908mal") && worldPC()==W_EXILE);
        if (entry) {
            assert(value==(int)hand);
            ++hand;
            if (!value) {
                assert(byTag("VisasMarr")==W_NPC+9 && byTag("Handmaiden")==W_NPC+4);
                started=world.clock;
            }
            if (value==1) {
                // The 3.2s resume is queued behind Visas's walk from the 2s cue.
                assert(resumed && world.clock-started>=3.19f);
                assert(worldDistance(position(W_NPC+9),(WorldPos){-.125f,77.126f,3,0})<.1f);
            }
            if (value==8) started=world.clock;
        } else if (value==8) {
            assert(world.clock-started>=3.49f && world.clock-started<3.65f);
            assert(worldNumber("000_Handmaiden_Dead")==1 && !worldNumber("000_Visas_Dead"));
        }
    } else if (!strcasecmp(ref,"903atton")) {
        assert(!strcmp(world.module,"909mal") && worldPC()==W_EXILE);
        if (entry) {
            assert(value==(int)disciple);
            ++disciple;
            if (!value) assert(byTag("Disciple")==W_NPC+11 && byTag("Atton")==W_NPC);
            if (value==14) started=world.clock;
        } else if (value==14) assert(world.clock-started>=4.99f && world.clock-started<5.1f);
    }
}

static void recruit(int slot,const char *ref) {
    NcsValue args[]={{.type='i',.i=slot},{.type='s',.s=ref}},result={0};
    assert(membersAction(worldPC(),697,args,2,&result) && result.i);
}

static void openGates(bool skip) {
    // The boss's death event starts 902boss after 4s. Skipping the
    // second 4s shot must not strand the exit's pending unlock and open.
    for (unsigned i=0;i<84 && !conversation;++i) waitFrames(1);
    assert(doors && conversation && !strcasecmp(game.dialogue,"902boss"));
    if (skip) { settle(); return; }
    for (unsigned i=0;i<160;++i) {
        assert(talk_current(conversation)->index==i/80);
        worldTick(.05f); cinemaTick(.05f);
        TalkState state=directorAdvance(50,false,-1);
        assert(state==(i==159 ? TALK_DONE : TALK_PLAYING));
    }
    directorClose();
    settle();
}

static void mira(void) {
    // Mira's first encounter on the surface precedes her duel in the depths.
    // She blocks SealDoors while leading; after 902mira she remains recruited
    // but no longer present, which is what tr_handvisas actually checks.
    recruit(7,"p_mira");
    stepAt("tr_mira_han");
    waitFrames(20); settle();
    stepAt("TO_902MAL");
    assert(!strcmp(world.module,"902mal") && worldPC()==W_NPC+7);
    assert(!worldLocal(byTag("SealDoors"),30,true));
    assert(effectsDamage(worldPC(),byTag("Hanharr2"),10000,FX_UNIVERSAL,0)>0);
    settle();
    chooseText("Prepare to die");
    waitFrames(90); settle();
    assert((world.available&(1u<<7)) && worldFind("Mira",0,W_CREATURE)==W_INVALID);
    assert(worldLocal(W_AREA,30,true) && !worldNumber("000_Mira_Dead"));
}

static void checkpoint(const char *module,bool female) {
    fresh(module);
    world.objects[W_EXILE].gender=female;
    worldSetBoolean("000_PLAYER_GENDER",!female);
    recruit(0,"p_atton");
    if (female) recruit(11,"p_disciple");
    else recruit(4,"p_handmaiden");
    citadel=hand=disciple=0;
    doors=handCheck=discipleCheck=resumed=false;
    attonPlan=skipFallen=false;
    original=hooks; hooks.trace=record;
    settle();
}

static void ravager(int rivalry) {
    checkpoint("851nih",true);
    // The third Disciple argument leaves 3; attkreia on the Hawk sets 4.
    worldSetNumber("003EBO_Disciple_Atton",rivalry);
    expectStage("DefeatDarthNihilus",10);
    stepAt("TO_852NIH");
    bool seen=restored && rivalry==4;
    assert(citadel==(seen ? 6u : 0u));
    assert(!strcmp(world.module,"852nih") && !strcmp(world.previous,seen ? "225tel" : "851nih"));
    assert(!conversation && !worldFrozen() && worldPC()==W_EXILE);
    assert(world.partySize==3 && byTag("Mand")==W_NPC+2 && byTag("VisasMarr")==W_NPC+9);
    assert(worldLocal(W_AREA,35,true)==seen && worldNumber("003EBO_Disciple_Atton")==rivalry);
    assert(worldDistance(position(worldPC()),position(byTag("FROM_851NIH")))<.01f);
    stepAt("852nih");
    assert(conversation && !strcasecmp(game.dialogue,"852nih") && talk_state(conversation)==TALK_CHOICES);
    chooseText("Your path");
    assert(conversation && talk_state(conversation)==TALK_CHOICES);
}

enum Route { SISTERS, WITH_MIRA, SACRIFICE, NO_RIVALRY, BROTHERS, ARGUMENT };
static void malachor(enum Route route,bool skip) {
    bool female=route==BROTHERS || route==ARGUMENT;
    checkpoint("901mal",female);
    // a_kreatris sets 5 (not dead yet) on the jealous Handmaiden route.
    bool jealous=route==SISTERS || route==WITH_MIRA;
    int jealousy=jealous || route==SACRIFICE ? 5 : 0;
    int rivalry=female ? (route==BROTHERS ? 4 : 3) : 0;
    worldSetNumber("000_Handmaiden_Dead",jealousy);
    worldSetNumber("003EBO_Disciple_Atton",rivalry);
    if (route==SACRIFICE) {
        worldSetNumber("852NIH_VisasSacrifice",1);
        worldSetNumber("000_Visas_Dead",1);
    } else recruit(9,"p_visas");
    // On the return to the surface k_901mal_enter promotes Bao-Dur's
    // Remote to his party slot and transfers player control.
    recruit(1,"p_baodur");
    NcsValue args[]={{.type='i',.i=0},{.type='s',.s="p_remote"}},result={0};
    assert(membersAction(worldPC(),836,args,2,&result) && result.i);
    args[1]=(NcsValue){.type='i',.i=1};
    assert(membersAction(worldPC(),838,args,2,&result) && result.i);
    if (route==WITH_MIRA) mira();
    else stepAt("TO_902MAL");
    assert(!strcmp(world.module,"902mal") && !conversation && worldPC()==W_EXILE);
    stepAt("SealDoors");
    assert(!doors && !conversation && (world.objects[byTag("Portcullis2")].flags&WF_LOCKED));
    WorldPos arena=position(worldPC());
    slain=world.clock;
    assert(effectsDamage(worldPC(),byTag("StormBeastGBoss"),10000,FX_UNIVERSAL,0)>0);
    // Silent death and attack signals must not appear on the lower screen.
    assert(!strstr(worldNotice(),"GEN_"));
    openGates(skip);
    assert(handCheck==restored && discipleCheck==restored);
    bool sisters=restored && jealous, brothers=restored && route==BROTHERS;
    assert(hand==(sisters ? 9u : 0u) && disciple==(brothers ? 15u : 0u));
    assert(!strcmp(world.module,"902mal") && worldPC()==W_EXILE && !conversation && !worldFrozen());
    assert(!strcmp(world.previous,sisters ? "908mal" : brothers ? "909mal" : "901mal"));
    assert(worldLocal(byTag("SealDoors"),30,true));
    assert((world.objects[byTag("Portcullis2")].flags&(WF_OPEN|WF_LOCKED))==WF_OPEN);
    assert((world.objects[byTag("Portcullis1")].flags&(WF_OPEN|WF_LOCKED))==WF_OPEN);
    if (sisters || brothers) {
        assert(worldDistance(position(byTag("K_LAST_LOCATION")),arena)<.01f);
        assert(worldDistance(position(worldPC()),arena)<.01f);
    } else assert(worldFind("K_LAST_LOCATION",0,W_WAYPOINT)==W_INVALID);
    assert(worldNumber("000_Handmaiden_Dead")== (sisters ? 1 : jealousy));
    assert(worldNumber("000_Visas_Dead")== (sisters || route==SACRIFICE));
    assert(worldNumber("003EBO_Disciple_Atton")==rivalry && !worldNumber("903_Atton_Sion"));
    assert(!!(world.available&(1u<<9))==(!sisters && route!=SACRIFICE));
    assert(!!(world.available&(1u<<4))==(!female && !sisters));
    assert(!!(world.available&(1u<<11))==(female && !brothers));
    assert(!!(world.available&1u)==!brothers);
    stepAt("tr_london_bridge");
    if (route==WITH_MIRA) {
        // The surviving Mira also adds the party's confrontation on 907MAL.
        waitFrames(60); settle();
        assert(attonPlan && skipFallen && !strcmp(world.previous,"907mal"));
    }
    expectStage("MassShadowGenerator",10);
    assert(!strcmp(world.module,"901mal") && worldNumber("901MAL_REMOTE")==1);
    assert(worldPC()==W_NPC+1 && !strcasecmp(world.objects[worldPC()].tag,"Remote"));
}

void cases(void) {
    ravager(4);
    if (restored) {
        ravager(3);
        malachor(WITH_MIRA,false);
        malachor(SISTERS,false);
        malachor(SISTERS,true);
        malachor(SACRIFICE,true);
        malachor(ARGUMENT,true);
        malachor(BROTHERS,true);
    }
    malachor(BROTHERS,false);
    malachor(NO_RIVALRY,true);
}
