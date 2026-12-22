#include "paths.h"

// ReplyList indices in the PC dialogue, not offsets in the filtered menu.
// A branch is only playable if the director actually offers its reply.
static int offered(unsigned reply) {
    if (conversation) for (unsigned i=0;i<talk_count(conversation);++i)
        if (talk_choice(conversation,i)->index==reply) return (int)i;
    inspectScene(); fprintf(stderr,"Missing ReplyList[%u]\n",reply); abort();
}
static void answers(const int *ids) {
    while (*ids>=0) choose(offered(*ids++));
}
#define reply(...) answers((const int[]){__VA_ARGS__,-1})
static void done(void) {
    if (conversation) inspectScene();
    assert(!conversation && !world.inDialog);
}
static void visit(const char *module) { fresh(module); settle(); done(); }
static void travel(const char *module) { done(); warp(module,""); settle(); done(); }
static void defeat(const char *tag) {
    uint32_t id=byTag(tag);
    assert(effectsDamage(worldPC(),id,1000,FX_UNIVERSAL,0)>0);
    assert(!worldGet(id) || world.objects[id].flags&WF_DEAD);
    settle();
}
static void companion(int npc,const char *ref) {
    // AddAvailableNPCByTemplate, then use the regular party selector.
    NcsValue a[]={{.type='i',.i=npc},{.type='s',.s=ref}},out={.type='i'};
    assert(engineAction(NULL,worldPC(),697,a,2,&out) && out.i && membersJoin(npc));
}
static void item(const char *ref) {
    assert(worldGet(worldSpawn(ref,W_ITEM,position(worldPC()),worldPC(),1)));
}
static bool carrying(const char *ref) {
    for (unsigned i=W_FIRST;i<world.count;++i) {
        WorldObject *o=worldGet(i);
        if (o && o->type==W_ITEM && o->owner==worldPC() && !strcasecmp(o->ref,ref)) return true;
    }
    return false;
}
static void skill(int id,int rank) { world.objects[worldPC()].skills[id]=rank; }
static int alignment(void) { return world.objects[W_EXILE].alignment; }

// Several pylons and Gand have duplicate tags. Interact with the placed
// object owning the desired dialogue rather than starting it by script.
static void useDialogueOwner(const char *ref) {
    for (unsigned i=W_FIRST;i<world.count;++i) {
        WorldObject *o=worldGet(i);
        if (o && !strcasecmp(o->talk,ref)) {
            world.objects[worldPC()].pos=o->pos;
            worldUse(i); settle(); return;
        }
    }
    fprintf(stderr,"No owner for %s\n",ref); abort();
}

// hh_adanafix can advance the journal again inside the same director step.
static void (*record)(const char *,const char *,int);
static bool freed;
static void adanaTrace(const char *kind,const char *name,int value) {
    record(kind,name,value);
    if (!strcmp(kind,"journal") && !strcasecmp(name,"30001") && value==5) {
        expectStage("30001",5); freed=true;
    }
}
static void soldToTheHutts(void) {
    visit("302nar"); useTag("Adana"); reply(6,10);
    freed=false; record=hooks.trace; hooks.trace=adanaTrace;
    reply(19); hooks.trace=record; assert(freed); done(); expectStage("30001",21);
    defeat("Overseer"); expectStage("30001",30); done();
    assert(worldNumber("302NAR_Saquesh")==2);

    // Identify her mother by awareness, then take out the Overseer.
    visit("302nar"); skill(3,20); useTag("Adana"); reply(6,10,22); expectStage("30001",4);
    useTag("Nadaa"); reply(27); expectStage("30001",6); reply(30,19,20); expectStage("30001",11);
    defeat("Overseer"); expectStage("30001",20);
    useTag("Adana"); reply(18); expectStage("30001",30); done();

    // Finding the cell after accepting the rescue changes the death script.
    visit("302nar"); useTag("Nadaa"); reply(25,19,20); expectStage("30001",11);
    useTag("Adana"); reply(6,10,22); expectStage("30001",22);
    defeat("Overseer"); expectStage("30001",23);
    useTag("Adana"); reply(18); expectStage("30001",30); done();

    visit("302nar"); world.credits=800;
    useTag("Nadaa"); reply(25,19,24); expectStage("30001",10);
    useTag("Overseer");
    if (restored) reply(12,33,44,46,47); else reply(12,34,45,47,48);
    expectStage("30001",31); assert(!world.credits && alignment()>50); done();

    visit("302nar"); skill(4,20); useTag("Nadaa"); reply(25,13,14);
    expectStage("30001",32); assert(alignment()<50); done();

    visit("302nar"); useTag("Overseer"); reply(12,restored?26:27,restored?31:32,10);
    expectStage("30001",7); useTag("Nadaa"); reply(7,10); expectStage("30001",8);
    useTag("Overseer"); reply(8,10); expectStage("30001",9); done();
}

static void refugeeQuad(void) {
    visit("302nar"); useTag("Hussef"); reply(27,0); expectStage("30004",10);
}
static void accessSerroco(void) {
    skill(4,20); useTag("SerrocoThug1"); reply(4,5); expectStage("30003",10);
    useTag("SerrocoLeader");
}
static void dissuadeSerroco(void) {
    accessSerroco();
    if (restored) reply(25,26,30,35); else reply(26,27,31,36);
    expectStage("30003",12); expectStage("30004",22); done();
}
static void attackSerroco(void) {
    useTag("SerrocoThug1"); reply(2); expectStage("30003",21);
    defeat("SerrocoLeader"); expectStage("30003",22); done();
}
static void attackExchange(void) {
    useTag("Overseer"); reply(12,1); defeat("Overseer"); done();
    assert(worldNumber("302NAR_Saquesh")==2);
}
static void plagueDeal(int medicine) {
    if (medicine) companion(4,"p_handmaiden");
    skill(7,medicine); useTag("Geriel"); reply(0); expectStage("30005",medicine>=15?9:10);
    useTag("Overseer"); reply(12,medicine>=15?15:14,21,restored?24:25);
    expectStage("30005",11); assert(worldNumber("302NAR_Saquesh")==1);
    useTag("Geriel");
}
static void refugees(void) {
    refugeeQuad(); useTag("SerrocoThug1"); reply(0); expectStage("30003",20);
    // Refusal puts us back in the guard's challenge trigger.
    reply(2); expectStage("30003",21); defeat("SerrocoLeader");
    expectStage("30003",22); expectStage("30004",20); done();

    refugeeQuad(); accessSerroco(); reply(restored?38:39,8,9);
    if (restored) {
        expectStage("30003",11); expectStage("30004",21);
        assert(worldNumber("302NAR_Serroco")==2);
    } else {
        // Stock serlead reply 9 links to the unconditional failure first.
        expectStage("30003",21); defeat("SerrocoLeader"); expectStage("30003",22);
    }
    done();

    refugeeQuad(); attackExchange(); expectStage("30004",32);
    attackSerroco(); expectStage("30004",42);
    refugeeQuad(); dissuadeSerroco(); attackExchange(); expectStage("30004",44);

    visit("302nar"); useTag("Geriel"); reply(0); expectStage("30005",10);
    defeat("Geriel"); expectStage("30005",21); done();
    // No Handmaiden, no follow-up question about the Jedi way.
    visit("302nar"); skill(7,10); useTag("Geriel"); reply(7,8,12);
    expectStage("30005",23); assert(alignment()>50); done();
    visit("302nar"); companion(4,"p_handmaiden"); skill(7,20); useTag("Geriel"); expectStage("30005",9);
    reply(19,12,18); expectStage("30005",24); assert(alignment()>50); done();
    visit("302nar"); useTag("Geriel"); reply(0); useTag("Overseer"); reply(12,14,17);
    expectStage("30005",25); assert(alignment()<50); done();

    refugeeQuad(); plagueDeal(0); expectStage("30004",31);
    reply(24,25); defeat("Geriel"); expectStage("30005",31); assert(alignment()<50); done();
    refugeeQuad(); plagueDeal(0); reply(3); expectStage("30005",32); assert(alignment()<50); done();
    refugeeQuad(); plagueDeal(10); reply(7,8,12,18); expectStage("30005",33);
    assert(alignment()>50); attackSerroco(); expectStage("30004",41);
    refugeeQuad(); dissuadeSerroco(); plagueDeal(20); reply(19,12,18);
    expectStage("30005",34); expectStage("30004",40); done();

    // Hussef will surrender only after losing both Geriel and Adana.
    refugeeQuad(); useTag("Geriel"); reply(3); expectStage("30005",22);
    useTag("Nadaa"); reply(25,19,20); useTag("Overseer"); reply(12,restored?33:34,restored?41:42,10);
    expectStage("30001",29); useTag("Hussef"); reply(3); expectStage("30004",43);
    assert(worldNumber("300NAR_Exchange_Favor")>0 && alignment()<50); done();
}

static void lootra(void) {
    visit("303nar"); useTag("Lootra"); reply(18,21,23); expectStage("InterGRU",10);
}
static void findAaida(void) {
    lootra(); reply(19); travel("302nar"); useTag("Aaida"); reply(11);
}
static void reunion(void) {
    findAaida(); reply(23,24); expectStage("InterGRU",20);
    stepAt("exchthugs01"); reply(17); defeat("ExchangeThug302_1"); defeat("ExchangeThug302_2");
    waitFrames(150); stepAt("Hussef"); expectStage("InterGRU",25);
    assert(worldNumber("302NAR_ExchThugs_01")==3);
    useTag("Aaida"); reply(11,16,17,21); expectStage("InterGRU",30);
    travel("303nar"); useTag("Lootra"); reply(59,62); if (!restored) reply(64);
    expectStage("InterGRU",50); assert(alignment()>50); done();

    findAaida(); reply(15,17,22); expectStage("InterGRU",40);
    assert(worldNumber("303NAR_Know_Lootra")==5);
    travel("303nar"); defeat("Lootra"); expectStage("InterGRU",55); done();
    lootra(); reply(20,14); defeat("Lootra"); expectStage("InterGRU",45); done();
    lootra(); reply(25,27); if (!restored) reply(32);
    expectStage("InterGRU",61); assert(worldNumber("303NAR_Know_Lootra")==4); done();
    // The lie actually writes 60, then the common resignation node writes 61.
    lootra(); assert(directorAdvance(0,false,offered(55))==TALK_PLAYING);
    expectStage("InterGRU",60); settle(); reply(27); if (!restored) reply(32);
    expectStage("InterGRU",61); done();
}

static void passage(void) {
    visit("302nar"); useTag("Kahranna"); expectStage("30002",5);
    reply(20,23,25,29); expectStage("30002",10); done();
}
static void ithorian(void) {
    passage(); travel("303nar"); skill(3,20); skill(4,20);
    useTag("Lasavvou"); reply(32); expectStage("30006",1);
    reply(35); expectStage("30002",14); reply(41,40); expectStage("30006",2);
}
static void passengers(void) {
    visit("302nar"); useTag("Kahranna"); reply(19,8); expectStage("30002",11); done();
    visit("302nar"); useTag("Kahranna"); reply(19,18,17); expectStage("30002",12);
    assert(world.credits==500 && alignment()<50); done();
    passage(); for (int i=0;i<5;++i) { useTag("Kahranna"); reply(1); }
    useTag("Kahranna"); reply(2); expectStage("30002",13); done();

    ithorian(); useTag("Fassa"); reply(1,14,17,19,0); expectStage("30006",10);
    useTag("Lasavvou"); reply(0,3,9,14,17); expectStage("30002",20); expectStage("30006",20);
    if (restored) expectStage("30007",11);
    assert(worldNumber("303NAR_PylonPower")==4 && alignment()>50); done();

    for (int kill=0;kill<2;++kill) {
        ithorian(); world.credits=600; useTag("Fassa"); reply(1,3,6,0);
        expectStage("30006",11); assert(world.credits==(restored?0:600));
        useTag("Lasavvou"); reply(1,3); expectStage("30006",20);
        if (kill) {
            reply(4); defeat("Lasavvou"); expectStage("30006",21); expectStage("30002",16);
        } else { reply(8); expectStage("30002",15); }
        done();
    }
    visit("303nar"); useTag("Lasavvou"); reply(26,28); expectStage("30006",3);
    assert(world.credits==200 && alignment()<50); done();
    passage(); worldSetNumber("351NAR_G0T0_Ship",1); travel("303nar");
    useTag("Fassa"); reply(25,27,0); expectStage("30002",20); assert(alignment()>50); done();
}

static void missingCaptain(void) {
    useTag("RedEclipseCrew1"); reply(5,15,19); expectStage("30011",1); done();
}
static void odis(void) {
    visit("302nar"); useTag("Odis"); reply(7,11,12); expectStage("30008",1);
}
static void pilots(void) {
    odis(); travel("303nar"); missingCaptain(); useTag("RedEclipseCrew1"); reply(7,13,14);
    expectStage("30011",20); expectStage("30008",20); assert(alignment()>50); done();
    odis(); worldSetNumber("351NAR_G0T0_Ship",1); travel("303nar"); useTag("Fassa"); reply(21,23);
    expectStage("30008",21); assert(worldNumber("300NAR_ODIS_EMPLOYEED")); done();
    visit("303nar"); missingCaptain(); travel("304nar"); useTag("RedCaptain"); reply(2,4);
    expectStage("30011",21); done();
    visit("303nar"); missingCaptain(); useTag("RedEclipseCrew1"); reply(1);
    defeat("RedEclipseCrew1"); defeat("RedEclipseCrew2"); defeat("RedEclipseCrew3");
    expectStage("30011",22); assert(worldNumber("303NAR_LUN")==3); done();
    visit("303nar"); missingCaptain(); travel("301nar");
    worldSetNumber("351NAR_G0T0_Ship",1); travel("303nar"); expectStage("30011",10);
}
static void namingTheGand(void) {
    for (int end=20;end<=(restored ? 22 : 21);++end) {
        visit("304nar");
        if (!restored) {
            // Isolated dialogue check: only TSLRCM places the Sullustan
            // in the cantina and adds a journal outcome for lying to him.
            assert(worldFind("Sullustan",0,W_CREATURE)==W_INVALID);
            assert(worldGet(worldSpawn("n_sullustan002",W_CREATURE,position(worldPC()),0,1)));
        }
        useTag("Sullustan"); reply(11,12,14); expectStage("30012",1);
        if (end!=22) {
            skill(3,20); useDialogueOwner("gandwar"); reply(12,3,4,7,8); expectStage("30012",10);
        }
        useTag("Sullustan"); reply(end==20?3:end==21?6:5); expectStage("30012",end);
        assert(end==20?alignment()>50:alignment()<50); done();
    }
}
static void delivery(void) {
    visit("303nar"); useTag("Bithstst"); reply(3,5,11,13,14,16,18,19,21,25,27,31,33,34,36);
    expectStage("bithstd",10); assert(world.credits==500);
    useTag("quest_corpse"); stepAt("bith_kill"); defeat("killer_droid");
    expectStage("bithstd",20); waitFrames(150); stepAt("btststjournal");
    expectStage("bithstd",90); assert(worldNumber("303NAR_Goto_Bith")==1 && byTag("bitharm")); done();
}

static void tradeOffer(void) {
    visit("301nar"); useTag("Oondar");
    if (restored) reply(3,6,9,15); else reply(4,7,10,16);
    expectStage("TradeWar",10); useTag("Geeda");
}
static void sideWithGeeda(bool dan,bool dxn) {
    tradeOffer(); reply(37,restored?40:41,27); expectStage("TradeWar",20);
    useTag("Oondar"); if (restored) reply(35,38,36); else reply(36,39,37);
    expectStage("TradeWar",30);
    // Geeda evaluates already-completed planets during her initial pitch.
    if (dan) worldSetNumber("602DAN_End",1);
    if (dxn) worldSetNumber("500OND_Civil_War",2);
    useTag("Geeda"); reply(2,18,15,33);
    expectStage("NewTradeRoutes",dan?(dxn?22:21):(dxn?12:11));
    useTag("Oondar"); reply(restored?45:46);
    expectStage("TradeWar",91); assert(worldNumber("301NAR_Trade_War")==9); done();
}
static void trade(void) {
    tradeOffer(); reply(35); expectStage("TradeWar",90);
    assert(worldNumber("301NAR_Trade_War")==10 && alignment()<50); done();
    sideWithGeeda(false,false);
    for (int order=0;order<3;++order) {
        sideWithGeeda(order!=1,order!=0);
        useTag("Geeda"); reply(25,order==1?16:17);
        if (order!=2) {
            expectStage("NewTradeRoutes",order==1?13:31);
            assert(worldNumber("301NAR_Geeda_Stock")==2); reply(15,33);
            if (order==1) worldSetNumber("602DAN_End",1);
            else worldSetNumber("500OND_Civil_War",2);
            useTag("Geeda"); reply(25);
        }
        reply(order==1?17:16); if (!restored) reply(27);
        expectStage("NewTradeRoutes",33); done();
        assert(worldNumber("301NAR_Geeda_Stock")==3 && worldNumber("301NAR_Geeda_Dan") && worldNumber("301NAR_Geeda_Dxn"));
    }
}
static void races(void) {
    visit("301nar"); skill(0,20); skill(5,20); useTag("Borna");
    reply(12,14,63,18,21,62,23,30,31,33,35,40,41,59); expectStage("lupoadv",10);
    assert(carrying("c9t9accesscodes")); useTag("c9t9i"); reply(18,50,48,43,45);
    assert(worldLocal(byTag("Borna"),46,true)); done();
    startTalk("Borna","borna"); expectStage("lupoadv",30); assert(world.credits==2000); done();
}
static void redEclipse(bool tribute) {
    visit("301nar"); useTag("Quello"); reply(19); expectStage("LandingRights",10);
    travel("302nar"); travel("301nar"); stepAt("RedEclipseArrival"); expectStage("LandingRights",15);
    stepAt("RedEclipseAttack"); waitFrames(80); expectStage("LandingRights",20);
    stepAt("to_ebonhawk_custom"); waitFrames(100); assert(!strcasecmp(world.module,"004ebo"));
    stepAt("REAttack");
    if (tribute) reply(4,5,10,13);
    else { reply(3); defeat("RECapt"); }
    if (restored) reply(1); // Ratrin after the captain departs
    expectStage("LandingRights",tribute?91:90);
    assert(worldNumber("301NAR_Red_Eclipse_At")== (tribute?3:2)); done();
}

static void tienn(void) {
    useTag("Duros"); if (restored) reply(67,12); else reply(3,11,12);
    expectStage("EbonHawkIDSignature",20);
}
static void missingDroid(bool tradeT3) {
    visit("301nar"); tienn(); reply(15); useTag("tt32"); reply(43,47,58,59);
    expectStage("DroidRetrieval",10); assert(worldNumber("301NAR_Droid_Memory")==1);
    // Stock Kodin offers barter only while TT-32 is still awaiting a commitment.
    if (tradeT3 && !restored) reply(49,40); else reply(50,52);
    done();
}
static void retrieval(void) {
    // The trade for T3 (50) continues directly into the warehouse below.
    const int stages[]={20,30,40,60};
    for (unsigned i=0;i<COUNT(stages);++i) {
        int stage=stages[i];
        missingDroid(false);
        // IT-31's only release conversation is gated by c_skilrep.
        if (stage==20) skill(5,0);
        if (stage<=30) world.credits=600;
        if (stage==40) skill(4,20);
        useTag("Kodin");
        switch (stage) {
        case 20: reply(7,31,39,4); assert(world.credits==100); break;
        case 30: reply(7,16,26,4); assert(world.credits==350); break;
        case 40: reply(7,10,11,14); assert(alignment()<50); break;
        case 60: reply(7,10,11,12); defeat("Kodin"); break;
        }
        expectStage("DroidRetrieval",stage); done();
        if (stage==30) {
            useTag("tt32"); reply(15,17); expectStage("DroidRetrieval",99);
        } else {
            useTag("IT31"); reply(stage==60?20:21,24); assert(worldNumber("301NAR_IT31_Leave"));
            useTag("tt32"); reply(17); expectStage("DroidRetrieval",90);
        }
        assert(worldNumber("301NAR_Droid_Quest")==5); done();
    }
}
static void boardYacht(int choice,int stage) {
    reply(choice); expectStage("EbonHawkIDSignature",stage);
    reply(39,43); done(); assert(!strcasecmp(world.module,"351nar"));
    assert(worldNumber("351NAR_Party1")==0 && worldNumber("351NAR_Party2")==8);
}
static void freighters(void) {
    visit("301nar"); companion(0,"p_atton"); startTalk("Atton","arrival"); reply(4,7);
    expectStage("EbonHawkIDSignature",10); reply(19); expectStage("LandingRights",10); done();
    for (int ship=0;ship<3;++ship) {
        visit("303nar"); useTag("Fassa"); reply(53,38,40,41); expectStage("30010",1);
        reply(44,48); expectStage("30007",1);
        if (ship==0) {
            item("airspeeder43"); useDialogueOwner("term_pow"); reply(14,9); expectStage("30007",11);
            assert(!carrying("airspeeder43"));
        } else {
            skill(0,20); item("g_i_progspike01"); useDialogueOwner("term_pow"); reply(10,9); expectStage("30007",10);
            assert(!carrying("g_i_progspike01"));
        }
        assert(worldNumber("303NAR_PylonPower")==4);
        useDialogueOwner("term_py1"); reply(22,24,23);
        if (ship==0) reply(0,13,16,17,27);
        else {
            reply(0,1,2,3,14); expectStage("30010",1); assert(worldNumber("303NAR_PylonFailures")==1);
        }
        useDialogueOwner("term_py2"); reply(23,26,24);
        if (ship!=0) reply(0,13,16,17);
        reply(28); useDialogueOwner("term_py3"); reply(23,27,24,28); expectStage("30010",20);
        assert(worldNumber("300NAR_IDSIG_01") && worldNumber("300NAR_IDSIG_02") && worldNumber("300NAR_IDSIG_03"));
        travel("301nar"); companion(8,"p_t3m4"); companion(0,"p_atton");
        world.credits=600; item("transpondercard"); tienn(); reply(17,19); assert(world.credits==100);
        // PC data maps Silver Zephyr, Alakandor, Toorna to 40, 41, 42.
        boardYacht(23-ship,40+ship);
    }
}
static void warehouse(bool sold) {
    if (sold) {
        // Continue the actual barter route, including T3's removal from the party.
        missingDroid(true); companion(8,"p_t3m4"); world.objects[W_NPC+8].pos=position(byTag("Kodin"));
        useTag("Kodin"); reply(45,48,58); expectStage("DroidRetrieval",50);
        assert(worldNumber("301NAR_T3_Sold")==1 && !membersInParty(W_NPC+8));
        useTag("tt32"); reply(15,17); expectStage("DroidRetrieval",99);
        assert(worldNumber("301NAR_Droid_Quest")==5);
        travel("303nar"); worldSetNumber("305NAR_Visquis_Attack",1);
    } else { visit("303nar"); companion(8,"p_t3m4"); }
    companion(0,"p_atton");
    // This checkpoint skips Visquis's hideout and the apartment staging
    // trigger. Bring its actual speakers to the two authored marks.
    worldSetNumber("303NAR_Hanharr_Side",!sold);
    WorldPos mark=position(byTag("WP_MIRA_MIRA_APT_0"));
    assert(worldGet(worldSpawn(sold ? "p_mira" : "p_hanharr",W_CREATURE,mark,0,1)));
    if (!sold) assert(worldGet(worldSpawn("p_kreia",W_CREATURE,position(byTag("wp_kreia_whend")),0,1)));
    if (sold) { startTalk(NULL,"miraapt"); reply(43,48,51,54,57,59); }
    else { startTalk(NULL,"hanapt"); if (restored) reply(21,26,34); else reply(24,29,37); }
    done(); assert(worldPC()==W_NPC+8 && worldNumber("303NAR_T3M4_Solo"));
    stepAt("tr_t3m4solo"); expectStage("droid_warehouse",restored && !sold?12:10);
    useTag("C7E3"); reply(6,sold?8:7,9);
    assert(worldLocal(byTag("C6E3"),31,true));
    useTag("C6E3"); reply(13,14,15,0,4,5,6,7); expectStage("droid_warehouse",30);
    useTag("C7E3"); reply(0,2); defeat("C7E3"); waitFrames(120);
    expectStage("droid_warehouse",40); reply(9,12); done();
    assert(!(world.objects[byTag("Inner_Door")].flags&WF_LOCKED));
    useTag("Door_Controls"); expectStage("DroidWarehousePuzzle",10);
    if (sold) reply(86,115,117,118); else reply(86,94,99,118);
    expectStage("DroidWarehousePuzzle",20);
    assert(world.objects[byTag("Secret_Door")].flags&WF_OPEN);
    stepAt("tr_t3m4warehouse"); reply(2,3,4,5); expectStage("droid_warehouse",50);
    assert(worldNumber("300NAR_T3M4")==4);
    stepAt("tr_hk50attack"); reply(3,4,5); done();
    for (int i=0;i<3;++i) { defeat("HK50"); waitFrames(150); }
    stepAt("tr_t3m4exit"); expectStage("droid_warehouse",60);
    assert(worldNumber("303NAR_Got_Codes")==1 && !worldNumber("303NAR_T3M4_Solo"));
    // a_endwarehouse queues the reunion after T3-M4 returns to the apartment.
    waitFrames(80); settle();
    assert(conversation && !strcasecmp(game.dialogue,sold ? "miraapt" : "hanapt"));
    reply(sold ? 37 : restored ? 13 : 16);
    expectStage("EbonHawkIDSignature",sold?25:26);
    if (restored) { stepAt("TO_301NAR"); useTag("Duros"); reply(60); }
    else reply(62);
    boardYacht(52,40);
}
void cases(void) {
    soldToTheHutts(); refugees(); reunion(); passengers(); pilots(); namingTheGand(); delivery();
    trade(); races(); redEclipse(false); redEclipse(true); retrieval(); freighters();
    visit("303nar"); useTag("Door_Controls"); reply(259); expectStage("DroidWarehousePuzzle",10);
    defeat("Door_Controls"); expectStage("DroidWarehousePuzzle",19);
    assert(world.objects[byTag("Secret_Door")].flags&WF_OPEN); done();
    warehouse(false); warehouse(true);
}
