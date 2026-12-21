#include "nar_route.h"
static void available(int npc,const char *ref) {
    NcsValue args[]={{.type='i',.i=npc},{.type='s',.s=ref}},result={.type='i'};
    assert(engineAction(NULL,worldPC(),697,args,2,&result) && result.i);
}
static void fromLandingPad(bool han) {
    // Back from the refugee sector after resolving the Red Eclipse boarding.
    fresh("301nar"); settle();
    worldJournal("LandingRights",90,false);
    worldSetNumber("301NAR_Red_Eclipse_At",2);
    worldSetNumber("302NAR_Entered",1); worldSetNumber("303NAR_Entered",1);
    worldSetNumber("300NAR_Exchange_Gap",9);
    worldSetNumber("000_Event_Movie",1); // Visas has already met Nihilus.
    world.objects[W_EXILE].alignment=han?10:80;
    // Precognition from Peragus enables the optional base-game vision.
    world.objects[W_EXILE].spells[178/32]|=1u<<(178%32);
    available(0,"p_atton"); available(1,"p_baodur"); available(6,"p_kreia"); available(8,"p_t3m4");
    // Exercise both the active Atton heartbeat and his off-party spawn.
    assert(membersJoin(han?0:6) && membersJoin(8));
    hideout(han);
}
void cases(void) {
    fromLandingPad(false); fromLandingPad(true);
}
