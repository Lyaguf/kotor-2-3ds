#include "voyage.h"
#include "skirmish.h"

static void journey(bool female,bool vaklu) {
    flightToPeragus(female,!female);
    // Death unlocks enemy inventories before the next remains heartbeat.
    hooks.kill=skirmishKill;
    beginVoyage(female);
    narShaddaa();
    assert(worldNumber("000_Jedi_Found")==2 && (world.available&(1u<<7)));
    onderon(vaklu);
    dantooine();
    civilWar();
    assert(worldNumber("000_Jedi_Found")==4 && worldNumber("000_Jedi_Killed")==vaklu);
    assert(worldNumber("000_Kavar_Dead")==vaklu);
    useTag("Kreia");
    if (vaklu) { choose(0); choose(0); }
    expectStage("LostJedi",vaklu ? 85 : 80);
    flyTo(0); aboard();
    stepAt("tr_leave_ebonhawk");
    assert(interaction.kind==REQ_PARTY && !strcasecmp(interaction.name,"check_party_gui"));
    assert(membersJoin(6));
    assert(worldScript(interaction.name,interaction.actor,1,NULL));
    waitFrames(100); settle();
    assert(!strcmp(world.module,"601dan"));
    stepAt("To_605"); stepAt("tr_enclave_cam"); stepAt("To_650");
    // Resume with the full map history, party, inventory and scripted state.
    FILE *save=tmpfile();
    assert(save && worldSave(save));
    rewind(save);
    assert(worldRestore(save));
    fclose(save);
    assert(!strcmp(world.module,"650dan") && worldNumber("000_Jedi_Found")==4);
    expectStage("LostJedi",vaklu ? 85 : 80);
    assert(worldNumber("000_Kavar_Dead")==vaklu && worldNumber("500OND_Civil_War")==2+vaklu);
    expectStage("tutorial_fix_ebo",90);
    assert(!!worldNumber("262TEL_HK_Factory")== (restored && !female));
    reconvene();
    if (restored && !female) commissionFactory();
    boardRavager(); ending();
    assert(worldNumber("GBL_GAME_COMPLETE")==1);
}

void cases(void) {
    uint32_t size;
    FILE *f=fixture(".skirmish",&size);
    assert(skirmishLoad(f));
    fclose(f);
    checkTargets=true;
    journey(false,false);
    journey(true,false);
    journey(false,true);
}
