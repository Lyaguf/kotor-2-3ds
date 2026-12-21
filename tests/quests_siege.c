#include "paths.h"

// 603DAN reuses the 601DAN area name, not its GIT. Neither edition places
// newgeneric001 (tr_battle_begin) here. The only dialogue is movie_term.
static void terminal(bool transition) {
    if (transition) {
        // Isolated transition test: the installed a_load603 has no callers.
        fresh("601dan");
        useTag("npc_dillan"); chooseText("I'll be going");
        assert(worldScript("a_load603",worldPC(),0,NULL)); settle();
    } else fresh("603dan");
    assert(!strcasecmp(world.module,"603dan"));
    assert(worldFind("tr_battle_begin",0,0)==W_INVALID);
    useTag("movieterm");
    assert(conversation && !strcasecmp(game.dialogue,"movie_term"));
}

static void minefield(const char *choice,int casualties) {
    terminal(false); chooseText("minefield movie"); chooseText(choice);
    int dead=0;
    for (unsigned i=0;i<3;i++) {
        WorldObject *merc=worldGet(worldFind("mine_merc",i,W_CREATURE));
        assert(merc);
        if (merc->hp==0) dead++;
    }
    assert(!conversation && dead==casualties);
}

static void turrets(bool sabotage) {
    terminal(false); chooseText("turret movie"); chooseText(sabotage?"sabotaged":"firing");
    assert(!conversation);
    assert((worldGet(byTag("khoonda_turret_1"))->hp==0)==sabotage);
    assert((worldGet(byTag("khoonda_turret_2"))->hp==0)==sabotage);
    assert((worldGet(byTag("khoonda_turret_3"))->hp==0)==sabotage);
    byTag("target_merc");
}

static void movies(void) {
    minefield("normal",1); minefield("augmented",3); minefield("clear",0);
    turrets(false); turrets(true);
    terminal(restored); chooseText("Big battle");
    assert(!conversation);
    byTag("zherron"); byTag("g_militia_gun"); byTag("g_militia_melee");
    byTag("g_merc_melee7"); byTag("g_merc_gun6");
    stepAt("To_602");
    assert(!strcasecmp(world.module,"602dan") && !conversation && !worldBusy());
}

// The harness consumes film requests automatically. Observe those requests
// and the restored mid-battle in-engine movie without replacing its logger.
static void (*record)(const char *,const char *,int);
static unsigned films,scenes;
static bool defense;

static void observe(const char *kind,const char *ref,int value) {
    record(kind,ref,value);
    if (!strcmp(kind,"request") && value==REQ_MOVIE) {
        assert(!restored && !strcasecmp(ref,defense && !films?"KhoMov04":"KhoMov05"));
        films++;
    }
    if (!strcmp(kind,"entry") && !strcasecmp(ref,"movie")) {
        assert(restored && defense && value==(scenes?9:17));
        scenes++;
    }
}

static void watchBattle(bool defending) {
    defense=defending;
    films=scenes=0;
    record=hooks.trace;
    hooks.trace=observe;
}

static void insideKhoonda(void) {
    hooks.trace=record;
    assert(films==(restored?0u:defense?2u:1u));
    assert(scenes==(restored && defense?2u:0u));
    assert(!strcasecmp(world.module,"602dan") && !strcasecmp(world.previous,"601dan"));
    assert(worldNumber("601DAN_Side")==(defense?1:2));
    assert(worldNumber("601DAN_Battle_Mili")==2);
    expectStage("khoonda_morale",defense?92:91);
    assert(conversation && talk_state(conversation)==TALK_CHOICES);
    assert(!strcasecmp(game.dialogue,defense?"azkul":"vrook"));
    assert(talk_current(conversation)->index==(defense?15u:4u));
}

static void casualties(const char *death,const char *counter,int count) {
    for (unsigned i=W_FIRST;i<world.count && worldNumber(counter)<count;i++) {
        WorldObject *o=worldGet(i);
        if (o && o->type==W_CREATURE && !(o->flags&WF_DEAD) && !strcasecmp(o->scripts[WE_DIE],death))
            effectsDamage(worldPC(),i,o->hp,FX_UNIVERSAL,0);
    }
    assert(worldNumber(counter)==count);
    waitFrames(150); settle();
}

static void field(void) {
    assert(interaction.kind==REQ_PARTY && !strcasecmp(interaction.name,defense?"defend_on":"fight_on"));
    assert(worldScript(interaction.name,interaction.actor,0,NULL)); settle();
    assert(worldNumber("601DAN_Battle_Start")==1);
    if (defense) {
        casualties("k_merc_death","601DAN_Dead_Merc",14);
        assert(scenes==2 && !conversation && worldNumber("601DAN_Battle_Mili")==1);
        casualties("k_merc_death","601DAN_Dead_Merc",28);
    } else casualties("k_mil_death","601DAN_Dead_Militia",11);
    assert(worldNumber("601DAN_Battle_Start")==2);
}

static void rally(void) {
    fresh("602dan");
    // Terena has entrusted us with the defense (c_tere_check).
    worldJournal("khoondad",20,false);
    worldSetLocal(byTag("npc_terena"),40,true,1);
    worldSetNumber("604DAN_Vrook_Status",3);
    worldSetNumber("601DAN_Azkul",2);
    watchBattle(true);
    useTag("npc_zherron");
    chooseText("ready to finalize"); chooseText("I'm certain");
    assert(!strcasecmp(world.module,"601dan"));
    assert(worldNumber("601DAN_Side")==1 && worldNumber("601DAN_Battle_Mili")==1);
    assert(worldLocal(byTag("tr_battle_begin"),29,true));
    assert(conversation && world.speaker==byTag("npc_zherron"));
    assert(talk_current(conversation)->index==48);
    chooseText("Go on.");
    if (restored) {
        chooseText("by the garage"); chooseText("Inside by"); chooseText("Main entrance");
        chooseText("covering the two back");
        assert(worldNumber("601DAN_1Squad")==2 && worldNumber("601DAN_2Squad")==4 && worldNumber("601DAN_3Squad")==1);
    }
    chooseText("talked with the men"); chooseText("encouragement"); chooseText("doomed");
    chooseText("groin"); chooseText("maimed");
    if (restored) field();
    insideKhoonda();
    expectStage("khoonda_traps",96);
}

static void mercenaries(void) {
    fresh("604dan"); worldSetNumber("604DAN_Vrook_Status",3);
    worldSetNumber("601_FIRST_ENTER",1);
    stepAt("To_601");
    world.objects[worldPC()].skills[4]=24;
    chooseText("nothing to say"); chooseText("what do you have in mind"); chooseText("Okay, I'Il help");
    watchBattle(false);
    useTag("npc_azkul"); chooseText("assault is ready");
    if (restored) {
        chooseText("recommend you focus"); chooseText("front entrance");
        assert(worldNumber("601DAN_PC_DOOR_DEFEND")==1);
        assert(!worldLocal(byTag("tr_battle_begin"),29,true));
        chooseText("reasons are my own");
        field();
    }
    insideKhoonda();
    expectStage("khoonda_traps",97);
}

void cases(void) {
    movies(); rally(); mercenaries();
}
