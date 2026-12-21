#include "voyage.h"
#include "peragus.h"
#include "iziz.h"

void onderon(bool supportVaklu) {
    flyTo(7);
    assert(worldNumber("401DXN_STARTED")==3);
    chooseText("I'll man the turret");
    winOrbit();
    assert(worldNumber("401DXN_STARTED")==5 && worldNumber("003EBO_RETURN_DEST")==4);
    expectStage("foutpost",10); expectStage("altroute",10);
    chooseText("Where did we land?");
    chooseText("We need to get to Onderon");
    chooseText("Let's head to the outpost");
    stepAt("tr_leave_ebonhawk");
    assert(interaction.kind==REQ_PARTY && !strcasecmp(interaction.name,"check_party_gui"));
    assert(membersJoin(6));
    assert(worldScript(interaction.name,interaction.actor,1,NULL));
    after(80); assert(!strcasecmp(world.module,"401dxn"));
    stepAt("To_402");
    if (worldNumber("000_HK47_Sensor")) huntSquad("tr_hk_atk",1);
    stepAt("TR_MEETMANDALORE"); answer(30,12,27);
    mandalore();

    // Rescue Kumus, intercept the patrols, open B-13 and earn a zakkeg trophy.
    useTag("xarga"); answer(37,26,30); expectStage("missingm",10);
    useTag("g_gate_guard"); answer(5,7,10,11); expectStage("zchallenge",10);
    stepAt("To_402"); stepAt("tr_kumustalk"); answer(63,67,36,41,52);
    defeat("boma_young_qu"); useTag("kumus"); expectStage("missingm",30);
    huntScouts(false); openCache(); huntZakkeg();
    useTag("xarga"); answer(19); expectStage("missingm",70);
    leaveCamp(false,true);
    assert(membersInParty(W_NPC+2));
    useTag("port_master"); answer(3,5,12,13);
    expectStage("starportvisa",10); assert(held("pc_visa"));
    if (supportVaklu) {
        stepAt("To_502"); backVaklu();
        stepAt("To_512"); streetFight(); stepAt("To_503"); persuadeGelesi();
        stepAt("To_502");
        assert(!strcmp(world.module,"512ond"));
    }
    investigateIziz(supportVaklu);
    assert(worldNumber("500OND_DarkSide_Iziz")==supportVaklu);
    if (worldNumber("000_HK47_Sensor")) huntSquad("tr_hk_end",2);
    useTag("shuttle_iziz"); chooseText("Return to Dxun");
    assert(!strcasecmp(world.module,"403dxn"));
    chooseText("Why do you want to stop the Sith?");
    assert(worldNumber("403DXN_Return_Trigger")==worldNumber("000_Jedi_Found"));
    assert(world.available&(1u<<2));
    useTag("man_guide"); chooseText("Let's go");
    assert(!strcasecmp(world.module,"401dxn"));
    stepAt("to_ebonhawk_custom"); aboard();
}
