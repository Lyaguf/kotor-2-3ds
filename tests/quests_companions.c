#include "paths.h"
#include "telos_course.h"

// Several cutscenes have long runs of first replies, interrupted by decisions.
static void first(unsigned count) {
    while (count--) choose(0);
}

static uint32_t actor(const char *ref) {
    uint32_t id=worldSpawn(ref,W_CREATURE,position(worldPC()),0,1);
    assert(worldGet(id));
    return id;
}

static uint32_t bring(const char *ref) {
    uint32_t id=worldSpawn(ref,W_ITEM,position(worldPC()),worldPC(),1);
    assert(worldGet(id) && world.objects[id].owner==worldPC());
    return id;
}

static void arrive(const char *module) {
    warp(module,NULL);
    settle();
}

static void attonHistory(void) {
    // Atton can start Galactic History at his cell instead of during the flight.
    useTag("Atton");
    chooseText("facility's deserted");
    chooseText("bounty on captured Jedi");
    chooseText("Not many Jedi left");
    chooseText("a war between Jedi");
    expectStage("GalacticHistory",10);
    chooseText("What happened between Revan");
    chooseText("rumors I heard");
    chooseText("Revan lived for battle");
    chooseText("Enough history");
    chooseText("facility seems abandoned");
    chooseText("How can you help");
    chooseText("some plan for getting out");
    chooseText("I'll let you out");
    chooseText("All right, let's go");
    chooseText("What's wrong");
    chooseText("on purpose");
    chooseText("anything else we can do");
    chooseText("reach someone on the comm");
    assert(!conversation && worldNumber("101PER_Revan_End")==1 && worldNumber("101PER_Revan_Sex")==1);
}

static void (*logEvent)(const char *,const char *,int);
static unsigned flashbacks;
static void record(const char *event,const char *name,int value) {
    logEvent(event,name,value);
    if (!strcmp(event,"request") && value==REQ_MOVIE && !strcasecmp(name,"KreMov01")) {
        assert(worldNumber("000_Kreia_Movie")==2);
        ++flashbacks;
    }
}
static void past(int influence) {
    world.influence[6]=influence;
    useTag("Kreia");
    chooseText("need some answers"); chooseText("are you a Jedi, a Sith");
    chooseText("more cryptic words");
    if (influence==50) {
        assert(!flashbacks && !worldNumber("000_Kreia_Movie"));
        chooseText("Never mind. I'll be going");
    } else {
        chooseText(influence<50 ? "Then what happened" : "wish to hear the story");
        assert(flashbacks==1 && worldNumber("000_Kreia_Movie")==1);
        chooseText("I need more than that"); chooseText("Never mind. I'll be going");
    }
    assert(!conversation && !game.pending);
}
static void mentor(bool accept) {
    fresh("101per"); settle();
    if (!accept) attonHistory();
    worldSetNumber("101PER_Sion_Arrives",1);
    actor("p_kreia");
    // The PC script grants feat 205, not an entry in the unused ForceChain category.
    assert(!membersFeat(worldPC(),205));
    startTalk("Kreia","101kreia");
    chooseText("Then let's go");
    assert(membersFeat(worldPC(),205));
    chooseText("Kreia has joined");
    assert(!conversation && (world.available & (1u<<6)));
    assert(worldNumber("101PER_Kreia_Joined")==1);

    // Burst of Speed is in Kreia's starting spell list. The bond should
    // share its benefits, not its cost, until the same duration expires.
    uint32_t kreia=W_NPC+6;
    assert(membersInParty(kreia));
    int fp=world.objects[W_EXILE].fp, casterFP=world.objects[kreia].fp;
    assert(effectsCast(kreia,8,kreia));
    assert(world.objects[W_EXILE].fp==fp && world.objects[kreia].fp<casterFP);
    assert(effectsModifier(kreia,FX_MOVEMENT,-1,W_INVALID)==99);
    assert(effectsModifier(W_EXILE,FX_MOVEMENT,-1,W_INVALID)==99);
    assert(effectsModifier(W_EXILE,FX_AC,-1,W_INVALID)==2);
    effectsTick(36);
    assert(!effectsModifier(kreia,FX_MOVEMENT,-1,W_INVALID));
    assert(!effectsModifier(W_EXILE,FX_MOVEMENT,-1,W_INVALID));

    // The automatic escape sequence requires the three rescued companions
    // in the roster. A loose Atton in the cockpit is not a recruited Atton.
    NcsValue args[]={{.type='i',.i=8},{.type='s',.s="p_t3m4"}},result={0};
    assert(membersAction(worldPC(),697,args,2,&result) && result.i);
    if (!(world.available&1)) {
        args[0].i=0; args[1].s="p_atton";
        assert(membersAction(worldPC(),697,args,2,&result) && result.i);
    }
    arrive("003ebo");
    assert(worldNumber("CUT_FIRST_ATTON"));
    waitFrames(160); settle();
    chooseText("Just do your best");
    chooseText(accept ? "someone might still" : "don't have any choice");
    assert(worldNumber("106PER_Peragus_End")==!accept);
    expectStage("GalacticHistory",10);
    assert(worldNumber("003EBO_Atton_Talk")==3);
    chooseText("None of this interests me");
    chooseText("I'll go check on her, then");
    assert(world.influence[6]==50);
    setTelosCourse(accept);
    // Before the Academy escape k_hen_kreiadlg routes to 003Kreia,
    // not the recurring companion dialogue with the flashback.
    worldSetNumber("262TEL_Escape_Telos",1);
    logEvent=hooks.trace; hooks.trace=record; flashbacks=0;
    past(50); past(accept ? 90 : 10);
}

static void rebuild(unsigned a,unsigned b,unsigned c,unsigned d) {
    // Order matters: a_hk47jrl reports the last part fitted, not just the set.
    // Indices follow the PC item templates: processor, chassis, control, vocabulator.
    static const char *const parts[]={"hkpart01","hkpart02","hkpart03","hkpart04"};
    static const char *const flags[]={"000_HK_Processor","000_HK_Chassis","000_HK_Control_C","000_HK_Vocab"};
    static const char *const replies[]={"processor","damaged chassis","control cluster","vocabulator"};
    static const int single[]={31,32,33,30};
    // [first][second]. Control then vocabulator uses the padded global name.
    static const int pair[][4]={{0,44,47,50},{41,0,46,51},{42,45,0,49},{40,43,48,0}};
    // [part still missing][third part fitted]
    static const int triple[][4]={{0,63,66,69},{60,0,67,70},{61,64,0,71},{62,65,68,0}};
    unsigned order[]={a,b,c,d};
    int stages[]={single[a],pair[a][b],triple[d][c],80};
    uint32_t items[4];
    fresh("003ebo"); settle();
    for (unsigned i=0;i<4;i++) items[i]=bring(parts[i]);
    uint32_t package=bring("hkpart05");
    useTag("DrdParts");
    expectStage("RebuildHK47",10);
    chooseText("Diagnose");
    expectStage("RebuildHK47",20);
    chooseText("Download");
    assert(worldGet(package) && !worldNumber("000_HK_Total_Parts"));
    chooseText("Step away");
    useTag("DrdParts");
    expectStage("RebuildHK47",20);
    for (int i=0;i<4;i++) {
        unsigned part=order[i];
        chooseText(replies[part]);
        expectStage("RebuildHK47",stages[i]);
        assert(!worldGet(items[part]) && worldNumber(flags[part])==1);
        assert(worldNumber("000_HK_Total_Parts")==i+1);
    }
    assert(worldNumber("000_HK_Alive")==2);
    chooseText("droids that have attacked me");
    chooseText("an assassin droid?");
    chooseText("ready to serve me");
    chooseText("joined your party");
    assert(!conversation && (world.available & (1u<<5)));
    assert(worldGet(W_NPC+5) && !worldGet(worldFind("DrdParts",0,0)));
    // A neutral Exile gets the normal service menu. The following influence
    // exchange belongs to HK's one-time reaction below 25 alignment.
    useTag("HK47");
    assert(!worldNumber("000_HK47_Dark_React"));
    chooseText("Nothing, never mind");
    worldSetNumber("000_Event_Movie",1);
    membersAlignment(-30);
    useTag("HK47");
    assert(worldNumber("000_HK47_Dark_React")==1);
    chooseText("why is that");
    bool encourage=a<b;
    chooseText(encourage ? "Stick with me" : "not proud of my actions");
    chooseText("heard enough");
    assert(!conversation && world.influence[5]==(encourage ? 58 : 42));
    assert(world.objects[worldPC()].alignment==(encourage ? 19 : 21));

    // Retry the same package on the now-functional party member.
    WorldObject *hk=worldGet(W_NPC+5);
    int awareness=hk->skills[3], wisdom=hk->stats[4], will=hk->saves[2];
    useTag("HK47");
    chooseText("new upgrade part");
    chooseText("Install HK Protocol");
    assert(!worldGet(package));
    first(4);
    chooseText("gained a bonus");
    chooseText("Nothing, never mind");
    assert(!conversation && membersJoin(5));
    assert(hk->stats[4]==wisdom+1 && hk->saves[2]==will+2);
    // a_hk_skill awards two successive +2 Awareness bonuses.
    assert(hk->skills[3]==awareness+4);
}

static void trial(bool help) {
    fresh("262tel"); settle();
    chooseText("we mean no harm");
    useTag("Atris");
    first(2);
    chooseText("not here to debate");
    chooseText("looking for my ship");
    first(8);
    if (help) {
        chooseText("offer you my help");
        choose(0);
        chooseText("I will see what I can do");
    } else {
        chooseText("just want my ship back");
        chooseText("No arguments");
    }
    expectStage("LostJedi",help ? 25 : 20);
    assert(!conversation && worldNumber("262TEL_Atris_Response")== (help ? 2 : 1));
    if (!help) return;

    arrive("950cor");
    actor("p_atton"); actor("p_kreia"); actor("p_t3m4"); actor("p_baodur");
    startTalk("Atton","holorec");
    expectStage("LostJedi",30);
    first(8);
    chooseText("Atris has a list");
    first(2);
    assert(!conversation && !strcasecmp(world.module,"003ebo"));
    assert(worldNumber("262TEL_Escape_Telos")==1);
    expectStage("LostJedi",30);
}

static void damageTo(uint32_t id,int hp) {
    int damage=world.objects[id].hp-hp;
    assert(damage>0 && effectsDamage(worldPC(),id,damage,FX_UNIVERSAL,0)>0);
    settle();
}

// Native damage events interrupt each duel for the master's form, then
// dispatch a_master_kill from lrn_form on the second near-lethal blow.
static void duel(uint32_t id,const char *dead,int stage) {
    assert(!conversation && worldNumber("000_Jedi_Found")==1);
    damageTo(id,3);
    first(2);
    if (restored && stage==55) {
        // Vaklu's audience with Kavar interrupts the restored throne fight.
        first(2); chooseText("Now we fight");
    }
    assert(!conversation && worldNumber("G_PC_FORM")==1);
    damageTo(id,1);
    expectStage("LostJedi",stage);
    assert(worldNumber(dead)==1 && worldNumber("000_Jedi_Killed")==1);
    first(2);
    assert(!conversation && worldNumber("000_Master_Kreia")==1);
}

static void narShaddaa(bool fight) {
    fresh("303nar"); settle();
    worldSetNumber("304NAR_Visquis_Meet",1);
    actor("npc_vrook002");
    useTag("Zezkaiel");
    expectStage("LostJedi",40);
    assert(!conversation && worldNumber("304NAR_Visquis_Meet")==2);
    // The first Zez-Kai Ell leaves for the Jekk'Jekk Tarr. Meet him on his return.
    uint32_t zez=actor("npc_vrook002");
    useTag("Zezkaiel");
    chooseText("questions I want answered");
    if (fight) {
        chooseText("Prepare to die");
        duel(zez,"000_ZezKaiEll_Dead",43);
    } else {
        chooseText("Why are you on Nar Shaddaa");
        chooseText("What happens now");
        first(3);
        expectStage("LostJedi",45);
        assert(!conversation && worldNumber("G_PC_FORM")==1);
        assert(worldNumber("000_Jedi_Found")==1 && !worldNumber("000_ZezKaiEll_Dead"));
    }
}

static void onderon(bool fight) {
    fresh("503ond"); settle();
    actor("p_mand"); actor("p_kreia");
    actor("npc_kavar"); useTag("kavar");
    expectStage("LostJedi",50);
    first(3);
    assert(!conversation && worldNumber("503OND_Tobin_Battle")==1);
    arrive("506ond");
    uint32_t kavar=byTag("kavar");
    if (fight) {
        worldSetNumber("500OND_DarkSide_Iziz",1);
        useTag("kavar");
        first(restored ? 2 : 3);
        chooseText("Enough talk");
        if (!restored) first(2);
        duel(kavar,"000_Kavar_Dead",55);
    } else {
        useTag("kavar");
        expectStage("LostJedi",53);
        chooseText("Jedi Council");
        assert(!conversation);
        // Palace battle resolved on Talia's side.
        worldSetLocal(kavar,55,true,1);
        useTag("kavar");
        expectStage("LostJedi",57);
        chooseText("I have questions");
        if (restored) {
            chooseText("holo-recording");
            choose(0);
        } else first(6);
        chooseText("answered all my questions");
        assert(!conversation && worldNumber("G_PC_FORM")==1);
        assert(worldNumber("000_Jedi_Found")==1 && !worldNumber("000_Kavar_Dead"));
    }
}

static void fallenVrook(void) {
    fresh("604dan"); settle();
    uint32_t vrook=actor("npc_vrook");
    worldSetLocal(vrook,50,true,1); // sided with the mercenaries at the cage
    startTalk("npc_vrook","vrook");
    chooseText("Enough talk");
    damageTo(vrook,1);
    expectStage("LostJedi",70);
    assert(worldNumber("604DAN_Vrook_Status")==4);
    assert(!conversation && !worldNumber("604DAN_PC_Crystal"));
    arrive("602dan");
    worldSetNumber("601DAN_Side",2);
    vrook=actor("npc_vrook");
    useTag("npc_vrook");
    chooseText("too long, old man");
    duel(vrook,"000_Vrook_Dead",75);
}

static void vash(void) {
    stepAt("tr_vash");
    expectStage("LostJedi",60);
    choose(0);
    assert(!conversation && worldNumber("702KOR_Vash")==1 && worldNumber("000_Jedi_Found")==1);
    useTag("vash_container");
    expectStage("LightsaberQuest",20);
}

static void saber(bool doubleBlade,const char *crystal,const char *color,const char *weapon) {
    // Vanilla Bao-Dur offers the quest before the first part; TSLRCM's offer
    // acknowledges the energy cell already obtained.
    fresh(restored ? "702kor" : "003ebo"); settle();
    if (restored) { vash(); arrive("003ebo"); }
    actor("p_baodur");
    startTalk("BaoDur","baosaber");
    first(4);
    expectStage("LightsaberQuest",restored ? 25 : 10);
    assert(!conversation);
    if (!restored) { arrive("702kor"); vash(); }
    assert(world.objects[byTag("lspart01")].owner==worldPC());

    arrive("604dan");
    actor("npc_vrook"); startTalk("npc_vrook","vrook");
    first(3);
    expectStage("LostJedi",73);
    assert(!conversation && worldNumber("604DAN_Vrook_Status")==3);
    arrive("602dan");
    worldSetNumber("601DAN_Side",1);
    worldSetNumber("602DAN_End",1);
    actor("npc_vrook"); useTag("npc_vrook");
    expectStage("LostJedi",77);
    expectStage("LightsaberQuest",30);
    chooseText("I'll be going now");
    assert(!conversation && worldNumber("000_Jedi_Found")==2 && worldNumber("G_PC_FORM")==1);
    assert(world.objects[byTag("lspart02")].owner==worldPC());

    arrive("512ond");
    actor("npc_dhagon"); startTalk("dhagon","dhagon");
    expectStage("LightsaberQuest",40);
    chooseText("in touch with someone"); first(3);
    assert(!conversation && world.objects[byTag("lspart03")].owner==worldPC());
    arrive("003ebo");
    actor("p_baodur");
    uint32_t gem=crystal ? bring(crystal) : 0;
    // Keep the dark opening covered as well as a neutral Exile's greeting.
    if (doubleBlade) membersAlignment(-45);
    useTag("BaoDur");
    if (doubleBlade) {
        assert(worldNumber("000_BAO_CLAWS"));
        first(3);
    } else {
        assert(!worldNumber("000_BAO_CLAWS"));
        chooseText("I just wanted to talk");
    }
    chooseText("all the lightsaber parts");
    chooseText(doubleBlade ? "Double-bladed" : "One-handed");
    if (crystal) chooseText(color);
    expectStage("LightsaberQuest",50);
    assert(!conversation && worldNumber("000_Lightsaber_Built")==1);
    assert(world.objects[byTag(weapon)].owner==worldPC());
    assert(!worldGet(gem) && !worldGet(worldFind("lspart01",0,W_ITEM)));
    assert(!worldGet(worldFind("lspart02",0,W_ITEM)) && !worldGet(worldFind("lspart03",0,W_ITEM)));
}

static void council(unsigned mask,unsigned last) {
    // IDs in 000_Last_Jedi_Kill are one-based, in this order.
    static const char *const names[]={"Zezkaiell","Vrook","Kavar"};
    static const char *const dead[]={"000_ZezKaiEll_Dead","000_Vrook_Dead","000_Kavar_Dead"};
    int killed=0;
    fresh("003ebo"); settle();
    actor("p_kreia");
    worldSetNumber("262TEL_Escape_Telos",1);
    worldSetNumber("000_Jedi_Found",4);
    worldSetNumber("000_Event_Movie",1); // Visas encounter precedes the rebuilt council.
    NcsValue visas[]={{.type='i',.i=9},{.type='s',.s="p_visas"}},added={0};
    assert(membersAction(worldPC(),697,visas,2,&added) && added.i);
    for (unsigned i=0;i<COUNT(dead);++i) if (mask&(1u<<i)) {
        worldSetNumber(dead[i],1);
        ++killed;
    }
    if (killed) {
        worldSetNumber("000_Jedi_Killed",killed);
        worldSetNumber("000_Last_Jedi_Kill",last);
    }
    useTag("Kreia");
    if (killed) first(2);
    expectStage("LostJedi",killed ? 85 : 80);
    assert(!conversation);
    arrive("650dan");
    stepAt("KreiaArrive");
    if (killed!=3 || !restored) chooseText("return shortly");
    // TSLRCM exchanges vanilla's journal numbers for the two dark endings.
    if (!killed) {
        expectStage("LostJedi",99);
        chooseText("must ally"); first(11);
        chooseText("submit to this punishment");
    } else if (killed<3) {
        choose(0);
        for (int i=2;i>=0;--i) if (!(mask&(1u<<i))) {
            uint32_t master=byTag(names[i]);
            assert(world.objects[master].flags&WF_HOSTILE);
            damageTo(master,0);
            assert(worldNumber(dead[i]));
        }
        expectStage("LostJedi",restored ? 90 : 95);
        first(restored ? 14 : 9);
    } else {
        expectStage("LostJedi",restored ? 95 : 90);
        first(restored ? 15 : 10);
    }
    assert(worldNumber("650DAN_006EBO_Trans")==1);
    // Depending on the survivors, the last duel can leave the Exile
    // already inside the departure trigger when the cutscene ends.
    if (!strcasecmp(world.module,"650dan")) {
        assert(!conversation);
        stepAt("Trans006EBO");
    }
    assert(!strcasecmp(world.module,"006ebo"));
    chooseText("Where is Kreia");
    chooseText("Where are they taking her");
    chooseText("A Sith?");
    chooseText("we're going to Telos");
    assert(!conversation && worldNumber("003EBO_Background")==5);
}

static void saberColors(void) {
    static const struct { const char *gem,*color,*single,*dual; } colors[]={
        {NULL,NULL,"g_w_lghtsbr03","g_w_dblsbr003"},
        {"u_l_colo_01","Blue","g_w_lghtsbr01","g_w_dblsbr001"},
        {"u_l_colo_02","Green","g_w_lghtsbr03","g_w_dblsbr003"},
        {"u_l_colo_03","Yellow","g_w_lghtsbr04","g_w_dblsbr004"},
        {"u_l_colo_04","Red","g_w_lghtsbr02","g_w_dblsbr002"},
        {"u_l_colo_05","Violet","g_w_lghtsbr05","g_w_dblsbr005"},
        {"u_l_colo_07","Silver","g_w_lghtsbr09","g_w_dblsbr009"},
        {"u_l_colo_08","Orange","g_w_lghtsbr08","g_w_dblsbr008"},
        {"u_l_colo_09","Viridian","g_w_lghtsbr11","g_w_dblsbr011"},
        // Only restored baodur.dlg contains these replies.
        {"u_l_colo_06","Cyan","g_w_lghtsbr10","g_w_dblsbr010"},
        {"u_l_colo_10","Bronze","g_w_lghtsbr07","g_w_dblsbr007"}
    };
    for (unsigned i=0;i<COUNT(colors)-(restored ? 0 : 2);i++) {
        saber(false,colors[i].gem,colors[i].color,colors[i].single);
        saber(true,colors[i].gem,colors[i].color,colors[i].dual);
    }
}

void cases(void) {
    mentor(true); mentor(false);
    trial(false); trial(true);
    narShaddaa(false); narShaddaa(true);
    onderon(false); onderon(true);
    fallenVrook();
    saberColors();
    council(0,0);
    for (unsigned mask=1;mask<8;++mask)
        for (unsigned i=0;i<3;++i) if (mask&(1u<<i)) council(mask,i+1);
    for (unsigned a=0;a<4;a++) for (unsigned b=0;b<4;b++) if (a!=b)
        for (unsigned c=0;c<4;c++) if (c!=a && c!=b) rebuild(a,b,c,6-a-b-c);
}
