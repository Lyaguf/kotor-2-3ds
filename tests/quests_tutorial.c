#include "voyage.h"
#include "sheets.h"

enum { A=1,B=2,UP=64,DOWN=128,X=1024 };
static bool key(unsigned k) { return sheetsInput(k,(touchPosition){0}); }
static void openSheet(enum RequestKind kind) {
    if (interaction.kind!=kind) {
        inspectScene(); fprintf(stderr,"Wanted request %d, received %d\n",kind,interaction.kind); abort();
    }
    sheetsRequest(interaction); interaction=(Request){0};
}
static void take(const char *tag,int lock) {
    useTag(tag);
    if (lock) {
        openSheet(REQ_UNLOCK);
        if (lock==2) key(UP);
        assert(key(A)); settle();
    }
    openSheet(REQ_CONTAINER); assert(key(X)); settle();
}
static void cockpit(bool female) {
    prologue(female); settle(); chooseText("Continue the Prologue");
    assert(worldPC()==W_NPC+8 && worldNumber("000_PLAYER_GENDER")==!female);
    assert(world.partySize==1 && world.members.player==worldPC() && (worldGet(W_EXILE)->flags&WF_HIDDEN));
    assert(world.available==(1u<<8) && !directorRepairHint());
    stepAt("tr_journal"); expectStage("tutorial_fix_ebo",10);
    expectStage("tutorial_heal_pc",female ? 11 : 10);
    take("PlsCylSpk",0); useTag("comcon"); chooseText("Slice the system"); chooseText("Open the Main Hold");
    chooseText("Log out"); waitFrames(40); settle();
    assert(world.objects[byTag("001EBODr1")].flags&WF_OPEN);
    useTag("3CFD"); expectStage("tutorial_3CFD",10); chooseText("Leave 3C-FD");
    useTag("spark_wire"); chooseText("Open Inner Garage"); expectStage("tutorial_garage",10);
}
static unsigned medpacs(void) {
    unsigned count=0;
    for (uint32_t i=W_FIRST;i<world.count;++i) {
        const WorldObject *it=worldGet(i);
        if (it && it->type==W_ITEM && membersInParty(it->owner) && !strcasecmp(it->ref,"g_i_medeqpmnt01"))
            count+=it->stack;
    }
    return count;
}
static void treat(void) {
    take("med_bin",1); expectStage("tutorial_heal_pc",20);
    unsigned before=medpacs();
    assert(before && !directorRepairHint());
    useTag("MEDBAY_PC"); chooseText("Do nothing");
    assert(medpacs()==before && worldStage("tutorial_heal_pc")==20 && !directorRepairHint());
    useTag("pc_invis"); chooseText("Use Medpac"); expectStage("tutorial_heal_pc",90);
    assert(medpacs()==before-1 && worldPC()==W_NPC+8 && worldProne(worldGet(byTag("MEDBAY_PC"))));
    assert(directorRepairHint() && !strcmp(directorRepairHint(),"Find the engine room"));
    useTag("MEDBAY_PC");
    assert(!conversation && medpacs()==before-1 && worldStage("tutorial_heal_pc")==90);
}
static void repair(void) {
    chooseText("Close Outer Garage"); chooseText("Open Inner Garage"); chooseText("Do nothing");
    stepAt("tr_garage"); expectStage("tutorial_garage",20);
    take("MilHighPlstcCylin",0); take("cont_tunnel",2);
    useTag("Workbench"); chooseText("Use the workbench to create");
    openSheet(REQ_UPGRADE); key(DOWN); key(A); key(B); settle();
    expectStage("tutorial_garage",90);
    treat();
    useTag("3CFD"); chooseText("Fix 3C-FD"); chooseText("Invite 3C-FD");
    expectStage("tutorial_3cfd",91); assert(membersInParty(W_NPC+7));
    assert(world.partySize==2 && !strcasecmp(worldGet(W_NPC+7)->tag,"3CFD"));
}
// Both PC editions ship these templates and scripts but omit the
// two-droid engine puzzle from the exterior GIT. Exercise in isolation,
// without inserting the cut encounter into the normal prologue.
static void relays(bool repaired) {
    cockpit(false);
    if (repaired) repair();
    else chooseText("Do nothing");
    useTag("lift_to_002"); chooseText("Go outside"); waitFrames(135); settle();
    assert(!strcmp(world.module,"002ebo") && worldPC()==W_NPC+8);
    WorldPos p=position(worldPC());
    worldSetNumber("001EBO_HyperDrive",1);
    uint32_t port=worldSpawn("tr_port",W_TRIGGER,p,0,1);
    uint32_t star=worldSpawn("tr_star",W_TRIGGER,p,0,1);
    assert(worldGet(port) && worldGet(star));
    assert(worldGet(worldSpawn("cmp_port",W_PLACEABLE,p,0,1)));
    assert(worldGet(worldSpawn("cmp_star",W_PLACEABLE,p,0,1)));
    useTag("cmp_port");
    expectStage("tutorial_fix_ebo",repaired ? 65 : 60);
    assert(!conversation && worldNumber("001EBO_HyperDrive")==1);
    if (!repaired) return;
    worldEvent(port,WE_ENTER,worldPC());
    worldEvent(star,WE_ENTER,W_NPC+7);
    useTag("cmp_star"); chooseText("Divert power away"); chooseText("Divert power.");
    expectStage("tutorial_fix_ebo",70);
    assert(worldNumber("001EBO_HyperDrive")==2 && !conversation);
}
static void depart(void) {
    useTag("engine_door"); expectStage("tutorial_fix_ebo",20);
    bool treated=worldStage("tutorial_heal_pc")==90;
    if (treated) assert(!strcmp(directorRepairHint(),"Take the lift outside"));
    useTag("lift_to_002"); chooseText("Go outside"); assert(!strcmp(world.module,"002ebo"));
    waitFrames(135); take("ProtonMis",0); expectStage("tutorial_fix_ebo",30);
    take("Quad",0); take("eng_port",0);
    useTag("lift_to_001"); chooseText("Go inside"); assert(!strcmp(world.module,"001ebo"));
    useTag("engine_door"); openSheet(REQ_UNLOCK); key(UP); assert(key(A)); settle();
    assert(!(world.objects[byTag("engine_door")].flags&WF_LOCKED));
    useTag("Hyperdrive"); expectStage("tutorial_fix_ebo",40); chooseText("Rig the hyperdrive");
    expectStage("tutorial_fix_ebo",70);
    if (treated) assert(!strcmp(directorRepairHint(),"Galaxy map: Peragus"));
    useTag("Galaxymap"); assert(interaction.kind==REQ_PLANETS && worldSelectable(8));
    directorPlanet(8); waitFrames(400); settle();
    expectStage("tutorial_fix_ebo",90);
    assert(!strcmp(world.module,"101per") && worldPC()==W_EXILE && !directorRepairHint());
}
void flightToPeragus(bool female,bool repairShip) {
    uint32_t size; FILE *f=fixture(".sheets",&size); assert(sheetsLoad(f,size));
    cockpit(female);
    if (repairShip) repair();
    else chooseText("Do nothing");
    depart();
    assert(world.objects[W_EXILE].gender==female && worldNumber("000_PLAYER_GENDER")==!female);
    if (!repairShip) {
        expectStage("tutorial_3cfd",89); expectStage("tutorial_garage",89);
        expectStage("tutorial_heal_pc",89); expectStage("tutorial_fix_ebo",90);
    }
    sheetsExit(); fclose(f);
}

void tutorialCases(void) {
    flightToPeragus(false,true);
    flightToPeragus(true,true);
    flightToPeragus(true,false);
    uint32_t size; FILE *f=fixture(".sheets",&size); assert(sheetsLoad(f,size));
    assert(!strcmp(world.module,"101per") && worldPC()==W_EXILE);
    relays(false); relays(true);
    // The white footlocker is key-required with no key tag. A failed
    // Security attempt plays the tutorial; the next use must still offer Bash.
    cockpit(false);
    chooseText("Do nothing");
    useTag("fl_spikes"); openSheet(REQ_UNLOCK); assert(key(A)); settle();
    useTag("fl_spikes"); openSheet(REQ_UNLOCK); key(DOWN); assert(key(A)); settle();
    assert(interaction.kind==REQ_COMBAT && interaction.target==byTag("fl_spikes"));
    sheetsExit(); fclose(f);
}
