#include "dantooine_course.h"

static void ready(const char *module) {
    fresh(module);
    for (unsigned i=0;i<8;i++) world.objects[worldPC()].skills[i]=24;
    assert(worldSpawn("g_i_parts01",W_ITEM,position(worldPC()),worldPC(),30)!=W_INVALID);
    assert(worldSpawn("g_i_progspike01",W_ITEM,position(worldPC()),worldPC(),30)!=W_INVALID);
}

static void enclave(void) {
    ready("601dan"); useTag("npc_dillan"); expectStage("relicpast",10); chooseText("I'll be going"); done();
    warp("602dan",""); administrator();
    warp("610dan",""); stepAt("tr_enter_610"); expectStage("relicpast",90);
    loot("deadmerc_cont","datapad_merc");
    expectStage("lostshad",20); assert(worldNumber("604DAN_Vrook_Status")==1); done();
    warp("604dan",""); stepAt("tr_merc_cave"); expectStage("lostshad",30);
    chooseText("belongs in his cage"); chooseText("go about your business");
    expectStage("lostshad",70); assert(worldNumber("604DAN_Vrook_Status")==6); done();
}

static void ruins(void) {
    ready("605dan"); stepAt("tr_enclave_cam");
    if (restored) chooseText("Jedi still live");
    done(); assert(!(worldGet(byTag("door_650"))->flags&WF_OPEN));
    world.objects[worldPC()].pos=position(byTag("npc_daraala")); settle();
    // The rebuilt exterior opens on returning after the last Jedi master.
    warp("601dan",""); worldSetNumber("650DAN_Rebuilt",1); warp("605dan","");
    stepAt("tr_enclave_cam"); done(); assert(worldGet(byTag("door_650"))->flags&WF_OPEN);
}

static void sublevel(bool male) {
    prologue(!male); settle(); chooseText("Skip the Prologue");
    assert(!strcasecmp(world.module,"101per") && worldNumber("000_PLAYER_GENDER")==male);
    warp("610dan",""); meetDisciple(male); findDatapad(male);
}

static void berun(void) {
    useTag("npc_berun"); chooseText("I've had no problems"); chooseText("Nobody likes");
    chooseText("doesn't sound"); chooseText("So what could"); expectStage("chguard",10);
    chooseText("I'll be going"); done();
}

static void zherron(void) {
    useTag("npc_zherron"); chooseText("Neither one"); chooseText("looking for information");
}

static void guard(void) {
    ready("602dan"); administrator(); berun(); zherron();
    chooseText("Berun asked"); chooseText("hunch"); chooseText("[Persuade] I think"); expectStage("chguard",20); done();
    warp("605dan",""); useTag("npc_dopak"); chooseText("message for you"); chooseText("Go ahead");
    assert(worldNumber("605DAN_Dopak")==1); done();
    warp("602dan",""); useTag("npc_zherron"); chooseText("I gave Dopak"); expectStage("chguard",27); done();
    useTag("npc_terena"); chooseText("I have evidence"); chooseText("Zherron told me"); expectStage("chguard",30); chooseText("Never mind"); done();
}

static void cave(void) {
    ready("602dan"); zherron(); chooseText("What sort of work"); chooseText("I'll see what");
    expectStage("cavecrawl",10); chooseText("I'll be going");
    warp("604dan",""); stepAt("tr_kreia_crystal"); chooseText("Okay.");
    defeat("g_kinrath_mom"); settle();
    expectStage("cavecrawl",20);
    warp("602dan",""); int before=world.credits; useTag("npc_zherron"); chooseText("cleared out");
    expectStage("cavecrawl",90); assert(world.credits==before+2000); chooseText("I'll be going"); done();
}

static void acceptThief(void) {
    useTag("npc_suulru"); chooseText("Why not"); chooseText("What exactly"); chooseText("Why doesn't"); chooseText("anything I can");
    expectStage("danthief",10); chooseText("I'll see what"); done();
}

static void acceptSensors(void) {
    useTag("npc_saedhe"); chooseText("What are you doing"); chooseText("foul play"); chooseText("It depends"); chooseText("I'll see what");
    expectStage("ssensor",10); done();
}

static void rescue(void) {
    warp("604dan",""); rescueVrook();
    warp("601dan",""); settle(); rejectAzkul();
    warp("602dan",""); helpKhoonda();
}

static void briefing(void) {
    ready("601dan"); useTag("npc_dillan"); chooseText("I'll be going"); acceptSensors();
    warp("602dan",""); administrator(); berun(); acceptThief();
    warp("610dan",""); loot("deadmerc_cont","datapad_merc"); expectStage("lostshad",20);
    rescue(); expectStage("chguard",92);
}

static void offer(bool lie) {
    ready("601dan"); useTag("npc_dillan"); chooseText("I'll be going");
    warp("602dan",""); administrator();
    // Return from the crystal cave after Vrook has escaped.
    warp("604dan",""); worldSetNumber("604DAN_Vrook_Status",3);
    warp("601dan",""); settle(); expectStage("khoondad",10);
    chooseText("nothing to say"); chooseText("what do you have in mind"); chooseText(lie?"[Lie] Okay":"Okay, I'Il help");
    if (!lie) expectStage("khoonda_traps",10);
    expectStage("khoonda_guns",11); assert(worldNumber("601DAN_Azkul")==1); done();
}

static void repairDroids(int count) {
    for (int i=0;i<count;i++) {
        uint32_t d=worldFind("defense_droid",i,W_CREATURE); assert(worldGet(d));
        WorldPos p=position(d); p.x-=.6f;
        world.objects[worldPC()].pos=p; worldUse(d); settle(); chooseText("Reactivate");
        if (i==1) { chooseText("Take Akkere"); expectStage("akkere_hydro",10); }
        chooseText("Leave it alone"); done(); assert(worldNumber("602DAN_Droids_Active")==i+1);
    }
    if (restored && count==3) expectStage("khoonda_droids",90);
}

static void forgive(void) {
    useTag("npc_akkere"); chooseText("hydrospanner"); chooseText("broken droid"); chooseText("Tell me"); chooseText("I believe you. I won't");
    expectStage("akkere_hydro",90); assert(worldNumber("601DAN_WrenchFound")==2); done();
}

static void droids(void) {
    ready("602dan"); repairDroids(3);
    useTag("comp_droid"); chooseText("Slice"); chooseText("Change Defense"); chooseText("defend Hostiles");
    if (restored) expectStage("khoonda_droids",91);
    assert(worldNumber("602DAN_Droid_State")==1); chooseText("Log out"); done();
    warp("601dan",""); forgive();
}

static void medic(void) {
    for (int i=0;i<2;i++) {
        ready("602dan"); useTag("medic_droid"); chooseText("Reactivate"); chooseText(i?"immobilize":"automated healing");
        if (restored || i) expectStage("khoonda_medic",i?92:90);
        int state=i?restored:2;
        assert(worldNumber("602DAN_Wounded1_State")==state && worldNumber("602DAN_Wounded2_State")==state);
        assert(worldNumber("602DAN_Wounded3_State")==state && worldNumber("602DAN_Wounded4_State")==state);
        done();
    }
}

static void salvage(int outcome) {
    ready("605dan"); useTag("npc_daraala"); chooseText("I'm not a salvager"); chooseText("I'm going to the ruins");
    expectStage("ghostrest",10); chooseText("I'll be going"); done();
    warp("610dan",""); defeat("c_laigrek"); defeat("c_laigrek_deadly"); settle();
    if (outcome==20) {
        useTag("npc_jorran"); chooseText("laigreks in this area"); chooseText("Before you go");
        chooseText("Why were you down"); chooseText("Almost nobody"); chooseText("How can dead");
        chooseText("Daraala"); expectStage("ghostrest",20); chooseText("Leave quickly"); done();
        return;
    }
    useTag("sal_corpse1"); expectStage("ghostrest",31);
    useTag("sal_corpse1"); chooseText("Don't change"); expectStage("ghostrest",41); done();
    warp("605dan",""); int before=world.credits;
    useTag("npc_daraala"); chooseText("I'd like to talk"); chooseText("I found their bodies");
    chooseText(outcome==90?"Here you go":"I require no reward");
    expectStage("ghostrest",outcome); assert(world.credits==before+(outcome==90?1000:0)); done();
}

static void ghost(void) {
    salvage(90); salvage(93); salvage(20);
}

static void kaevee(void) {
    defeat("c_laigrek_deadly_kae"); settle();
    defeat("c_laigrek_deadly01"); defeat("c_laigrek_deadly02"); defeat("c_laigrek_deadly03"); settle();
}

static void thief(void) {
    ready("602dan"); worldSetBoolean("000_PLAYER_GENDER",true); administrator(); acceptThief();
    if (restored) {
        warp("605dan",""); useTag("npc_daraala"); chooseText("I'm not a salvager"); chooseText("about a thief");
        expectStage("danthief",20); chooseText("I'll be going");
    }
    warp("610dan",""); defeat("c_laigrek"); defeat("c_laigrek_deadly"); settle();
    useTag("npc_jorran"); chooseText("laigreks in this area"); chooseText("Leave quickly"); done();
    expectStage("danthief",20);
    if (restored) {
        kaevee();
        chooseText("Are you the thief"); chooseText("Why did you try"); chooseText("Awareness"); chooseText("Why be a Jedi");
        chooseText("forge your own"); chooseText("Where is your master"); chooseText("Someone named Vrook");
        expectStage("lostshad",21); chooseText("About stealing"); expectStage("danthief",40);
        chooseText("could use any artifacts"); chooseText("going to do now"); chooseText("May the Force"); done();
        warp("602dan",""); useTag("npc_suulru"); chooseText("found your thief"); expectStage("danthief",90);
        chooseText("wasn't Jorran"); chooseText("salvagers have been hit"); chooseText("former padawan"); chooseText("wasn't the only"); chooseText("greatest force");
        chooseText("responsible for saving"); chooseText("darkest days"); expectStage("redemption",30); done();
    } else {
        warp("605dan",""); useTag("npc_jorran"); chooseText("moisture vaporator"); chooseText("Just give me"); chooseText("Persuade/Lie");
        expectStage("danthief",50); done();
        warp("602dan",""); useTag("npc_suulru"); chooseText("and the 500 credits"); expectStage("danthief",91); chooseText("doesn't matter"); done();
    }
}

static void thiefFight(bool contract) {
    ready("602dan"); worldSetBoolean("000_PLAYER_GENDER",true); if (contract) acceptThief();
    warp("610dan",""); defeat("c_laigrek"); defeat("c_laigrek_deadly"); settle();
    if (restored) {
        kaevee(); chooseText("Are you the thief"); chooseText("Who are you"); chooseText("won't bother anyone");
        defeat("Kaevee"); settle(); assert(worldNumber("000_Kaevee_Dead")==1); expectStage("danthief",50);
        assert(membersTransfer(byTag("datapad_kaev"),worldPC())); settle(); expectStage("lostshad",22);
    } else {
        useTag("npc_jorran"); chooseText("laigreks in this area"); chooseText("How quaint"); chooseText("already dead");
        defeat("npc_jorran"); settle(); assert(membersTransfer(byTag("g_i_evap_mod"),worldPC())); settle();
        expectStage("danthief",contract?30:31);
        if (contract) {
            warp("602dan",""); useTag("npc_suulru"); chooseText("recovered your modulator");
            expectStage("danthief",90); chooseText("He's been dealt with");
        }
    }
    done();
}

static void thiefAlternates(void) {
    thiefFight(true);
    if (!restored) {
        thiefFight(false);
        ready("602dan"); acceptThief(); warp("610dan",""); defeat("c_laigrek"); defeat("c_laigrek_deadly"); settle();
        useTag("npc_jorran"); chooseText("laigreks in this area"); chooseText("Leave quickly");
        warp("605dan",""); useTag("npc_jorran"); chooseText("moisture vaporator"); chooseText("Just give me"); chooseText("Persuade/Intimidate");
        expectStage("danthief",40); done();
    }
}

static void sensors(bool droid) {
    ready("601dan"); acceptSensors(); warp("604dan",""); loot("cont_sensor","g_i_asensors"); expectStage("ssensor",20);
    warp("601dan",""); int before=world.credits;
    if (droid) {
        NcsValue args[]={{.i=3},{.s="p_g0t0"}},result={0};
        assert(membersAction(worldPC(),697,args,2,&result) && result.i && membersJoin(3));
    }
    useTag("npc_saedhe"); chooseText("Actually"); chooseText("Here you go"); expectStage("ssensor",90);
    // Only G0-T0's interjection secures the higher price without negotiating.
    assert(world.credits==before+(droid ? 5000 : 3000)); done();
}

static void evidence(int price) {
    ready("602dan"); administrator(); berun(); warp("601dan",""); acceptSensors(); warp("604dan","");
    NcsValue args[]={{.i=1},{.s="p_baodur"}},result={0};
    assert(membersAction(worldPC(),697,args,2,&result) && result.i && membersJoin(1));
    useTag("cont_sensor"); world.objects[W_NPC+1].pos=position(worldPC());
    assert(membersTransfer(byTag("g_i_asensors"),worldPC())); settle(); expectStage("ssensor",20);
    chooseText("What's the problem");
    if (price) { chooseText("Awareness"); chooseText("Good work"); }
    else chooseText("Repair");
    expectStage("ssensor",30); expectStage("chguard",45); done();
    if (price) {
        warp("601dan",""); int before=world.credits;
        useTag("npc_saedhe"); chooseText("Actually"); chooseText("Not so fast");
        if (price==5000) { chooseText("more money"); chooseText("5000 credits"); }
        else { chooseText("Why is there surveillance"); chooseText("need the credits more"); }
        expectStage("ssensor",99); assert(world.credits==before+price); done(); return;
    }
    warp("602dan",""); useTag("npc_terena"); chooseText("I have evidence"); chooseText("atmospheric");
    expectStage("ssensor",92); expectStage("chguard",91); done();
}

static void surveillance(void) {
    evidence(0); evidence(5000); evidence(3000);
}

static void exposed(void) {
    ready("601dan"); useTag("olddroid"); chooseText("Awareness"); chooseText("Sith invasion");
    chooseText("Computer"); chooseText("Repair"); chooseText("That is right"); chooseText("Wait!");
    expectStage("redemption",20); assert(worldNumber("601DAN_Jedi_Exposed")==1); done();
}

static void siege(void) {
    briefing(); mobilize(false);
    expectStage("ssensor",89); expectStage("danthief",89);
    expectStage("khoonda_doors",92); expectStage("khoonda_morale",92); expectStage("khoonda_droids",92);
    expectStage("khoonda_traps",97); expectStage("khoonda_medic",93); expectStage("khoonda_guns",93);
}

static void defense(void) {
    siege(); saveAdministrator();
}

static void assault(int traps,int droids,int guns) {
    useTag("npc_azkul"); chooseText("assault is ready");
    if (restored) {
        chooseText("sound plan"); chooseText("Nothing personal"); field("fight_on","k_mil_death");
    }
    assert(!strcasecmp(world.module,"602dan"));
    expectStage("khoonda_morale",91); expectStage("khoonda_droids",droids); expectStage("khoonda_traps",traps);
    expectStage("khoonda_medic",93); expectStage("khoonda_guns",guns);
    chooseText("Don't make me kill");
    uint32_t id=byTag("npc_vrook"); WorldObject *v=worldGet(id);
    assert(effectsDamage(worldPC(),id,v->hp/2+1,FX_UNIVERSAL,0)>0); settle();
    chooseText("studying your technique"); chooseText("Nevertheless");
    defeat("npc_vrook"); waitFrames(120); settle(); chooseText("What was that"); chooseText("What technique");
    waitFrames(100); settle(); expectStage("khoondad",92); expectStage("LostJedi",75); assert(worldNumber("000_Vrook_Dead")==1);
    int before=world.credits;
    if (traps==97) {
        chooseText("practically handed"); assert(world.credits==before+12000);
    } else if (traps==95) {
        chooseText("ashamed"); assert(world.credits==before);
    } else {
        chooseText("Take the 8000"); assert(world.credits==before+8000);
    }
    assert(worldNumber("602DAN_End")==2);
    // Vanilla a_redemption is called only by Terena, with parameter zero.
    expectStage("redemption",restored?91:10); done();
}

static void turrets(void) {
    for (int i=1;i<=3;i++) {
        offer(false); warp("602dan",""); useTag("comp_turret"); chooseText("Slice");
        if (i==3) chooseText("Deactivate");
        else { chooseText("Change turret"); chooseText(i==1?"only Hostiles":"only Friendlies"); }
        int stage=i==3?94:89+i;
        // TSLRCM awards the terminal result immediately, vanilla on mobilization.
        if (restored) expectStage("khoonda_guns",stage);
        assert(worldNumber("602DAN_Turret_State")==i); chooseText("Log out"); done();
        warp("601dan",""); assault(97,92,stage);
    }
}

static void attack(void) {
    offer(false); assault(97,92,93);
}

static void sabotage(void) {
    offer(false); useTag("khoonda_turret1"); chooseText("Sabotage"); useTag("khoonda_turret2"); chooseText("Sabotage");
    useTag("khoonda_turret3"); chooseText("Sabotage"); expectStage("khoonda_guns",92); done();
    assert(worldNumber("601DAN_Khoonda_Guns")==3);
    warp("602dan",""); repairDroids(3);
    useTag("comp_droid"); chooseText("Slice"); chooseText("Change Defense"); chooseText("defend Hostiles"); chooseText("Log out");
    warp("601dan",""); assault(97,91,92);
}

static void doubleCross(void) {
    offer(true); useTag("npc_azkul"); chooseText("assault is ready");
    chooseText("recommend you focus"); chooseText("back entrance"); chooseText("gain Azkul's trust");
    assert(worldNumber("601DAN_Side")==1);
    field("defend_on2","k_merc_death");
    assert(!strcasecmp(world.module,"602dan")); expectStage("khoonda_morale",92);
    saveAdministrator();
}

static void doors(void) {
    briefing(); warp("601dan",""); useTag("security_door"); waitFrames(20); settle();
    chooseText("Lock down"); expectStage("khoonda_doors",90); done();
}

static void claims(void) {
    for (int forgery=0;forgery<2;forgery++) {
        ready("610dan"); defeat("c_laigrek"); defeat("c_laigrek_deadly"); settle();
        useTag("sal_corpse1"); expectStage("ghostrest",30);
        useTag("sal_corpse1"); chooseText(forgery?"Tamper":"Don't change"); expectStage("ghostrest",forgery?50:40); done();
        warp("602dan",""); zherron(); chooseText("salvagers"); chooseText("bodies right here");
        expectStage("ghostrest",forgery?92:91); done();
    }
}

static void bothSides(void) {
    offer(false); warp("602dan",""); useTag("npc_terena"); chooseText("I'll check out");
    expectStage("khoondad",20); useTag("npc_zherron"); chooseText("Any ideas"); chooseText("What kind of things");
    expectStage("khoonda_traps",16); expectStage("khoonda_guns",16); chooseText("going to see"); done();
    warp("601dan",""); useTag("security_door"); waitFrames(20); settle();
    chooseText("Open the security"); expectStage("khoonda_doors",91); done();
}

static void surrender(void) {
    siege(); int before=world.credits;
    chooseText("Give me a reason"); chooseText("1000 credits works");
    expectStage("khoondad",91); expectStage("redemption",restored?91:10);
    assert(worldNumber("602DAN_End")==2 && world.credits==before+1000);
    chooseText("I'll be going"); expectStage("LostJedi",77); done();
}

static void wrench(void) {
    for (int i=0;i<3;i++) {
        ready("602dan"); worldSetNumber("602DAN_Mili_Recruit",2);
        repairDroids(2);
        warp("601dan",""); useTag("npc_akkere"); chooseText("hydrospanner"); chooseText("broken droid");
        if (i==2) {
            int before=world.credits;
            chooseText("Tell me"); chooseText("What will you give me"); chooseText("take the credits");
            expectStage("akkere_hydro",90); assert(world.credits==before+500);
        } else if (i==1) {
            chooseText("broke the law"); expectStage("akkere_hydro",92); assert(worldNumber("601DAN_WrenchFound")==3);
        } else {
            chooseText("Tell me"); chooseText("repay Khoonda"); expectStage("akkere_hydro",91); expectStage("khoonda_morale",20);
            assert(worldNumber("601DAN_Akkere")==1);
        }
        done();
    }
}

static void caveDuel(void) {
    ready("610dan"); worldSetNumber("604DAN_Vrook_Status",1); warp("604dan","");
    stepAt("tr_merc_cave"); chooseText("belongs in his cage"); chooseText("imprisonment"); chooseText("no choice");
    defeat("g_merc_capt"); defeat("g_merc"); waitFrames(55); settle();
    chooseText("Enough talk"); defeat("npc_vrook"); waitFrames(100); settle();
    assert(!worldNumber("604DAN_PC_Crystal"));
    expectStage("lostshad",80); done();
}

static void heal(void) {
    useTag("MilitiaWoundedA"); chooseText("Treat Injury");
    useTag("MilitiaWoundedB"); chooseText("Treat Injury");
    useTag("MilitiaWoundedC"); chooseText("Treat Injury");
    useTag("MilitiaWoundedD"); chooseText("Treat Injury"); done();
    assert(worldNumber("602DAN_Wounded1_State")==2 && worldNumber("602DAN_Wounded2_State")==2);
    assert(worldNumber("602DAN_Wounded3_State")==2 && worldNumber("602DAN_Wounded4_State")==2);
}

static void recruit(void) {
    thief();
    warp("601dan",""); useTag("npc_dillan"); chooseText("I'll be going");
    if (!restored) { warp("610dan",""); loot("deadmerc_cont","datapad_merc"); expectStage("lostshad",20); }
    rescue(); heal(); repairDroids(3);
    warp("601dan",""); forgive(); useTag("npc_akkere"); chooseText("joining the Khoonda");
    expectStage("khoonda_morale",20); done();
    useTag("npc_dillan"); chooseText("joining the Khoonda"); expectStage("khoonda_morale",30); done();
    warp("602dan",""); useTag("npc_suulru"); chooseText("joining the Khoonda"); expectStage("khoonda_morale",40); done();
    warp("605dan",""); useTag("npc_jorran"); chooseText("joining the Khoonda"); expectStage("khoonda_morale",50); chooseText("I'll be going"); done();
    assert(worldNumber("602DAN_Mili_Recruit")==62);
    warp("602dan",""); mobilize(true); expectStage("khoonda_morale",90); expectStage("khoonda_medic",91); expectStage("khoonda_droids",90);
    saveAdministrator();
}

static void volunteer(void) {
    briefing(); repairDroids(2); world.credits=1000;
    warp("601dan",""); useTag("npc_akkere"); chooseText("joining the Khoonda"); chooseText("easy credits");
    chooseText("buy stuff"); chooseText("I'll take them"); expectStage("khoonda_morale",20); assert(world.credits==0); done();
    warp("602dan",""); mobilize(false); expectStage("khoonda_morale",93);
    chooseText("I won't let you kill");
    uint32_t volunteerId=byTag("npc_akkere_milit");
    assert(effectsDamage(byTag("npc_azkul"),volunteerId,worldGet(volunteerId)->hp,FX_UNIVERSAL,0)>0);
    expectStage("akkere_hydro",89);
    defeat("npc_azkul"); defeat("npc_dopak"); defeat("g_merc"); waitFrames(120); settle();
    expectStage("khoondad",90); chooseText("happy to help"); chooseText("Please keep"); chooseText("I'll be going"); done();
}

static void placeMines(const char *point,int count) {
    for (int i=0;i<count;i++) {
        uint32_t kit=worldSpawn("g_i_trapkit004",W_ITEM,position(worldPC()),worldPC(),1);
        assert(worldGet(kit));
        WorldPos p=position(byTag(point)); p.x+=i;
        NcsValue args[]={{.i=3},{.i=worldLocation(p)},{.i=10},{.i=10},{.i=worldPC()}},result={0};
        assert(engineAction(NULL,worldPC(),788,args,5,&result)); membersLose(kit); worldDestroy(kit);
    }
    settle();
}

static void mines(void) {
    offer(false); placeMines("WP_mine_east",4); placeMines("WP_mine_west",4);
    assert(worldNumber("601DAN_Mines_East")==10 && worldNumber("601DAN_Mines_West")==10); assault(91,92,93);
    offer(false); placeMines("WP_mine_east",1); assault(90,92,93);
}

static unsigned fragKits(void) {
    unsigned count=0;
    for (unsigned i=W_FIRST;i<world.count;i++) {
        WorldObject *kit=worldGet(i);
        if (kit && kit->type==W_ITEM && kit->owner==worldPC() && !strcasecmp(kit->tag,"g_i_trapkit005"))
            count+=kit->stack;
    }
    return count;
}

static void clearMines(void) {
    for (int count=6;count<=12;count+=6) {
        offer(false);
        unsigned before=fragKits();
        int recovered=0;
        for (unsigned i=W_FIRST;i<world.count && recovered<count;i++) {
            WorldObject *mine=worldGet(i);
            if (!mine || mine->type!=W_TRIGGER || !(mine->flags&WF_TRAP)) continue;
            NcsValue args[]={{.i=1},{.o=i},{.i=101},{.o=W_INVALID}},result={0};
            assert(effectsAction(worldPC(),288,args,4,&result)); ++recovered;
        }
        settle(); assert(recovered==count && fragKits()==before+count);
        assert(worldNumber("601DAN_Mines_West")+worldNumber("601DAN_Mines_East")==12-count);
        assault(count==12?96:95,92,93);
    }
}

void cases(void) {
    ruins(); enclave(); sublevel(false); sublevel(true);
    guard(); cave(); caveDuel(); ghost(); claims(); thiefAlternates();
    sensors(false); sensors(true); surveillance(); exposed();
    droids(); wrench(); medic(); doors(); bothSides();
    defense(); surrender(); recruit(); volunteer();
    attack(); sabotage(); turrets(); mines(); clearMines();
    if (restored) doubleCross();
}
