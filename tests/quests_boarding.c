#include "voyage.h"

static void (*logEvent)(const char *,const char *,int);
static enum { STATION, FLEET, ADMIRAL, SHUTTLE } scene;
static bool cede;

static void record(const char *kind,const char *ref,int value) {
    logEvent(kind,ref,value);
    if (!strcmp(kind,"request") && value==REQ_MOVIE) {
        if (!strcasecmp(ref,"MalMov03")) {
            assert(!strcmp(world.module,"222tel") && scene==STATION);
            scene=FLEET;
        } else if (!strcasecmp(ref,"MalMov04")) {
            assert(!strcmp(world.module,"222tel") && scene==ADMIRAL);
            scene=SHUTTLE;
        }
    }
    if (!strcmp(kind,"entry") && !strcasecmp(ref,"carth") && (value==9 || value==12)) {
        // The admiral recognizes the ship from Malachor between the two films.
        assert(scene==FLEET && value==(cede ? 9 : 12));
        scene=ADMIRAL;
    }
}

static void available(int npc,const char *ref) {
    NcsValue args[]={{.type='i',.i=npc},{.type='s',.s=ref}},result={0};
    assert(membersAction(worldPC(),697,args,2,&result) && result.i);
}

static void defeat(const char *tag) {
    unsigned hits=0;
    for (uint32_t i=W_FIRST;i<world.count;++i) {
        WorldObject *o=worldGet(i);
        if (o && o->type==W_CREATURE && !strcasecmp(o->tag,tag) && !(o->flags&WF_DEAD)) {
            assert(effectsDamage(worldPC(),i,10000,FX_UNIVERSAL,0)>0);
            ++hits;
        }
    }
    assert(hits);
    settle();
}

static void defense(void) {
    assert(!strcmp(world.module,"221tel") && !conversation);
    stepAt("tr_mandalore"); chooseText("See you soon");
    assert(!(world.selectable&(1u<<2)));
    defeat("SithAssassin"); defeat("SithAssassin_A"); defeat("SithAssassin_B");
    defeat("SithAssassin_C"); defeat("SithAssassin_D");
    assert(worldNumber("221TEL_Sith_Dead")==5);

    stepAt("to_220TEL"); assert(!strcmp(world.module,"220tel"));
    stepAt("tr_220_enter"); chooseText("Cover me");
    stepAt("tr_tsf_attack");
    defeat("G_TURRETBL001"); defeat("G_TURRETBL006"); defeat("SithSoldier");
    // The area heartbeat checks for surviving troops and opens the restored gate.
    waitFrames(400); settle();
    assert(worldNumber("220TEL_Battle_Over"));
    useTag("d_urban"); assert(!strcmp(world.module,"222tel"));
    defeat("SithSoldier");
}

void boardRavager(void) {
    bool darkRevan=worldNumber("101PER_Revan_End");
    logEvent=hooks.trace; hooks.trace=record;
    scene=STATION; cede=darkRevan;
    defense();

    interaction=(Request){0};
    stepAt("tr_mandalorians");
    if (!restored) chooseText("Let's go");
    if (darkRevan) { chooseText("No, Visas"); chooseText("extra worries"); }
    else chooseText("Stay close to me");
    if (restored) {
        // TSLRCM offers the departure choice directly instead of a_set_party.
        assert(interaction.kind!=REQ_PARTY);
    } else {
        assert(interaction.kind==REQ_PARTY && interaction.a==9 && interaction.b==-1);
        assert(membersJoin(interaction.a) && membersJoin(0));
        stepAt("tr_mandalore");
    }
    if (darkRevan) { chooseText("not ready"); stepAt("tr_mandalore"); }
    assert(scene==STATION && !strcmp(world.module,"222tel"));
    chooseText("Let's go");
    assert(scene==SHUTTLE && !strcmp(world.module,"851nih") && !strcmp(world.previous,"222tel"));
    assert(!conversation && worldPC()==W_EXILE && membersInParty(W_NPC+2) && membersInParty(W_NPC+9));
    expectStage("DefeatDarthNihilus",10); expectStage("DestroyRavager",10);
    hooks.trace=logEvent;
}

static void board(bool darkRevan) {
    fresh("207tel"); settle();
    available(0,"p_atton"); available(2,"p_mand"); available(9,"p_visas");
    worldSetNumber("101PER_Revan_End",darkRevan);
    warp("221tel",NULL); settle();
    chooseText("How did this happen"); chooseText("no fuel"); chooseText("get to the Ravager");
    boardRavager();
}

void boardingCases(void) { board(false); board(true); }
