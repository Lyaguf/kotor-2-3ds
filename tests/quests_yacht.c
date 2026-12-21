#include "nar_route.h"
static void available(int npc,const char *ref) {
    NcsValue args[]={{.type='i',.i=npc},{.type='s',.s=ref}},result={.type='i'};
    assert(engineAction(NULL,worldPC(),697,args,2,&result) && result.i);
}
static void board(bool han) {
    fresh("301nar"); settle();
    // Atton and T3 board the yacht. The earlier Jekk'Jekk Tarr encounter
    // determines who waits aboard the Hawk.
    available(8,"p_t3m4"); available(0,"p_atton"); available(6,"p_kreia");
    if (han) { available(10,"p_hanharr"); worldSetNumber("303NAR_Hanharr_Side",1); }
    else available(7,"p_mira");
    assert(membersJoin(8) && membersJoin(0));
    world.credits=600; worldSetNumber("300NAR_IDSIG_01",1);
    assert(worldGet(worldSpawn("transpondercard",W_ITEM,position(worldPC()),worldPC(),1)));
    useTag("Duros"); if (restored) reply(67,12); else reply(3,11,12);
    reply(17,19,23,39,43);
    assert(!strcasecmp(world.module,"351nar"));
    escape(han);
    assert(worldNumber("000_Jedi_Found")==1 && worldNumber("G_PC_FORM")==1);
    // Verify that the player can initiate a fresh conversation on the docks.
    useTag("Lootra"); reply(18,21,23); expectStage("InterGRU",10);
    reply(19); assert(!conversation && !world.inDialog);
}
void cases(void) {
    board(false); board(true);
}
