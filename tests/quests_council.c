#include "voyage.h"

// Observe the ordered movie requests while retaining the driver's fault handler.
static void (*logEvent)(const char *,const char *,int);
static unsigned films;
static bool toFactory,kreia,holocrons;
enum Route { ONASI, CEDE, HANDMAIDEN, HANDMAIDEN_LETHAL };
static int admiral;
static void record(const char *kind,const char *ref,int value) {
    logEvent(kind,ref,value);
    if (!strcmp(kind,"entry")) {
        if (!strcasecmp(ref,"discadm") && (value==1 || value==4)) admiral=value;
        if (!strcasecmp(ref,"kreatris")) kreia=true;
        if (!strcasecmp(ref,"atrend4")) holocrons=true;
    }
    if (strcmp(kind,"request") || value!=REQ_MOVIE) return;
    static const char *const stock[]={"DanMov02","TelMov15","MalMov02","MalMov01b"};
    static const char *const mod[]={"DanMov02","HypMov01","TelMov15","TelMov14","MalMov02","MalMov01b"};
    assert(films<(restored ? COUNT(mod) : COUNT(stock)));
    const char *expected=toFactory && films==COUNT(mod)-1 ? "TelMov04" :
                         restored ? mod[films] : stock[films];
    assert(!strcasecmp(ref,expected));
    ++films;
}

static void available(int npc,const char *ref) {
    NcsValue args[]={{.type='i',.i=npc},{.type='s',.s=ref}},result={.type='i'};
    assert(engineAction(NULL,worldPC(),697,args,2,&result) && result.i);
}
static void duel(void) {
    uint32_t atris=byTag("Atris");
    assert(!conversation && (world.objects[atris].flags&WF_HOSTILE));
    assert(effectsDamage(worldPC(),atris,10000,FX_UNIVERSAL,0)>0); settle();
}

static void setup(bool male,bool cede,bool factory) {
    prologue(!male); settle(); chooseText("Skip the Prologue");
    assert(!strcasecmp(world.module,"101per") && worldNumber("000_PLAYER_GENDER")==male);
    warp("003ebo",NULL); settle();
    worldSetNumber("262TEL_Escape_Telos",1);
    worldSetNumber("000_Jedi_Found",4);
    worldSetNumber("000_Event_Movie",1);
    worldSetNumber("101PER_Revan_End",cede);
    available(0,"p_atton"); available(9,"p_visas");
    if (male) available(4,"p_handmaiden");
    else available(11,"p_disciple");
    // The interrogation aboard the Hawk can already have located the factory.
    if (restored) {
        available(5,"p_hk47");
        if (factory) worldSetNumber("262TEL_HK_Factory",1);
    }
    warp("650dan",NULL); settle();
}

static void enclave(bool male,bool factory) {
    assert(!strcmp(world.module,"650dan") && worldNumber("000_Jedi_Found")==4);
    logEvent=hooks.trace; hooks.trace=record;
    films=0; admiral=0; kreia=holocrons=false; toFactory=factory;
    stepAt("KreiaArrive"); chooseText("return shortly");
    if (worldNumber("000_Kavar_Dead")) {
        assert(worldNumber("000_Jedi_Killed")==1 && worldNumber("000_Last_Jedi_Kill")==3);
        choose(0);
        const char *const survivors[]={"Vrook","Zezkaiell"};
        for (unsigned i=0;i<COUNT(survivors);i++) {
            uint32_t master=byTag(survivors[i]);
            assert(world.objects[master].flags&WF_HOSTILE);
            assert(effectsDamage(worldPC(),master,world.objects[master].hp,FX_UNIVERSAL,0)>0);
            settle();
        }
        assert(worldNumber("000_Vrook_Dead") && worldNumber("000_ZezKaiEll_Dead"));
        expectStage("LostJedi",restored ? 90 : 95);
        for (int i=0;i<(restored ? 14 : 9);++i) choose(0);
    } else {
        expectStage("LostJedi",99);
        chooseText("must ally");
        for (int i=0;i<10;++i) choose(0);
        // With the Disciple recruited, TSLRCM skips the player's reply to Vrook.
        if (!restored || male) chooseText("What do you mean");
        chooseText("submit to this punishment");
    }
    assert(worldNumber("650DAN_006EBO_Trans")==1);
    if (!strcmp(world.module,"650dan")) stepAt("Trans006EBO");
    assert(!strcmp(world.module,"006ebo"));
}

static void departure(bool male) {
    chooseText("Where is Kreia");
    if (male) {
        chooseText("Why does she think"); chooseText("They're going to Telos");
    } else chooseText("Where are they taking her");
    chooseText("A Sith?"); chooseText("we're going to Telos");
    assert(conversation && !strcasecmp(game.dialogue,male ? "visasend" : "discend"));
    if (male) chooseText("I don't want to talk about it");
    else {
        chooseText("I fear I have been influencing"); chooseText("Why are you following");
        chooseText("But how do you know"); chooseText("a wound in the Force");
    }
    assert(!strcmp(world.module,"262tel") && kreia && films==(restored ? 3u : 2u));
    waitFrames(140); settle(); // a_kreatris delays the handoff to the party.
}

static void sisters(bool lethal) {
    assert(worldPC()==W_NPC+4);
    chooseText(lethal ? "If you stand in my way" : "I will not fight you");
    // Stock plays the whole fight as a cutscene. TSLRCM hands control back
    // to the Handmaiden and counts deaths and incapacitations separately.
    if (restored) {
        chooseText("To stop your sisters");
        assert(!conversation && worldPC()==W_NPC+4);
        for (unsigned i=W_FIRST;i<world.count;++i) {
            WorldObject *s=worldGet(i);
            if (!s || s->type!=W_CREATURE || strncasecmp(s->tag,"Sister",6)) continue;
            assert(s->flags&WF_HOSTILE);
            assert(effectsDamage(worldPC(),i,lethal ? s->hp : s->hp-1,FX_UNIVERSAL,0)>0);
        }
        assert(worldNumber("262_Sis_Dead")==(lethal ? 5 : 0));
        assert(worldNumber("262TEL_Sis_Stun")==(lethal ? 0 : 5));
    }
    waitFrames(100); settle(); // the sisters' defeat queues Atrend1
    duel(); waitFrames(80); settle();
    assert(worldPC()==W_EXILE);
    chooseText("Do not harm her"); chooseText("Surrender, Atris");
    duel(); waitFrames(140); settle(); // Atris retreats to the holocrons
}

static void council(enum Route route,bool factory) {
    bool male=route==HANDMAIDEN || route==HANDMAIDEN_LETHAL;
    enclave(male,factory);
    departure(male);
    assert(admiral==(restored && !male ? (route==CEDE ? 4 : 1) : 0));
    if (male) sisters(route==HANDMAIDEN_LETHAL);
    assert(!conversation && worldPC()==W_EXILE);
    stepAt("tr_atrend3"); waitFrames(100); settle();
    chooseText("Atris, you must be stopped"); chooseText("I've heard enough");
    duel();
    chooseText("helpless opponent"); chooseText("greater problems");
    chooseText("where the Sith are striking"); chooseText("Is that where Kreia");
    chooseText("this matter is finished"); chooseText("turn away from it");
    if (male) {
        chooseText("I came as quickly"); chooseText("Are you all right");
        chooseText("focus on the next battle"); chooseText("good to hear your name");
    }
    assert(worldNumber("GBL_MAIN_SITH_LORD")==3);
    assert(worldNumber("262TEL_Atris_End")==2 && holocrons==restored);
    assert(films==(restored ? 6u : 4u));
    hooks.trace=logEvent;
    assert(!strcmp(world.module,factory ? "232tel" : "221tel"));
    if (factory) {
        waitFrames(180); settle(); // 232TEL swaps in HK-47 and unlocks the factory
        assert(worldPC()==W_NPC+5 && !(world.objects[byTag("d_hk")].flags&WF_LOCKED));
        useTag("d_hk");
        assert(!strcmp(world.module,"298tel") && worldPC()==W_NPC+5);
        expectStage("telosfactory",10);
    } else {
        assert(worldPC()==W_EXILE);
        chooseText("How did this happen"); chooseText("no fuel"); chooseText("get to the Ravager");
        assert(!conversation);
    }
}
void reconvene(void) {
    council(worldNumber("000_PLAYER_GENDER") ? HANDMAIDEN :
            worldNumber("101PER_Revan_End") ? CEDE : ONASI,worldNumber("262TEL_HK_Factory")==1);
}

static void branch(enum Route route,bool factory) {
    setup(route==HANDMAIDEN || route==HANDMAIDEN_LETHAL,route==CEDE,factory);
    council(route,factory);
}

void councilCases(void) {
    branch(ONASI,false);
    branch(HANDMAIDEN,false);
    if (restored) {
        branch(CEDE,true);
        branch(HANDMAIDEN_LETHAL,true);
    }
}
