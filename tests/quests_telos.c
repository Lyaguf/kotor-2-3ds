#include "matches.h"
#include "peragus.h"
#include "visas.h"
#include "voyage.h"

// Isolated branches start at checkpoints. The linked campaign must instead
// reach every station destination through a live door or transition trigger.
static bool linked;

static const char *stationHub(const char *module) {
    if (!strcmp(module,"204tel") || !strcmp(module,"208tel") || !strcmp(module,"209tel")) return "203tel";
    if (!strcmp(module,"207tel") || !strcmp(module,"201tel")) return "202tel";
    return module;
}

static void visit(const char *module) {
    assert(!conversation);
    if (!linked) {
        warp(module,NULL);
        settle();
        return;
    }
    // Residential East (203) and Entertainment (202) connect the two
    // sides of the station. The surface route uses direct crossings.
    const char *exit=stationHub(world.module),*entry=stationHub(module);
    if (strcmp(world.module,exit)) crossTo(exit);
    if (strcmp(world.module,entry)) crossTo(entry);
    if (strcmp(world.module,module)) crossTo(module);
}

static void first(unsigned n) {
    while (n--) choose(0);
}

// Follow the first visible replies through a scene and any attached scenes.
// A looping conversation or a failure to release control is a test failure.
static void finish(void) {
    for (int i=0;conversation && i<64;++i) choose(0);
    assert(!conversation);
}

static void defeat(const char *tag) {
    for (unsigned i=0;;++i) {
        uint32_t id=worldFind(tag,i,W_CREATURE);
        WorldObject *obj=worldGet(id);
        assert(obj);
        if (obj->hp<=0) continue;
        assert(effectsDamage(worldPC(),id,1000,FX_UNIVERSAL,0)>0);
        settle();
        return;
    }
}

static void take(const char *tag) {
    uint32_t id=byTag(tag);
    assert(worldGet(id)->owner!=worldPC());
    assert(membersTransfer(id,worldPC()));
    settle();
    assert(worldGet(id) && worldGet(id)->owner==worldPC());
}

// Play the arrival once, then branch from the same save before either call.
static FILE *apartment;
static void houseArrest(void) {
    first(4);
    expectStage("baturem",10);
    defeat("202_rem");
    first(7);
    assert(!strcmp(world.module,"203tel") && !conversation);

    // k_203tel_area places the crew in the apartment as NPCs. They
    // rejoin via 203atton/a_set_party only after the two calls.
    assert(world.partySize==1 && byTag("Atton")==W_NPC && byTag("Kreia")==W_NPC+6);
    apartment=tmpfile();
    assert(apartment && worldSave(apartment));
}

static void release(int moza,int lorso) {
    directorClose(); cinemaReset();
    rewind(apartment);
    assert(worldRestore(apartment));
    assert(!strcmp(world.module,"203tel") && world.partySize==1);
    assert(byTag("Atton")==W_NPC && byTag("Kreia")==W_NPC+6);
    // Identify the modified blaster, negotiate with Falt and afford
    // either independent job in the cantina.
    world.credits=20000;
    for (int i=0;i<8;i++) worldGet(worldPC())->skills[i]=30;
    useTag("ComputerPanel");
    if (moza==10) choose(1);
    else if (moza==20) { choose(0); choose(2); }
    else if (moza==25) { first(2); choose(3); }
    else { first(6); choose(2); }
    finish();
    expectStage("caller",moza);
    useTag("ComputerPanel");
    if (lorso==10) choose(1);
    else { choose(0); choose(lorso==20 ? 2 : 0); }
    finish(); // Atton and Kreia's veteran conversation, Grenn's return
    expectStage("czerkacall",lorso);
    expectStage("ehind",20);
    expectStage("arrested",20);
    assert(worldNumber("203TEL_WallT_Call")==5);
    assert(membersInParty(W_NPC) && membersInParty(W_NPC+6));
    assert(membersLeave(0) && membersLeave(6));
}

static void station(void) {
    release(20,20);
    if (!linked) return;
    visit("202tel"); useTag("202_TSFDroid");
    chooseText("get the Ebon Hawk"); choose(0);
    expectStage("ehstolen",10);
    chooseText("get my possessions back"); expectStage("ehind",30);
    chooseText("I'll be going");
    assert(!(world.objects[byTag("d_TSFArmory")].flags&WF_LOCKED));
    if (worldNumber("000_PLAYER_GENDER")) {
        uint32_t part=byTag("hkpart04"),locker=world.objects[part].owner;
        assert(worldGet(locker) && !strcasecmp(world.objects[locker].tag,"LockerTSFINV"));
        world.objects[worldPC()].pos=position(locker);
        useObject(locker);
        assert(interaction.kind==REQ_CONTAINER && interaction.actor==locker);
        take("hkpart04");
        worldEvent(locker,WE_CLOSE,worldPC()); settle();
    }
}

static void impound(void) {
    release(10,10);
    visit("209tel"); chooseText("call me earlier"); finish();
    expectStage("czerkacall",25);
    release(25,30);
    release(30,30);
    visit("202tel"); useTag("202_TSFDroid");
    first(2); expectStage("ehstolen",10);
    choose(0); expectStage("ehind",30);
    choose(0); expectStage("ehstolen",20);
    choose(0); expectStage("ehstolen",21);
    choose(2);
    assert(worldNumber("202TEL_Ebon_Missing")==2);
}

static void bounties(void) {
    station(); visit("202tel"); useTag("202_Gren");
    choose(1); choose(0); chooseText("Batu"); first(2); choose(1);
    expectStage("baturem",20);
    visit("201tel"); useTag("dockduros"); finish();
    expectStage("baturem",30);
    assert(world.credits==19975);
    visit("202tel"); useTag("202_Gren"); choose(1); chooseText("Batu");
    first(3); choose(2); choose(2);
    expectStage("baturem",40);
    assert(worldNumber("202TEL_BatuRem")==4);

    // Neither edition places Yima. Exercise the unused NPC template and its
    // linked conversation in isolation, not as a reachable station encounter.
    station(); visit("201tel");
    assert(worldFind("Yima",0,W_CREATURE)==W_INVALID);
    assert(worldGet(worldSpawn("n_repsold003",W_CREATURE,position(byTag("BayControl")),0,1)));
    useTag("Yima");
    first(6); choose(1);
    expectStage("Yima",10);
    assert(worldNumber("201TEL_Q_Yima")==1);
}

enum BatonoRoute { ESCORT, AMBUSH, MURDER };
static void batono(enum BatonoRoute route) {
    station(); visit("202tel"); useTag("202_Gren");
    choose(1); first(8); choose(2); chooseText("going now"); expectStage("batono",10);
    visit("201tel"); useTag("czerka_dock"); finish(); expectStage("batono",20);
    visit("209tel"); choose(1); useTag("203_Lorso"); chooseText("Batono"); finish();
    expectStage("batono",30);
    visit("204tel"); useTag("204_Habat"); chooseText("Batono"); finish();
    expectStage("batono",40);
    visit("203tel"); useTag("203_batono"); choose(0); expectStage("batono",50);
    if (route==ESCORT) {
        finish(); stepAt("tr_batonoambush"); choose(0);
        defeat("merc1_batono"); defeat("merc2_batono"); finish();
        expectStage("batono",70);
        assert(!strcmp(world.module,"202tel") && world.credits==20300);
        return;
    }
    choose(1); choose(1);
    if (route==AMBUSH) {
        choose(2); visit("209tel"); useTag("203_Lorso"); chooseText("found"); finish();
        expectStage("batono",60);
        visit("203tel"); useTag("203_batono"); choose(0);
        stepAt("tr_batonoambush"); finish();
    } else { choose(1); finish(); }
    defeat("203_batono");
    expectStage("batono",route==AMBUSH ? 63 : 66);
    visit("209tel"); useTag("203_Lorso"); chooseText("taken care"); finish();
    expectStage("batono",80);
    assert(world.credits==20700);
}

static void fuel(void) {
    station(); visit("202tel"); useTag("202_Gren"); finish(); expectStage("fuel",10);
    visit("303nar"); useTag("Vogga"); first(6); expectStage("fuel",20);
    if (restored) finish();
    else { first(6); choose(3); }
    // Return from Goto's yacht, then return to the station after the academy.
    worldSetNumber("351NAR_G0T0_Ship",1);
    useTag("Vogga"); finish(); expectStage("fuel",30);
    assert(world.credits==20500);
    worldSetNumber("262TEL_Escape_Telos",1);
    visit("202tel"); useTag("202_TSFDroid"); finish(); expectStage("ehind",40);
    useTag("202_Gren");
    if (restored) {
        chooseText("fuel problem"); finish(); expectStage("fuel",90);
        assert(world.credits==21500 && worldNumber("351NAR_Fuel_Shipment")==1);
    } else {
        // Vanilla Vogga entry 30 sets Fuel=5. Grenn reply 186 requires 4.
        assert(worldNumber("200TEL_Fuel")==5);
        finish(); expectStage("fuel",30);
    }
}

static void fuelDefense(bool vaklu) {
    // At the siege the commander depends on the outcome of the Onderon war.
    fresh("207tel"); settle();
    if (vaklu) worldSetNumber("500OND_DarkSide_Iziz",1);
    visit("221tel"); finish();
    WorldObject *lead=worldGet(byTag("ond_lead"));
    assert(!strcasecmp(lead->talk,vaklu ? "ondlead" : "riiken"));
    startTalk("ond_lead",lead->talk);
    expectStage("fuel_sith",10);
    if (vaklu) chooseText("Vaklu sent you");
    finish();
    visit("222tel"); stepAt("tr_tsfoffice"); useTag("d_tsfsecurity");
    for (int i=0;i<6;i++) defeat("fuel_sith");
    expectStage("fuel_sith",20);
    assert(worldNumber("222TEL_Sith_Dead")==6);
}

static void harra(void) {
    station(); useTag("harra"); finish(); expectStage("high_stakes",10);
    visit("207tel"); useTag("doton"); chooseText("Harra"); choose(0);
    expectStage("high_stakes",20);
}

static void doton(uint32_t seed,bool win) {
    Request req=matchRequest(0);
    // Doton's script charges the 1,000 credits on loss, not the board.
    assert(req.target==byTag("doton") && !strcasecmp(req.name,"a_end_pazak"));
    assert(!req.b && !req.c);
    playMatch(&req,seed,win);
}

static void ramana(void) {
    harra(); chooseText("Fine, 2000"); finish(); expectStage("high_stakes",52);
    assert(world.credits==18000 && !strcmp(world.module,"203tel"));
    harra(); chooseText("wager"); expectStage("high_stakes",25);
    doton(3,false); expectStage("high_stakes",25);
    assert(world.credits==19000 && !strcmp(world.module,"207tel"));
    chooseText("try again"); doton(840,true); finish(); expectStage("high_stakes",50);
    assert(world.credits==19000 && worldNumber("203TEL_Ramana")==3);
    assert(worldNumber("207TEL_Doton_Pazaak")==1 && !strcmp(world.module,"203tel"));
    harra(); choose(2); choose(3);
    visit("203tel"); useTag("harra"); finish(); expectStage("high_stakes",30);
    visit("207tel"); useTag("207_Luxa"); chooseText("Doton"); expectStage("high_stakes",40);
    choose(0); choose(1); choose(1); finish(); expectStage("high_stakes",54);
    assert(worldNumber("203TEL_Ramana")==3 && !strcmp(world.module,"203tel"));
}

static void ambush(bool czerka) {
    if (czerka) {
        visit("209tel"); choose(1); useTag("203_Lorso");
        expectStage("czerkacall",40); finish(); expectStage("restdroid",15);
    } else {
        visit("204tel"); useTag("204_Habat");
        expectStage("caller",40); finish(); expectStage("restdroid",10);
    }
    visit("201tel"); stepAt("tr_droidint");
    defeat("g_201thug1"); defeat("g_201thug2"); defeat("g_201thug3");
    defeat("g_201thug4"); defeat("g_201thug5");
    chooseText("Awareness"); expectStage("blackmarket",10);
    choose(czerka ? 1 : 0); finish(); expectStage("restdroid",20);
}

static void delivery(bool czerka) {
    ambush(czerka); useTag("DrdIth");
    if (czerka) {
        choose(1); choose(0); finish();
        expectStage("restdroid",35); expectStage("caller",50); expectStage("exchange",10);
        assert(world.credits==20300 && !strcmp(world.module,"209tel"));
    } else {
        choose(0); choose(1); finish();
        expectStage("restdroid",30); expectStage("czerkacall",50); expectStage("ithdip",10);
        assert(!strcmp(world.module,"204tel"));
    }
}

static void killers(bool office) {
    station(); visit("202tel"); useTag("202_Gren");
    choose(1); choose(0); choose(1); first(2); choose(1); expectStage("killers",10);
    // The restored office entry spawns these two after the droid delivery;
    // the original office entry instead requires Spawn_Killers==1.
    if (restored) delivery(false);
    visit("209tel"); choose(restored ? 2 : 1);
    if (office) {
        // Exercise the alternate death handlers before the flight trigger.
        // The office NPCs normally run away rather than start combat.
        defeat("rod_killer"); expectStage("killers",10);
        defeat("dev_killer"); expectStage("killers",20);
        assert(worldNumber("202TEL_Bounty_Killers")==3);
        return;
    }
    stepAt("tr_killers");
    expectStage("killers",25); choose(0);
    visit("231tel"); waitFrames(200); finish(); expectStage("ehstolen",40);
    stepAt("tr_killers"); finish(); defeat("rod_killer"); defeat("dev_killer");
    expectStage("killers",30);
    visit("202tel"); useTag("202_Gren"); chooseText("bounties"); chooseText("I killed"); finish();
    expectStage("killers",40); assert(world.credits==20200);
}

static void evidence(void) {
    station(); ambush(false); visit("202tel"); useTag("202_Gren");
    first(3); expectStage("blackmarket",20);
    finish(); expectStage("blackmarket",30); expectStage("smuggling_tsf",10);
}

static void samhan(bool sting) {
    evidence(); useTag("Samhan"); first(6); expectStage("smuggling_tsf",20);
    if (sting) {
        choose(3); useTag("202_Gren"); finish(); expectStage("smuggling_tsf",30);
        useTag("Samhan");
    } else choose(2);
    finish(); expectStage("smuggling_tsf",40); expectStage("smuggling",10);
    if (sting) {
        useTag("202_Gren"); finish(); expectStage("smuggling_tsf",50);
        useTag("Samhan"); finish(); expectStage("smuggling",90);
        assert(!strcmp(world.module,"201tel"));
        defeat("Samhan"); finish(); expectStage("smuggling_tsf",60);
        assert(worldNumber("200TEL_Sting")==11 && world.credits==20500);
        if (restored) assert(worldNumber("202TEL_Samhan_Gone")==1);
        return;
    }
    visit("204tel"); useTag("smug_plant"); finish(); expectStage("smuggling",15);
    visit("202tel"); useTag("Samhan"); choose(0);
    expectStage("smuggling",20); expectStage("smuggling_tsf",70);
    finish(); expectStage("smuggling",30);
    visit("201tel"); take("ith_shield"); expectStage("smuggling",35);
    visit("202tel"); useTag("Samhan"); choose(0); expectStage("smuggling",40);
    finish(); expectStage("smuggling",50);
    visit("204tel"); stepAt("tr_smuggling"); useTag("med_term"); finish();
    useTag("med_supplies"); take("medical_supplies"); expectStage("smuggling",55);
    visit("202tel"); useTag("Samhan"); choose(0); expectStage("smuggling",60);
    finish(); expectStage("smuggling",70);
    assert(!strcmp(world.module,"201tel"));
    defeat("tsf_smuggling"); defeat("TSF"); defeat("TSF"); finish();
    expectStage("smuggling",80);
    assert(!strcmp(world.module,"202tel") && world.credits==22400 && worldNumber("201TEL_TSF_Dead")==3);
}

static void blackMarket(void) {
    evidence(); visit("207tel"); useTag("207_Luxa"); chooseText("blaster"); finish();
    expectStage("smuggling_tsf",11);
    visit("202tel"); useTag("Dendis"); finish(); expectStage("smuggling_tsf",12);
    visit("209tel"); finish(); expectStage("smuggling_tsf",13);
    station(); ambush(false); visit("202tel"); useTag("Samhan"); first(7); choose(1);
    expectStage("blackmarket",40); expectStage("smuggling_tsf",20);
    samhan(true); samhan(false);
}

static void falt(void) {
    station(); delivery(true); visit("207tel"); useTag("207_Falt");
    choose(1); finish();
    assert(worldNumber("203TEL_DroidInt_1")==5);
    expectStage("falt",10);
    visit("209tel"); useTag("203_Lorso"); chooseText("Corrun"); choose(2); first(2);
    // Only the restored negotiation also awards 20. Both editions can
    // take the job directly without asking about payment.
    if (restored) { chooseText("discussed payment"); chooseText("sounds reasonable"); }
    else chooseText("return when I have the recording");
    expectStage("falt",20);
    visit("207tel"); useTag("207_Falt"); chooseText("Lorso"); finish(); expectStage("falt",30);
    visit("209tel"); useTag("203_Lorso"); chooseText("recording"); finish(); expectStage("falt",40);
    assert(world.credits==20800 && worldNumber("200TEL_Falt_Arrest")==5);
}

static void luxaOffer(void) {
    station(); delivery(false); visit("207tel"); useTag("207_Luxa");
}

static void introductions(void) {
    luxaOffer(); chooseText("not now"); expectStage("luxa",5);
    luxaOffer(); first(8); choose(2); expectStage("luxa",20);
    luxaOffer(); first(8); choose(1); expectStage("luxa",10);
    visit("203tel"); useTag("203_thugd1"); choose(1); expectStage("ithdip",11);
    choose(0); expectStage("ithdip",12); choose(2);
}

enum Debt { PAY, LIE, KILL, ESCAPE };
static void transaction(enum Debt debt) {
    station(); delivery(true); visit("203tel"); useTag("203_thugd1");
    choose(0); choose(1); choose(1); expectStage("exchange",15);
    visit("207tel"); useTag("207_Luxa"); first(8); choose(1);
    expectStage("exchange",20); expectStage("exch_meeting",10);
    visit("204tel"); stepAt("tr_medcall"); useTag("wallt_med"); finish();
    expectStage("exch_meeting",20);
    visit("203tel"); stepAt("tr_meetingdoor"); stepAt("tr_meetingdoorinside");
    useTag("bh_trandoshan"); finish(); assert(world.credits==20800);
    defeat("bh_rodian"); defeat("bh_trandoshan"); expectStage("exch_meeting",30);
    visit("207tel"); useTag("207_Luxa"); choose(0); choose(debt==LIE ? 2 : 0); finish();
    expectStage("exch_meeting",debt==LIE ? 45 : 40);
    expectStage("opo_chano",10); expectStage("exchange",30);
    assert(world.credits==(debt==LIE ? 20800 : 20550));
    visit("203tel"); useTag("203_Chano"); choose(1); choose(0);
    if (debt==KILL) {
        choose(2); choose(0); expectStage("opo_chano",22);
        defeat("203_Chano");
        assert(worldNumber("200TEL_CzerkaM_Exch")==15);
        if (restored) assert(worldNumber("000_Chano_Dead"));
    } else if (debt==ESCAPE) {
        choose(1); choose(0); expectStage("opo_chano",23);
    } else {
        choose(0); choose(debt==LIE ? 1 : 0); expectStage("opo_chano",debt==LIE ? 21 : 20);
    }
    visit("207tel"); useTag("207_Luxa"); finish();
    expectStage("opo_chano",30); expectStage("exchange",40); expectStage("luxa",30);
    assert(world.credits==(debt==PAY ? 18050 : debt==LIE ? 20800 : 20550));
    if (debt==ESCAPE) assert(worldNumber("201TEL_Chano_Spawn")==1);
}

static void guards(void) {
    defeat("GamGuardLux"); defeat("GamGuardLux"); defeat("GamGuardLuxB");
}

static void turrets(void) { defeat("hidden_turret"); defeat("hidden_turret"); }

enum SluskRoute { BOTH, SPARE_SLUSK, SIDE_WITH_LUXA };
static void exchange(bool czerka,enum SluskRoute route) {
    if (czerka) transaction(PAY);
    else {
        luxaOffer(); first(6);
        chooseText("How would this work?"); chooseText("It's a deal.");
        expectStage("luxa",30);
    }
    visit("203tel"); useTag("203_thugd1"); chooseText("Luxa sent");
    visit("208tel"); stepAt("tr_vula_talk"); finish(); useTag("203_Slusk"); choose(1);
    defeat("ExThugL1"); defeat("ExThugL2"); defeat("ExThug1"); defeat("ExThug2"); defeat("ExThug3");
    stepAt("tr_gam_destroy"); useTag("GamGuardLuxDoor"); defeat("DrdBdyGrd"); defeat("DrdBdyGrd");
    choose(0); choose(1);
    if (route==SPARE_SLUSK) {
        choose(0); defeat("203_Luxa"); guards(); finish();
        expectStage("luxa",60); expectStage("ithdip",20);
        assert(worldGet(byTag("203_Slusk"))->hp>0);
        return;
    }
    if (route==SIDE_WITH_LUXA) {
        choose(1); defeat("203_Slusk"); turrets(); choose(1); finish();
        expectStage("ehstolen",25); defeat("203_Luxa"); guards();
    } else {
        choose(2); guards(); turrets(); defeat("203_Slusk"); defeat("203_Luxa");
    }
    expectStage("luxa",40);
    if (czerka) expectStage("exchange",50); else expectStage("ithdip",25);
    assert(worldNumber("203TEL_Total_Number")==7);
}

static void mercenaries(void) {
    defeat("merc_leader"); defeat("merc_bguard1"); defeat("merc_bguard2"); finish();
}

static void shuttle(void) {
    visit("201tel"); useTag("shuttle_czerka"); choose(0);
    expectStage("arrested",50);
    assert(!strcmp(world.module,"231tel")); // includes Atton's restored 235TEL crash
    waitFrames(200); finish(); expectStage("ehstolen",40);
    assert(worldGet(byTag("BaoDur")));
}

static void czerka(void) {
    exchange(true,BOTH);
    visit("209tel"); expectStage("merc_attack",10);
    for (int i=0;i<3;i++) defeat("merc01");
    defeat("merc_droid"); defeat("merc01"); defeat("merc01");
    stepAt("tr_merc_lead"); finish(); mercenaries(); expectStage("merc_attack",20);
    useTag("203_Lorso"); finish(); expectStage("exchange",60);
    assert(world.credits==18850 && worldNumber("203TEL_Mercs_Dead")==3);
    shuttle();
}

static void mainframeOffer(void) {
    exchange(false,BOTH); visit("204tel"); useTag("204_Habat");
    expectStage("ithdip",40); finish(); expectStage("czerkamain",10);
    visit("207tel"); useTag("207_Falt"); first(5);
}

static void bribe(bool haggle) {
    mainframeOffer(); choose(1); choose(haggle ? 0 : 2);
    expectStage("czerkamain",haggle ? 12 : 11);
    chooseText("back with it"); visit("204tel"); useTag("204_Habat"); finish();
    expectStage("czerkamain",haggle ? 16 : 15);
    assert(world.credits==(haggle ? 20500 : 21000));
    visit("207tel"); useTag("207_Falt"); finish(); expectStage("czerkamain",20);
    assert(world.credits==20000);
}

static void ithorians(bool rescue) {
    mainframeOffer(); finish(); expectStage("czerkamain",20);
    visit("203tel"); useTag("203_Chano"); first(8); chooseText("repaid your loan");
    expectStage("czerkamain",21); choose(1);
    visit("204tel"); useTag("204_Habat"); chooseText("2,500"); finish();
    expectStage("czerkamain",22); assert(world.credits==22500);
    visit("203tel"); useTag("203_Chano"); finish(); expectStage("czerkamain",30);
    assert(world.credits==20000);
    visit("209tel"); finish(); expectStage("czerkamain",40);
    assert(!strcmp(world.module,"204tel") && worldNumber("203TEL_B-4D4_PC")==1);
    visit("209tel"); useTag("203_Lorso"); finish(); stepAt("tr_t1n1_talk"); finish();
    useTag("203_mainframe"); chooseText("Copy the necessary files"); finish();
    visit("204tel"); useTag("204_Habat"); finish();
    assert(worldPC()==W_EXILE && !worldNumber("203TEL_B-4D4_PC"));
    useTag("204_Habat"); expectStage("czerkamain",50); finish(); expectStage("ehstolen",30);
    visit("203tel"); stepAt("tr_moza_czerka"); finish(); expectStage("czerka_attack",10);
    if (rescue) {
        visit("204tel"); useTag("203_Moza"); choose(1); finish(); expectStage("czerka_attack",20);
        useTag("d_ith_office"); mercenaries(); expectStage("czerka_attack",30);
        assert(worldNumber("204TEL_Mercs_Dead")==3);
    }
    shuttle(); expectStage("czerka_attack",rescue ? 30 : 35);
}

static void polarAcademy(void) {
    ithorians(true);
    // T3 was rescued on Peragus, Bao-Dur on the surface.
    assert((world.available&(1u<<8)) && (world.available&(1u<<1)));
    visit("233tel"); useTag("padpanel"); finish(); expectStage("ehstolen",50);
    assert(worldNumber("231TEL_Shield_Network"));
    visit("232tel"); stepAt("tr_shuttle"); finish();
    useTag("Reactor"); finish(); useTag("TermB"); finish();
    useTag("CivilFootLkerS"); take("Shuttle_Datapad");
    assert(worldNumber("232TEL_Reactor")==1 && worldNumber("232TEL_Shuttle")==3);
    defeat("DrdTank"); waitFrames(150); // boarding script waits for the tank to disappear
    stepAt("tr_shuttle_launch"); chooseText("shielded mesa"); waitFrames(200);
    assert(!strcmp(world.module,"261tel"));
    chooseText("want a fight");
    uint32_t mines[4];
    if (restored) for (unsigned i=0;i<COUNT(mines);++i) {
        mines[i]=worldFind("g_floatingmine",i,W_CREATURE);
        assert(worldGet(mines[i]));
    }
    defeat("HK501"); defeat("HK502"); defeat("HK503");
    if (linked && restored && worldNumber("000_PLAYER_GENDER")) recoverPart("hkpart03");
    // The proximity script and neighbouring explosions can detonate
    // mines before the player targets them. Clear the survivors.
    if (restored) for (unsigned i=0;i<COUNT(mines);++i) {
        WorldObject *mine=worldGet(mines[i]);
        if (mine && mine->hp>0) {
            assert(effectsDamage(worldPC(),mines[i],1000,FX_UNIVERSAL,0)>0);
            settle();
        }
        assert(!worldGet(mines[i]) || world.objects[mines[i]].hp<=0);
    }
    stepAt("261ExitDlgTrigger"); assert(!strcmp(world.module,"262tel"));
    choose(1); finish(); expectStage("ehstolen",99);
    useTag("Sister1"); choose(2); choose(1); choose(0); chooseText("Artifacts?");
    chooseText("Jedi knowledge"); chooseText("Persuade"); chooseText("seek her out");
    // Both editions implement permission but neither writes the JediRelics JRL.
    assert(worldNumber("262TEL_Hand_Relic_OK")==1 && !worldStage("JediRelics"));
    useTag("Handmaiden"); chooseText("relics Atris");
    chooseText("Where is it stored"); chooseText("never seen them");
    chooseText("ones you saw"); chooseText("Questions?"); chooseText("going now"); finish();
    assert(!worldStage("JediRelics"));
    useTag("PrisonDoor"); finish(); assert(worldNumber("262TEL_CNPC_Freed")==1);
    stepAt("tr_setup_ebo"); chooseText("Enter the Ebon Hawk");
    if (worldNumber("000_PLAYER_GENDER")) {
        // Atris and the two sisters watch the Handmaiden leave. The
        // alternative departure goes straight to the trial recording.
        assert(!strcmp(world.module,"262tel") && worldGet(byTag("AtrisWindCut")));
        for (int i=0;i<50 && !conversation;i++) waitFrames(1);
        assert(conversation && !strcasecmp(game.dialogue,"atrissis"));
        settle();
        for (int i=0;i<85 && !strcmp(world.module,"262tel");i++) waitFrames(1);
        settle();
    }
    assert(!strcmp(world.module,"950cor")); finish();
    assert(!strcmp(world.module,"003ebo") && worldNumber("262TEL_Escape_Telos")==1);
    assert(!!(world.available&(1u<<4))==worldNumber("000_PLAYER_GENDER"));
    expectStage("LostJedi",30);
    expectStage("LightsaberQuest",20); // Chodo's power cell
    waitFrames(100); settle();
    assert(conversation && !strcasecmp(game.dialogue,"baosaber") && game.scriptObject==W_NPC+1);
    first(4);
    expectStage("LightsaberQuest",restored ? 25 : 20);
    for (int i=0;i<12 && worldNumber("003_cutscene_mode");i++) {
        waitFrames(120); settle();
        finish();
    }
    assert(!conversation && !worldNumber("003_cutscene_mode") && !worldFrozen());
    useTag("Galaxymap");
    assert(interaction.kind==REQ_PLANETS && worldSelectable(0) && worldSelectable(3)
           && worldSelectable(6) && worldSelectable(7) && worldSelectable(10) && !worldSelectable(8));
}

static void korriban(void) {
    directorPlanet(3); waitFrames(180); settle();
    assert(conversation && !strcasecmp(game.dialogue,"kor_int"));
    chooseText("Let's head out"); chooseText("Stay here and keep");
    expectStage("traces",10);
    // Reaching the alignment threshold can trigger a trip to the Ravager
    // just as Kreia finishes speaking. Its final fade lasts 12.2 seconds.
    waitFrames(160); settle();
    if (!strcmp(world.module,"853nih")) { waitFrames(260); settle(); }
    assert(!strcmp(world.module,"003ebo") && worldNumber("003EBO_RETURN_DEST")==6);
    stepAt("tr_leave_ebonhawk");
    assert(interaction.kind==REQ_PARTY && !strcasecmp(interaction.name,"check_party_gui"));
    assert(membersJoin(8));
    assert(worldScript(interaction.name,interaction.actor,1,NULL));
    waitFrames(100); settle();
    assert(!strcasecmp(world.module,"701kor") && membersInParty(W_NPC+8));
    stepAt("tr_cave_banter"); expectStage("hidden_power",10);
    stepAt("To_710"); stepAt("tr_secret_tomb"); expectStage("hidden_power",10);
    assert(!conversation && !strcmp(world.module,"710kor"));
    stepAt("To_701"); stepAt("tr_acad_banter"); finish();
    stepAt("To_702"); expectStage("Trapped",10);
    useTag("footlocker_comp"); take("datapad_recruits"); expectStage("Trapped",20);
    useTag("computer_quiz"); chooseText("New Recruit"); expectStage("Trapped",30);
    chooseText("3401726-B853S5O0X001"); chooseText("written test"); chooseText("begin test");
    chooseText("Freedon"); chooseText("Twenty."); chooseText("Gizka");
    chooseText("I always lie"); chooseText("passion - strength"); expectStage("Trapped",40);
    chooseText("access training"); chooseText("Log out");
    assert(world.objects[byTag("door_training")].flags&WF_OPEN);
    useTag("computer_train"); chooseText("begin training");
    useTag("computer_train"); chooseText("Terminate"); chooseText("3401726-B853S5O0X001");
    expectStage("Trapped",40);
    unsigned beasts=0;
    for (uint32_t i=W_FIRST;i<world.count;++i) {
        WorldObject *o=worldGet(i);
        if (o && o->type==W_CREATURE && !strcasecmp(o->tag,"caged_tukata") && !(o->flags&WF_DEAD))
            beasts+=effectsDamage(worldPC(),i,10000,FX_UNIVERSAL,0)>0;
    }
    assert(beasts); settle();
    useTag("computer_train"); expectStage("Trapped",50);
    assert(world.objects[byTag("door_torture")].flags&WF_OPEN);
    stepAt("tr_vash"); chooseText("Vash... She"); expectStage("traces",90);
    expectStage("LostJedi",60);
    useTag("vash_container"); take("datapad_vash"); expectStage("Trapped",60);
    expectStage("LightsaberQuest",30);
    useTag("computer_torture"); chooseText("system commands"); chooseText("Lonna");
    chooseText("open front"); chooseText("Log out");
    assert(world.objects[byTag("door_enter")].flags&WF_OPEN);
    stepAt("tr_sion_fight");
    assert(conversation && !strcasecmp(game.dialogue,"sion"));
    chooseText("Enough words");
    assert(worldNumber("702KOR_Sion")==2); defeat("DarthSion");
    // Sion heals, then Kreia warns the Exile to flee after twelve seconds.
    waitFrames(245); settle();
    assert(conversation && !strcasecmp(game.dialogue,"kreia_si"));
    chooseText("I won't run");
    expectStage("Trapped",99);
    assert(worldNumber("702KOR_Sion")==3 && !strcmp(world.module,"701kor"));
    assert(worldNumber("000_Jedi_Found")==1 && worldNumber("702KOR_Vash"));
    stepAt("to_ebonhawk_custom"); waitFrames(180); settle();
    assert(!strcmp(world.module,"003ebo") && worldNumber("000_Event_Movie")==1);
    recruitVisas(worldNumber("000_PLAYER_GENDER"));
}

void beginVoyage(bool female) {
    continuePeragus(female ? IMITATION : RECORDINGS);
    houseArrest();
    linked=true;
    polarAcademy();
    linked=false;
    korriban();
    fclose(apartment);
    aboard();
    assert(worldNumber("000_Jedi_Found")==1 && (world.available&(1u<<9)));
}

void telosCases(void) {
    peragusArrival(RECORDINGS); houseArrest();
    impound(); bounties(); fuel(); fuelDefense(false); fuelDefense(true); killers(false); killers(true);
    batono(ESCORT); batono(AMBUSH); batono(MURDER);
    ramana(); blackMarket(); falt(); introductions();
    transaction(LIE); transaction(KILL); transaction(ESCAPE);
    exchange(false,SPARE_SLUSK); exchange(false,SIDE_WITH_LUXA);
    czerka(); bribe(false); bribe(true); ithorians(false); polarAcademy(); korriban();
    fclose(apartment);
    peragusArrival(IMITATION); houseArrest();
    polarAcademy(); korriban();
    fclose(apartment);
}
