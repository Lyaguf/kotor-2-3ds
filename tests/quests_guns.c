#include "paths.h"
#include "turret_battle.h"

static void crew(int npc,const char *ref) {
    NcsValue args[]={{.type='i',.i=npc},{.type='s',.s=ref}},result={0};
    assert(membersAction(worldPC(),697,args,2,&result) && result.i);
}

static void orbit(Outcome outcome) {
    fresh("003ebo");
    settle();
    // Post-Telos checkpoint: Atton has unlocked the astrogation system.
    crew(0,"p_atton"); crew(6,"p_kreia");
    worldSetNumber("003EBO_Atton_Talk",5);
    worldSetNumber("CUT_SECOND_ATTON",1);
    worldSetNumber("003EBO_BACKGROUND",2);
    worldSetNumber("003EBO_RETURN_DEST",2);
    worldSetNumber("262TEL_Escape_Telos",1);
    useTag("Galaxymap");
    assert(interaction.kind==REQ_PLANETS && worldSelectable(7));
    directorPlanet(7); waitFrames(200); settle();
    assert(worldNumber("401DXN_STARTED")==3);
    chooseText("I'll man the turret");
    fight(true,outcome);
    assert(worldNumber("401DXN_STARTED")==5 && worldNumber("003EBO_RETURN_DEST")==4);
    expectStage("foutpost",10);
    expectStage("altroute",10);
    chooseText("Where did we land?");
    chooseText("We need to get to Onderon");
    chooseText("Let's head to the outpost");
    assert(!conversation);
    stepAt("tr_leave_ebonhawk");
    assert(interaction.kind==REQ_PARTY && !strcasecmp(interaction.name,"check_party_gui"));
    assert(membersJoin(6));
    assert(worldScript(interaction.name,interaction.actor,1,NULL));
    waitFrames(80); settle();
    assert(!strcasecmp(world.module,"401dxn"));
}

static void tower(Outcome outcome,bool vaklu) {
    fresh("502ond");
    worldSetNumber("500OND_DarkSide_Iziz",vaklu);
    warp("504ond",NULL); settle();
    stepAt("tr_trooper1"); stepAt("tr_comm_message");
    useTag("term_acc");
    if (!vaklu) chooseText("Enter Bostuco's access code");
    chooseText("Access Turret Control");
    chooseText("Control the turret");
    assert(worldNumber("500OND_Turret")==1);
    fight(false,outcome);
    assert(!(world.objects[byTag("ffield_lower")].flags&WF_OPEN));
    useTag("term_acc");
    chooseText("Deactivate forceshield");
    assert(world.objects[byTag("ffield_lower")].flags&WF_OPEN);
    stepAt("tr_trooper2"); if (!vaklu) choose(0);
    stepAt("tr_trooper3");
    if (vaklu) {
        assert(world.objects[byTag("ffield_upper")].flags&WF_OPEN);
        stepAt("tr_officer_1"); stepAt("tr_officer_2"); stepAt("tr_officer_3");
    } else {
        chooseText("I will not harm you");
        stepAt("tr_bost_2");
    }
    stepAt("To_506");
    assert(!strcasecmp(world.module,"506ond") && worldNumber("500OND_Turret")==1);
}

void cases(void) {
    for (Outcome outcome=SHOT_DOWN;outcome<=VICTORY;++outcome) {
        orbit(outcome);
        tower(outcome,false);
        tower(outcome,true);
    }
}
