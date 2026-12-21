#include "iziz.h"
#include "voyage.h"

static void visit(const char *module) {
    assert(!conversation);
    warp(module,NULL); settle();
}
static void supply(const char *ref,int quantity) {
    assert(worldGet(worldSpawn(ref,W_ITEM,position(worldPC()),worldPC(),quantity)));
}
static void camp(void) { fresh("403dxn"); settle(); mandalore(); }
static void repairs(bool computerFirst) {
    WorldObject *pc=worldGet(worldPC());
    pc->skills[0]=pc->skills[5]=20;
    useTag("zuka"); answer(47,52,72,76,80,83);
    expectStage("tsupport",10); expectStage("tcannoks",10);
    supply("g_i_parts01",15); supply("g_i_progspike01",15);
    for (int i=0;i<2;i++) {
        bool computer=computerFirst!=(i!=0);
        if (computer) { useTag("tele_comp"); answer(1,2); }
        else { useTag("bwire"); answer(2); }
        expectStage("tsupport",i ? 40 : computer ? 30 : 20);
        assert(worldNumber(computer ? "403DXN_TS_Telecomp" : "403DXN_TS_Wires")==1);
    }
    useTag("zuka"); answer(26); expectStage("tsupport",99);
    assert(worldNumber("403DXN_TechSupport")==4 && !conversation);
}
static void constructionDroids(bool detonate) {
    stepAt("To_404");
    assert(!strcasecmp(world.module,"404dxn"));
    uint32_t foreman=byTag("utildroid_mk3");
    useTag("utildroid_mk3"); chooseText("Examine droid");
    assert(held("dpad_fman") && worldLocal(foreman,40,true));
    useTag("utildroid_mk3"); chooseText("Examine droid");
    assert(conversation && strstr(talk_current(conversation)->text,"transponder"));
    chooseText("Command all construction droids");
    assert(worldLocal(foreman,50,true));
    if (detonate) {
        chooseText("Last resort");
        assert(worldLocal(foreman,51,true));
        // Get clear before the delayed area damage and the kaboom cutaway.
        world.objects[worldPC()].pos=position(byTag("From_402DXN"));
        after(400);
        assert(!worldGet(foreman) && !worldGet(worldFind("utildroid_mk1",0,W_CREATURE)));
    } else {
        chooseText("Enable 'Follow");
        assert(worldLocal(foreman,30,true));
        useTag("utildroid_mk3"); chooseText("Command all construction droids");
        chooseText("Suspend 'Follow");
        assert(!worldLocal(foreman,30,true));
    }
    assert(!conversation);
    stepAt("To_402DXN");
    assert(!strcasecmp(world.module,"402dxn") && held("dpad_fman"));
    assert(world.objects[byTag("DxunCache")].flags&WF_OPEN);
}

static void recruit(int npc,const char *ref) {
    NcsValue args[]={{.type='i',.i=npc},{.type='s',.s=ref}},result={.type='i'};
    assert(membersAction(worldPC(),697,args,2,&result) && result.i);
}
static void passage(bool postpone) {
    if (postpone) {
        camp(); recruit(6,"p_kreia");
    } else {
        fresh("003ebo"); recruit(6,"p_kreia"); assert(membersJoin(6));
        startTalk(NULL,"ond_rece");
        expectStage("foutpost",10); expectStage("altroute",10);
        answer(restored?9:10,restored?19:20,restored?28:29);
        visit("401dxn"); visit("402dxn");
        stepAt("TR_MEETMANDALORE"); answer(30,12,27); // accept the escort
        assert(!strcasecmp(world.module,"403dxn")); mandalore();
    }
    repairs(postpone);
    useTag("g_gate_guard"); answer(5,7,10,11); expectStage("zchallenge",10);
    visit("402dxn");
    const char *parts[]={"PhasePulseConverterAssembly","PhasePulseConverterCore","PhasePulseConverterPS"};
    const char *cannoks[]={"c_cannok002","c_cannok003","c_cannok004"};
    for (unsigned i=0;i<COUNT(parts);i++) {
        uint32_t item=carriedBy(parts[i],cannoks[i]);
        hit(world.objects[item].owner); settle(); loot(item);
        expectStage("tcannoks",20+10*i);
        assert(worldNumber("402DXN_PPC_Count")==1+(int)i && held(parts[i]));
    }
    openCache();
    constructionDroids(postpone);
    huntZakkeg();
    useTag("zuka"); answer(5,12,14); expectStage("tcannoks",99);
    for (unsigned i=0;i<COUNT(parts);i++) assert(!held(parts[i]));
    assert(held("Components"));
    leaveCamp(postpone,false);
}

static void kumus(int outcome) {
    camp(); useTag("xarga"); answer(37,26,30); expectStage("missingm",10);
    visit("402dxn"); stepAt("tr_kumustalk"); expectStage("missingm",20);
    answer(63,67,36,41); // recognize Kumus, ask how to help
    if (outcome==65) {
        answer(27); defeat("boma_young_qu"); useTag("kumus"); answer(22);
        expectStage("missingm",65); defeat("kumus");
        assert(worldNumber("403DXN_Missing_Mand")==5);
    } else {
        answer(52);
        if (outcome==60) {
            useTag("p_detonator"); answer(5); expectStage("missingm",60);
            assert(worldNumber("403DXN_Missing_Mand")==5);
        } else if (outcome==80) {
            visit("403dxn"); useTag("xarga"); answer(10); expectStage("missingm",80);
            assert(worldNumber("403DXN_Missing_Mand")==6);
        } else {
            defeat("boma_young_qu"); useTag("kumus"); expectStage("missingm",30);
            visit("403dxn"); useTag("xarga"); answer(19); expectStage("missingm",70);
            assert(worldNumber("403DXN_Missing_Mand")==4);
        }
    }
    assert(!conversation);
}
static void scouts(bool reverse) {
    camp(); visit("402dxn"); huntScouts(reverse);
    visit("403dxn"); assert(worldGet(byTag("npc_kelborn")));
}
static void challenge(unsigned round) {
    useTag("npc_mandy_sarge");
    if (!round) { answer(2); expectStage("battle_circle",10); }
    answer(12);
    if (round==1) answer(23); // choose unarmed combat against Kex
    assert(world.unescapable && !conversation);
}
static void circle(unsigned loseAt) {
    const char *fighters[]={"npc_davrel","npc_kex","npc_tagren","npc_kelborn","npc_bralor"};
    if (loseAt>=3) scouts(false); else camp();
    for (unsigned i=0;i<COUNT(fighters);i++) {
        challenge(i);
        uint32_t opponent=byTag(fighters[i]);
        if (i==loseAt) {
            assert(effectsDamage(opponent,worldPC(),2000,FX_UNIVERSAL,0)>0);
            assert(world.objects[worldPC()].hp==1);
            worldEvent(opponent,WE_END_ROUND,worldPC()); settle();
            expectStage("battle_circle",20+10*i);
            assert(worldNumber("403DXN_Battle_Circle")== (int)i && !world.unescapable);
            return;
        }
        hit(opponent); settle();
        expectStage("battle_circle",i==4 ? 90 : 25+10*i);
        assert(worldNumber("403DXN_Battle_Circle")==1+(int)i && !world.unescapable);
    }
}
static void disqualify(void) {
    camp(); challenge(0);
    for (int i=0;i<2;i++) {
        if (i) { useTag("npc_mandy_sarge"); answer(12); }
        stepAt("wp_circle_fighter1a"); after(100); // leave the ring during a bout
        expectStage("battle_circle",i ? 91 : 20);
    }
    assert(worldLocal(byTag("npc_mandy_sarge"),42,true) && !world.unescapable);
}

static void deliverVisa(unsigned recipient,bool second) {
    static const char *actors[]={"terlyn","npc_gormo","tolas","npc_xaart","npc_sakarie"};
    static const int payment[]={0,500,2000,0,5000};
    const char *module=recipient==0 || recipient==2 ? "502ond" : "503ond";
    if (strcasecmp(world.module,module)) visit(module);
    if (recipient==4 && second) {
        recruit(0,"p_atton"); assert(membersJoin(0));
    }
    int before=world.credits;
    useTag(actors[recipient]);
    if (recipient==1) answer(2);
    if (recipient==3) answer(51,48,12,15);
    if (!second) expectStage("starportvisa",25);
    switch (recipient) {
    case 0: answer(20); break;
    case 1: answer(13,15); break;
    case 2: answer(7,9); break;
    case 3: answer(24,27); break;
    case 4:
        answer(24,27);
        if (second) answer(43); // Atton comments on Sakarie's offer.
        answer(31);
        break;
    }
    expectStage("starportvisa",second ? 91+recipient : 30+10*recipient);
    assert(!conversation && world.credits==before+payment[recipient]);
    assert(!held("pl_visa") && held("pl_visa_sliced")==!second);
}
static void visas(void) {
    fresh("501ond"); settle(); useTag("port_master"); answer(3,5,12,13);
    expectStage("starportvisa",10); assert(held("pc_visa"));
    // Each applicant gets a turn both first and second. Have Kiph convert
    // the bounty hunter's personal visa before giving out the two open ones.
    for (unsigned first=0;first<5;first++) {
        fresh("503ond"); settle(); world.credits=500;
        supply("pl_bh_visa",1); supply("pl_visa",1);
        useTag("bahima"); answer(13,4); useTag("kiph"); answer(8,15);
        assert(!world.credits && !held("pl_bh_visa") && held("pl_visa_sliced"));
        deliverVisa(first,false); deliverVisa((first+1)%5,true);
    }
}
static void anda(void) {
    fresh("502ond"); settle(); world.objects[worldPC()].skills[4]=20;
    recruit(7,"p_mira"); assert(membersJoin(7));
    backVaklu();
}
static void leadership(void) {
    anda(); visit("503ond");
    persuadeGelesi();
    visit("502ond"); useTag("g_riiken");
    if (restored) answer(55,56,58,60,63); else answer(57,58,60,62,65);
    expectStage("matter_leader",30); assert(worldNumber("502OND_Riiken_Talked")==1);
    world.objects[worldPC()].spells[0]|=1u<<6; // Affect Mind
    useTag("bostuco"); answer(2,8,10,11,24,16,18); expectStage("matter_leader",40);
    int before=world.credits;
    useTag("g_anda"); expectStage("matter_leader",99);
    assert(world.credits==before+7500 && !worldNumber("502OND_Captain_Killer"));
}
static void murderCaptains(void) {
    anda(); useTag("g_anda"); answer(52,53,23);
    assert(held("pl_iziz_security"));
    supply("g_i_progspike01",30); useTag("sec_term_quest"); answer(4,9,11,13,0);
    expectStage("matter_leader",20);
    assert(worldNumber("502OND_SkyRamp_Boom")==1 && worldNumber("502OND_Captain_Killer")==1);
    // Riiken only resumes his patrol after Dhagon has been released.
    anda(); worldSetNumber("502OND_Dhagon_Free",1); visit("512ond"); streetFight();
    stepAt("tr_rik_start"); answer(2,4,5);
    useTag("g_riiken"); answer(7); defeat("g_riiken"); after(200);
    expectStage("matter_leader",20); answer(1); // let the witness report the murder
    assert(worldNumber("512OND_Riiken_Patrol")==3);
    visit("502ond"); useTag("g_anda"); expectStage("matter_leader",90);
    assert(!conversation && world.credits>0);
}
static void investigation(bool supportVaklu) {
    if (supportVaklu) { leadership(); visit("501ond"); }
    else { fresh("501ond"); settle(); world.credits=25; }
    investigateIziz(supportVaklu);
}
static void returnToDxun(bool vaklu) {
    fresh("502ond"); worldSetNumber("500OND_DarkSide_Iziz",vaklu);
    recruit(4,"p_handmaiden"); recruit(1,"p_baodur"); recruit(9,"p_visas");
    recruit(6,"p_kreia"); recruit(2,"p_mand");
    recruit(8,"p_t3m4");
    worldSetNumber("403DXN_Camp_Visited",1); worldSetNumber("502OND_End_First",2);
    worldSetNumber("000_Jedi_Found",3); visit("003ebo");
    after(100);
    assert(conversation && !strcasecmp(game.dialogue,"t3kelbrn") && world.speaker==W_NPC+8);
    answer(restored ? 10 : 11,(vaklu ? 6 : 8)+!restored);
    expectStage("master_palace",vaklu ? 65 : 60);
    answer(restored ? 5 : 6);
    if (worldNumber("CUT_BAO_VS_MAND_1")) {
        assert(conversation && !strcasecmp(game.dialogue,"mand1"));
        chooseText("work together");
        if (conversation) chooseText("discussed any further");
    }
    visit("403dxn");
}
static void splitParty(bool vaklu) {
    assert(!strcasecmp(world.module,"403dxn"));
    if (vaklu) answer(83,108,106,103);
    else answer(16,78,membersSkill(worldPC(),3)>10 ? 33 : 32);
    expectStage("master_palace",vaklu ? 75 : 70);
    bool disciple=world.available&(1u<<11);
    answer(disciple ? 72 : 74,47,66,51,54); // lead Bao-Dur and Visas to the tomb
    assert(!strcasecmp(world.module,"410dxn") && worldNumber("500OND_Civil_War")==1);
    assert(worldNumber("403DXN_PARTY2_NPC1")== (disciple ? 11 : 4) && worldNumber("403DXN_PARTY2_NPC2")==1 &&
           worldNumber("403DXN_PARTY2_NPC3")==9);
}
static void (*logTomb)(const char *,const char *,int);
static unsigned warning, darkness;
static void recordTomb(const char *kind,const char *ref,int index) {
    logTomb(kind,ref,index);
    if (strcmp(kind,"entry")) return;
    if (!strcasecmp(ref,"exit")) {
        assert(index==9+(int)warning && world.speaker==W_NPC+9);
        ++warning;
    } else if (!strcasecmp(ref,"cnpc_dse")) {
        assert(index==2+(int)darkness && world.speaker==W_NPC+4);
        ++darkness;
    }
}
static void tomb(bool accept) {
    int leader=worldNumber("403DXN_PARTY2_NPC1");
    assert(world.partySize==3 && worldPC()==byTag(leader==11 ? "Disciple" : "Handmaiden"));
    assert(!worldNumber("003EBO_VISAS_ARRIVES")); // already among the tomb party
    logTomb=hooks.trace; hooks.trace=recordTomb; warning=darkness=0;
    stepAt("tr_exit");
    assert(warning==2 && worldDistance(position(worldPC()),position(byTag("From_403DXN")))<.1f);
    stepAt("tr_sensor_cv"); stepAt("tr_relay_conv"); answer(25);
    useTag("perim_sensor"); answer(1); // Bao-Dur's bypass code
    assert(worldLocal(byTag("perim_sensor"),31,true) && worldLocal(byTag("tr_stealth"),55,true));
    stepAt("tr_sith_camp"); defeat("sith_captain");
    if (accept) {
        game.scriptObject=worldPC();
        assert(worldTalkScript(NULL,"a_makejedi",(int32_t[5]){4},"",false));
        game.scriptObject=0;
        assert(world.objects[worldPC()].classes[1]==3);
    }
    stepAt("To_411"); assert(!strcasecmp(world.module,"411dxn")); answer(16,14,8);
    stepAt("tr_intro_dlg");
    if (accept) {
        stepAt("tr_mira_talk_4");
        assert(darkness==2 && worldLocal(byTag("tr_mira_talk_4"),45,true));
        assert(worldLocal(worldFind("tr_mira_talk_4",1,W_TRIGGER),50,true));
    } else {
        // k_411_enter removes both trigger volumes for a non-Jedi leader.
        assert(!darkness && worldFind("tr_mira_talk_4",0,W_TRIGGER)==W_INVALID);
    }
    hooks.trace=logTomb;
    stepAt("tr_beast_tamer");
    useTag(accept ? "anc_terminal_nw" : "anc_terminal"); answer(2,4);
    assert(world.objects[byTag("sarc_door")].flags&WF_OPEN);
    stepAt("tr_sar_cv"); after(80); stepAt("tr_ritual_sc_1"); stepAt("tr_ritual_sc_2");
    answer(7,10,12);
    if (accept) answer(20,21); else answer(25);
    assert(worldNumber("411DXN_Tempt")==1+accept && worldNumber("411DXN_Tempt_NPC")==leader);
    defeat("ritual_follower"); defeat("ritual_leader"); after(390);
    assert(worldLocal(byTag("exit_door"),46,true));
    stepAt("tr_leave_411"); answer(4); after(140);
    assert(!strcasecmp(world.module,"403dxn") && worldNumber("411DXN_Complete")==1);
    assert(world.partySize==1 && worldPC()==byTag("Player"));
}
static void siege(bool vaklu,bool acceptTemptation) {
    splitParty(vaklu); tomb(acceptTemptation);
    answer(97,104); // board Zuka's Basilisk, take Kreia and Mandalore
    assert(interaction.kind==REQ_PARTY && !strcasecmp(interaction.name,"a_to_iziz2"));
    assert(interaction.a==6 && interaction.b==-1 && !interaction.c);
    for (unsigned j=0;j<game.pending;++j) assert(game.requests[j].kind!=REQ_PARTY);
    assert(membersJoin(6) && membersJoin(2));
    assert(worldScript(interaction.name,interaction.actor,1,NULL)); settle();
    assert(!strcasecmp(world.module,"511ond"));
    if (vaklu) {
        defeat("ds_roy_soldier"); after(180); answer(2);
        defeat("ond_soldier_nter"); after(300);
        // k_511_hb clears friendly soldiers before the briefing, not our
        // active party. Mandalore's interjection makes reply 48 available.
        assert(byTag("Mand")==W_NPC+2 && byTag("Kreia")==W_NPC+6);
        assert(world.speaker==W_NPC+2);
        answer(48,46,5,6,12); // Tobin, then Vaklu's battle plan
        assert(worldLocal(byTag("To_504"),42,true));
    } else {
        answer(2); defeat("vak_soldier"); defeat("vak_soldier_melee");
    }
    stepAt("tr_cs_tal_3"); stepAt("To_504");
    assert(!strcasecmp(world.module,"504ond"));
    stepAt("tr_trooper1"); stepAt("tr_comm_message"); useTag("term_acc");
    if (!vaklu) answer(10);
    answer(2); assert(world.objects[byTag("ffield_lower")].flags&WF_OPEN);
    stepAt("tr_trooper2"); if (!vaklu) answer(3);
    stepAt("tr_trooper3");
    if (vaklu) {
        assert(world.objects[byTag("ffield_upper")].flags&WF_OPEN);
        stepAt("tr_officer_1"); stepAt("tr_officer_2"); stepAt("tr_officer_3");
    } else { answer(5); stepAt("tr_bost_2"); } // spare the surrendering squad
    stepAt("To_506");
    assert(!strcasecmp(world.module,"506ond") && worldNumber("500OND_Turret")==2);
}
static void palaceSecurity(bool override) {
    if (override) { fresh("506ond"); settle(); }
    else siege(false,false);
    useTag("tobin"); answer(39); expectStage("deadline",10);
    if (!override) { useTag("kadron"); answer(9,10,13); expectStage("deadline",20); }
    useTag("kiph"); answer(18,20,34);
    assert(!worldNumber("003EBO_VISAS_ARRIVES") && !strcasecmp(world.module,"506ond"));
    useTag("pl_termeast"); answer(11);
    if (override) {
        answer(19,10); // release the captive before going to Kadron
        startTalk("g_riiken","mp_riike"); answer(6);
        useTag("pl_termeast"); answer(11,15); expectStage("deadline",30);
        startTalk("kadron","ro_weed"); answer(9,10,17,19);
    } else answer(17);
    expectStage("deadline",40); assert(!conversation);
}
static void rebelSecurity(bool northFirst) {
    assert(!strcmp(world.module,"506ond"));
    useTag("tobin"); answer(14); expectStage("deadline",11);
    useTag("kiph"); answer(0);
    for (int i=0;i<2;i++) {
        bool north=northFirst!=(i!=0);
        if (north) { useTag("pl_termnorth"); answer(3,5); }
        else { useTag("pl_termeast"); answer(11,13); }
        expectStage("deadline",i ? 41 : north ? 21 : 31);
    }
    assert(world.objects[byTag("ff_outer")].flags&WF_OPEN);
}
static void throneRoom(bool vaklu) {
    if (vaklu) stepAt("tr_tobin_door");
    stepAt("tr_beast_attack"); defeat("drexl_boss"); waitFrames(80);
    answer(3); stepAt("tr_kavar_enter");
}
static void saveQueen(void) {
    int forms=worldNumber("G_PC_FORM");
    palaceSecurity(false);
    // The palace droids may still be attacking the party after the
    // security override. Kavar will not talk while they are pursuing us.
    for (uint32_t i=W_FIRST;i<world.count;++i) {
        WorldObject *d=worldGet(i);
        if (d && !strcasecmp(d->tag,"mil_droid_mk2_nr") && d->hp>0 && worldReputation(i,worldPC())<=10)
            hit(i);
    }
    settle();
    throneRoom(false);
    // Kavar's scripted strikes leave the two guards at one hit point.
    // Finish them before asking him about the other Masters.
    defeat("va_sold_hvyThrone2");
    useTag("kavar"); answer(94); expectStage("LostJedi",53);
    stepAt("tr_royal_battle");
    answer(restored?92:93,restored?94:95);
    hit(byTag("vaklu")); settle(); waitFrames(120); expectStage("deadline",90);
    if (restored) answer(60,64,67); else answer(61,65,68);
    after(100); assert(worldNumber("500OND_Civil_War")==2);
    // Vaklu's troops turn hostile during the throne-room battle.
    for (uint32_t i=W_FIRST;i<world.count;++i) {
        WorldObject *o=worldGet(i);
        if (o && !strcasecmp(o->tag,"v_troop") && o->hp>0 && worldReputation(i,worldPC())<=10)
            hit(i);
    }
    settle();
    useTag("kavar"); answer(12);
    // Kavar's final question is unlocked by the holovid in TSLRCM and
    // by asking why the Masters chose Telos in the original dialogue.
    if (restored) answer(17); else answer(73,79,81,84);
    answer(13); after(200); expectStage("master_palace",90);
    expectStage("LostJedi",57);
    assert(worldNumber("000_Jedi_Found")==4 && worldNumber("G_PC_FORM")==forms+1);
    assert(!strcasecmp(world.module,"401dxn") && worldNumber("506OND_End")==1);
    answer(5); assert(!conversation);
}
static void deposeQueen(bool acceptTemptation) {
    int forms=worldNumber("G_PC_FORM");
    siege(true,acceptTemptation); rebelSecurity(true); throneRoom(true); after(260);
    if (restored) {
        answer(29,27,12); hit(byTag("kavar")); settle(); after(120);
    } else answer(143);
    answer(105,109,112); after(200);
    hit(byTag("kavar")); settle(); after(200);
    // TSLRCM duplicates these replies for each form Kavar can teach.
    chooseText("fine teacher, Kavar"); chooseText("techniques are so easily learned");
    after(100); hit(byTag("kavar")); settle(); after(200);
    answer(restored?116:117,restored?119:125); after(240);
    assert(worldNumber("000_Jedi_Killed")==1 && worldNumber("G_PC_FORM")==forms+1);
    expectStage("LostJedi",55);
    stepAt("tr_royal_battle"); answer(restored?87:88); after(120);
    defeat("talia"); after(200);
    expectStage("master_palace",95); expectStage("deadline",91);
    assert(worldNumber("500OND_Civil_War")==3);
    int before=world.credits; answer(restored?32:33); after(200);
    assert(world.credits==before+10000 && !strcasecmp(world.module,"401dxn"));
    assert(worldNumber("506OND_End")==2 && worldNumber("000_Jedi_Found")==4);
    answer(4); assert(!conversation);
}
void civilWar(void) {
    assert(worldNumber("403DXN_Second_Visit")==1 && worldNumber("000_Jedi_Found")==3);
    bool vaklu=worldNumber("500OND_DarkSide_Iziz");
    expectStage("master_palace",vaklu ? 65 : 60);
    flyTo(1);
    stepAt("tr_leave_ebonhawk");
    assert(interaction.kind==REQ_PARTY && !strcasecmp(interaction.name,"check_party_gui"));
    assert(membersJoin(8));
    assert(worldScript(interaction.name,interaction.actor,1,NULL));
    after(100); assert(!strcmp(world.module,"401dxn"));
    useTag("man_guide"); chooseText("Let's go to your camp");
    if (vaklu) deposeQueen(false);
    else saveQueen();
    stepAt("to_ebonhawk_custom"); aboard();
}

void dxunCases(void) {
    passage(false); passage(true);
    kumus(70); kumus(80); kumus(60); kumus(65);
    scouts(true);
    for (unsigned lost=0;lost<=5;lost++) circle(lost);
    disqualify(); visas(); murderCaptains();
    investigation(false); investigation(true);
    palaceSecurity(true);
    fresh("502ond"); worldSetNumber("500OND_DarkSide_Iziz",1); visit("506ond"); rebelSecurity(false);
    returnToDxun(false); saveQueen();
    returnToDxun(true); deposeQueen(true);
}
