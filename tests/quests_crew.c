#include "paths.h"

static WorldHooks original;
static const char *module,*scene;
static int first,last;
static unsigned films;
static uint64_t entries;

static void record(const char *kind,const char *ref,int value) {
    original.trace(kind,ref,value);
    if (strcasecmp(world.module,module)) return;
    if (!strcmp(kind,"entry") && !strcasecmp(ref,scene)) {
        if (first<0) first=value;
        last=value;
        assert((unsigned)value<64);
        entries|=UINT64_C(1)<<value;
    }
    if (!strcmp(kind,"request") && value==REQ_MOVIE && !strcasecmp(ref,"NarMov07")) ++films;
}

static void watch(const char *areaName,const char *dlg) {
    module=areaName; scene=dlg; first=last=-1; films=0; entries=0;
    if (hooks.trace!=record) { original=hooks; hooks.trace=record; }
}

static void recruit(int slot,const char *ref) {
    NcsValue args[]={{.type='i',.i=slot},{.type='s',.s=ref}},result={0};
    assert(membersAction(worldPC(),697,args,2,&result) && result.i);
}

static void returnToHawk(void) {
    warp("003ebo",NULL); waitFrames(100); settle();
    assert(!conversation && !world.inDialog && worldPC()==W_EXILE);
    assert(!worldNumber("003_cutscene_mode"));
    assert(!strcasecmp(world.module,"003ebo") && byTag("Kreia")==W_NPC+6);
}

static void atton(bool betrayal) {
    fresh("301nar"); settle();
    recruit(0,"p_atton"); recruit(6,"p_kreia");
    world.objects[W_EXILE].gender=betrayal;
    worldSetBoolean("000_PLAYER_GENDER",!betrayal);
    if (betrayal) {
        recruit(11,"p_disciple");
        worldSetNumber("003EBO_Disciple_Atton",3);
        world.influence[11]=90; world.influence[0]=30;
    } else {
        worldSetNumber("003EBO_Atton_End",1);
        world.influence[0]=80;
    }
    watch("003ebo","attkreia"); returnToHawk();
    assert(byTag("Atton")==W_NPC);
    if (betrayal) {
        assert(first==32 && last==40 && worldNumber("CUT_ATTON_KREIA_GIVE"));
        assert(worldNumber("003EBO_Disciple_Atton")==4);
        // a_next_scene immediately plays Kreia's first Disciple confrontation.
        assert(worldNumber("CUT_KREIA_DISC_1") && worldNumber("003EBO_Kreia_Disciple")==1);
    } else {
        assert(first==6 && last==31 && worldNumber("CUT_ATTON_KREIA_OFF"));
        assert((entries&(1u<<16)) && worldNumber("003EBO_Atton_End")==2);
    }
}

static void handmaiden(void) {
    fresh("301nar"); settle();
    recruit(4,"p_handmaiden"); recruit(6,"p_kreia"); recruit(9,"p_visas");
    worldSetBoolean("CUT_KREIA_MAID_1",true);
    worldSetNumber("003EBO_Visas_Hand",2);
    world.influence[9]=90; world.influence[4]=40;
    watch("003ebo","krehand2"); returnToHawk();
    assert(first==1 && last==8 && byTag("Handmaiden")==W_NPC+4);
    assert(worldNumber("CUT_KREIA_MAID_2") && worldNumber("003EBO_Visas_Hand")==3);
}

static void board(bool attonPresent) {
    fresh("301nar"); settle();
    // After the rescue the Exile leads the two companions who boarded.
    int escort=attonPresent ? 0 : 8;
    recruit(escort,attonPresent ? "p_atton" : "p_t3m4"); recruit(7,"p_mira");
    worldSetNumber("351NAR_Party1",escort); worldSetNumber("351NAR_Party2",7);
    assert(membersJoin(7) && membersJoin(escort));
    warp("351nar","wp_pc_rescue"); settle();
    assert(!conversation && worldPC()==W_EXILE && byTag("Mira")==W_NPC+7);
    assert(byTag(attonPresent ? "Atton" : "T3M4")==W_NPC+(unsigned)escort);
}

static void yacht(void) {
    board(true);
    // c_npc_inprty checks distance as well as party membership.
    world.objects[W_NPC].pos=position(byTag("351_Hub_Dlg"));
    watch("351nar","351hub"); stepAt("351_Hub_Dlg");
    assert(first==13 && conversation && !strcasecmp(game.dialogue,scene));
    chooseText("I'm not sure");
    assert(last==3 && !conversation && worldLocal(byTag("351_Hub_Dlg"),30,true));
    // After the power shutdown, k_bhspawn arms the encounter on entry.
    // The sisters must spawn on that crossing, not on a second visit.
    worldSetNumber("351NAR_Bounty_Board",1);
    assert(!worldGet(worldFind("TwinSun2",0,W_CREATURE)));
    watch("351nar","twinsun1"); stepAt("TwinSun");
    assert(worldLocal(byTag("TwinSun"),30,true));
    world.objects[W_NPC].pos=position(byTag("TwinSun2"));
    stepAt("TwinSun2"); waitFrames(140); settle();
    assert(first==1 && last==5 && !conversation);
    assert(!!(entries&(1u<<11))==restored);
    assert(world.objects[byTag("TwinSun1")].flags&WF_HOSTILE);
    assert(world.objects[byTag("TwinSun2")].flags&WF_HOSTILE);
}

// Both modules retain an earlier Mira ending. The yacht exit now loads
// 007EBO, whose entry script selects miraend2 rather than either copy.
static void mira(bool hawk) {
    if (hawk) {
        fresh("007ebo"); waitFrames(100); settle();
        recruit(0,"p_atton"); recruit(7,"p_mira");
        assert(membersJoin(7) && membersJoin(0));
    } else board(false);
    watch(hawk ? "007ebo" : "351nar","miraend");
    startTalk("Mira",scene);
    assert(first==1 && worldNumber("351NAR_G0T0_Ship")==1);
    if (!hawk) {
        chooseText("How serious can that be");
        chooseText("But Zez-Kai Ell wasn't aboard");
    }
    assert(last==9 && !!(entries&(1u<<2))==hawk);
    chooseText("Take me there");
    if (hawk) {
        assert(last==13 && conversation && !strcasecmp(game.dialogue,"g0t0"));
        chooseText("Why would I want this droid");
        chooseText("I accept your gift");
        assert(world.available & world.selectable & (1u<<3));
        chooseText("Thanks for the droid");
    } else assert(last==11 && films==1);
    assert(!strcasecmp(world.module,"303nar") && !strcasecmp(world.previous,module));
    assert(conversation && !strcasecmp(game.dialogue,"zezkaiel"));
    chooseText("I have questions I want answered");
    chooseText("Where are all the Jedi");
    chooseText("That is all I wished to know");
    chooseText("So you blamed them");
    chooseText("I urge you to reconsider");
    chooseText("Is there anything you can teach me");
    expectStage("LostJedi",45);
    assert(!conversation && !world.inDialog && worldNumber("000_Jedi_Found")==1);
}

static void trainMira(bool dark) {
    fresh("301nar"); settle();
    recruit(6,"p_kreia"); recruit(7,"p_mira");
    if (!dark) {
        assert(membersJoin(6));
        // c_con_kreiapm needs Kreia within ten metres, not just selected.
        world.objects[W_NPC+6].pos=position(byTag("301KreiaTouch"));
    }
    watch("301nar","kreiatch");
    int bonus=world.objects[W_EXILE].member.bonusFP;
    stepAt("301KreiaTouch");
    assert(first==(dark ? 0 : 1));
    chooseText("feel this background noise");
    chooseText("The currents are moving");
    chooseText("anger and desperation");
    chooseText("how long can I feel");
    assert(!conversation && worldNumber("301NAR_Kreia_Teach")==1);
    assert(world.objects[W_EXILE].member.bonusFP==bonus+6);

    // Mira has to tell the Exile about feeling cooped up aboard the Hawk.
    returnToHawk();
    world.influence[7]=95;
    useTag("Mira"); chooseText("There were some questions");
    chooseText("You seem restless"); chooseText("Too quiet");
    chooseText("Nothing, never mind");
    assert(!conversation && worldNumber("000_Mira_Cooped")==1);
    assert(membersJoin(7));
    warp("301nar",NULL); settle();
    useTag("Mira"); chooseText("There were some questions");
    chooseText("more comfortable here"); chooseText("Why?");
    chooseText("Kreia showed me"); chooseText("I could try to show you");
    assert(worldNumber("000_Mira_Jedi")==1);
    chooseText("Nothing, never mind");
    assert(!conversation);
    world.objects[W_EXILE].alignment=dark ? 5 : 95;
    watch("301nar","miratch");
    world.objects[W_NPC+7].pos=position(byTag("301KreiaTouch"));
    stepAt("301KreiaTouch");
    assert(first==0 && worldNumber("301NAR_Kreia_Teach")==2);
    chooseText("Close your eyes"); chooseText("Feel the currents");
    chooseText("This is the Force"); chooseText("Awaken, Mira");
    if (dark) {
        chooseText("Don't shut it out");
        chooseText("you have no choice");
    } else chooseText("I can train you");
    assert(worldNumber("000_Mira_Jedi")==(dark ? 4 : 2));
    chooseText(dark ? "let your training begin" : "One can live");
    chooseText(dark ? "Dark Jedi Sentinel" : "a Jedi Sentinel");
    assert(!conversation && world.objects[W_NPC+7].classes[1]==5);
}

static void meditation(bool dark,bool decline) {
    fresh("851nih"); settle();
    if (!(world.available&(1u<<9))) recruit(9,"p_visas");
    if (!worldGet(worldFind("VisasMarr",0,W_CREATURE))) assert(membersJoin(9));
    world.objects[byTag("VisasMarr")].alignment=dark ? 5 : 95;
    watch("851nih","851medit");
    stepAt("tr_visas_med");
    chooseText("Is there anything you need");
    chooseText(decline ? "Let it stay forgotten" : "Do whatever you feel");
    waitFrames(450); settle();
    assert(!conversation && !world.inDialog);
    if (decline) assert(first<0);
    else assert(first==0 && last==(dark ? 11 : 19));
}

static void mineFlythrough(void) {
    // The UTT and scene ship with both editions, but neither GIT places it.
    fresh("102per"); settle();
    watch("102per","102flythru");
    uint32_t trigger=worldSpawn("newgeneric021",W_TRIGGER,position(worldPC()),0,1);
    assert(worldGet(trigger) && worldEvent(trigger,WE_ENTER,worldPC()));
    settle();
    assert(first==0 && last==0 && !conversation && worldLocal(trigger,30,true));
    watch("102per","102flythru");
    assert(worldEvent(trigger,WE_ENTER,worldPC()));
    settle();
    assert(first<0 && !conversation);
}

void cases(void) {
    atton(false); atton(true); handmaiden();
    yacht(); mira(false); mira(true);
    mineFlythrough();
    meditation(false,false); meditation(true,false); meditation(false,true);
    trainMira(false); trainMira(true);
}
