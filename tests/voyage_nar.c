#include "voyage.h"
#include "peragus.h"
#include "nar_route.h"

// Skip walking between encounters, not travel: every area change below
// goes through a placed transition or an authored scene.
static void landing(void) {
    flyTo(6);
    chooseText("in for a landing"); waitFrames(320); settle();
    assert(!strcmp(world.module,"301nar") && conversation && !strcasecmp(game.dialogue,"arrival"));
    reply(4,9,12); expectStage("EbonHawkIDSignature",10);
    reply(19); expectStage("LandingRights",10);
    assert(interaction.kind==REQ_PARTY && membersJoin(6) && membersJoin(8));
    stepAt("tr_thugboss");
    defeat("ThugBoss"); defeat("GranThug"); defeat("TranThug"); defeat("TranThug");
    stepAt("TO_303NAR");
    useTag("Lootra"); reply(18,21,23,19); expectStage("InterGRU",10);
    stepAt("TO_301NAR"); stepAt("TO_302NAR");
    // Open the way out of the refugee quad so Aaida can rejoin Lootra.
    useTag("Aaida"); reply(11,23,24); expectStage("InterGRU",20);
    stepAt("exchthugs01"); reply(17); defeat("ExchangeThug302_1"); defeat("ExchangeThug302_2");
    waitFrames(150); stepAt("Hussef"); expectStage("InterGRU",25);
    useTag("Aaida"); reply(11,16,17,21); expectStage("InterGRU",30);
    useTag("Hussef"); reply(27,0); expectStage("30004",10);
    useTag("Overseer"); reply(12,1); defeat("Overseer"); expectStage("30004",32);
    stepAt("TO_301NAR");
}

static void redEclipse(void) {
    stepAt("RedEclipseArrival"); expectStage("LandingRights",15);
    stepAt("RedEclipseAttack"); waitFrames(80); expectStage("LandingRights",20);
    stepAt("to_ebonhawk_custom"); waitFrames(100); assert(!strcmp(world.module,"004ebo"));
    clearRoom(); stepAt("REAttack"); reply(3); defeat("RECapt");
    if (restored) reply(1);
    expectStage("LandingRights",90); assert(worldNumber("301NAR_Red_Eclipse_At")==2);
    stepAt("tr_leave_ehawk"); waitFrames(120); settle();
    assert(!strcmp(world.module,"301nar"));
}

static void attention(void) {
    stepAt("TO_303NAR");
    useTag("Lootra"); reply(59,62); if (!restored) reply(64);
    expectStage("InterGRU",50);
    useTag("Fassa"); reply(53,38,40,41,44,48);
    console("term_pow"); reply(17,9);
    console("term_py1"); reply(0,13,16,17,27); expectStage("30010",20);
    stepAt("TO_301NAR"); stepAt("TO_306");
    // Make sure word of the party's opposition reaches the Exchange.
    useTag("Kaalanah"); reply(1,4,9,7);
    int credits=world.credits;
    useTag("Kaalanah"); reply(36,40);
    assert(world.credits+2000==credits && worldNumber("300NAR_Exchange_Gap")>=8);
    stepAt("TO_301");
}

void narShaddaa(void) {
    landing(); redEclipse(); attention();
    hideout(false); escape(false);
    assert(worldNumber("000_Jedi_Found")==2 && worldNumber("G_PC_FORM")==1);
    bool rebuild=restored && worldNumber("000_PLAYER_GENDER");
    if (rebuild) {
        huntSquad("tr_hk_atk",0);
        recoverPart("hkpart02");
    }
    stepAt("TO_301NAR");
    if (rebuild) {
        huntSquad("tr_hk_atk1",0);
        recoverPart("hkpart01");
    }
    stepAt("to_ebonhawk_custom"); aboard();
    if (rebuild) {
        useTag("DrdParts"); chooseText("Diagnose");
        expectStage("RebuildHK47",20);
        chooseText("processor"); chooseText("damaged chassis");
        chooseText("control cluster"); chooseText("vocabulator");
        expectStage("RebuildHK47",80);
        chooseText("droids that have attacked me"); chooseText("an assassin droid?");
        chooseText("ready to serve me"); chooseText("joined your party");
        assert((world.available&(1u<<5)) && worldNumber("000_HK_Alive")==2);
        traceFactory();
    }
}
