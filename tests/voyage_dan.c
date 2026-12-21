#include "voyage.h"
#include "dantooine_course.h"

static void personalCrystal(void) {
    // The container's first heartbeat creates the crystal. Only taking it
    // should start Kreia's explanation of the bond with the Exile.
    assert(!worldNumber("604DAN_PC_Crystal"));
    stepAt("tr_kreia_crystal"); chooseText("Okay.");
    defeat("kinrath_hatch"); waitFrames(120); settle();
    assert(worldNumber("000_Quest_Crystal") && !worldNumber("604DAN_PC_Crystal"));
    useTag("crystal_cont");
    assert(interaction.kind==REQ_CONTAINER && interaction.actor==byTag("crystal_cont"));
    uint32_t crystal=W_INVALID;
    for (unsigned i=W_FIRST;i<world.count;i++) {
        WorldObject *o=worldGet(i);
        if (o && o->owner==interaction.actor && !strncasecmp(o->tag,"qcrystal_",9)) {
            crystal=i;
            break;
        }
    }
    assert(crystal!=W_INVALID && membersTransfer(crystal,worldPC())); settle();
    assert(conversation && !strcasecmp(game.dialogue,"kreia_cr"));
    chooseText("Okay."); assert(worldNumber("604DAN_PC_Crystal")==1);
}

void dantooine(void) {
    bool male=worldNumber("000_PLAYER_GENDER");
    int masters=worldNumber("000_Jedi_Found");
    flyTo(0); aboard();
    stepAt("tr_leave_ebonhawk");
    assert(interaction.kind==REQ_PARTY && !strcasecmp(interaction.name,"check_party_gui"));
    assert(membersJoin(8));
    assert(worldScript(interaction.name,interaction.actor,1,NULL));
    waitFrames(100); settle();
    assert(!strcmp(world.module,"601dan") && membersInParty(W_NPC+8));
    stepAt("tr_dan_greetings"); expectStage("relicpast",10); chooseText("I'll be going");
    stepAt("To_602"); administrator();
    stepAt("To_601"); stepAt("To_605"); stepAt("tr_enclave_cam");
    if (restored) chooseText("Jedi still live");
    if (worldNumber("000_HK47_Sensor")) huntSquad("tr_hk_atk",3);
    useTag("Enclave_Door"); assert(worldGet(byTag("Enclave_Door"))->flags&WF_OPEN);
    stepAt("To_610"); meetDisciple(male);
    assert(!!(world.available&(1u<<11))==!male && membersInParty(W_NPC+11)==!male);
    findDatapad(male); assert(worldNumber("604DAN_Vrook_Status")==1);
    stepAt("To_605"); stepAt("To_601"); stepAt("To_604");
    personalCrystal(); rescueVrook();
    stepAt("To_601"); rejectAzkul();
    stepAt("To_602"); helpKhoonda(); mobilize(false); saveAdministrator();
    assert(worldNumber("000_Jedi_Found")==masters+1 && !worldNumber("000_Vrook_Dead"));
    stepAt("To_601"); stepAt("to_ebonhawk_custom"); aboard();
    if (worldNumber("000_HK47_Sensor")) {
        // Kelborn's urgent message wins the first boarding. The HK-50
        // interrogation is selected on entry, not by a_next_scene.
        assert(worldNumber("403DXN_Second_Visit") && worldNumber("000_HK_Torture")==1);
        stepAt("tr_leave_ebonhawk");
        assert(interaction.kind==REQ_PARTY && !strcasecmp(interaction.name,"check_party_gui"));
        assert(worldScript(interaction.name,interaction.actor,1,NULL));
        waitFrames(100); settle();
        assert(!strcmp(world.module,"601dan"));
        stepAt("to_ebonhawk_custom"); aboard();
        expectStage("hkfactory",90);
        assert(worldNumber("262TEL_HK_Factory")==1);
    }
}
