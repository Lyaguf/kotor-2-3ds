#pragma once
#include "paths.h"

// The astrogation console is locked until the Exile checks on Kreia and
// speaks to Atton again. Use the actual companions, not the global DLGs.
static void setTelosCourse(bool accept) {
    assert(!conversation && worldNumber("003EBO_Atton_Talk")==3);
    int influence=world.influence[6];
    useTag("Galaxymap");
    assert(conversation && !strcasecmp(game.dialogue,"galaxy"));
    chooseText("Step away from the galaxy map");
    assert(!conversation && interaction.kind!=REQ_PLANETS);
    useTag("Kreia");
    chooseText("lost your hand");
    chooseText("if you had died");
    choose(1); choose(0); choose(0);
    chooseText("Force Chain");
    chooseText("feel the Force again");
    for (int i=0;i<8;i++) choose(0);
    assert(worldNumber("003_Kreia_Train")==1 && world.influence[6]==influence);
    chooseText(accept ? "welcome whatever aid" : "Leave me be");
    assert(world.influence[6]==influence+(accept ? 8 : -8));
    chooseText("other questions");
    chooseText("since the Mandalorian Wars");
    chooseText("after the war");
    for (int i=0;i<7;i++) choose(0);
    expectStage("GalacticHistory",90);
    assert(worldNumber("003_Kreia_History")==1);
    chooseText("heard enough");
    chooseText("Will do");
    assert(!conversation);

    useTag("Atton");
    chooseText("Cryptic as always");
    chooseText("Considering her age");
    chooseText("Hard living");
    chooseText("course for Telos");
    chooseText("I'll do that");
    chooseText("To what");
    chooseText("Exiles aren't allowed");
    chooseText("and I don't care");
    chooseText("a long time ago");
    assert(!conversation && worldNumber("003EBO_Atton_Talk")== (restored ? 7 : 6));
    assert(world.influence[6]==influence+(accept ? 8 : -8));
    expectStage("GalacticHistory",90);
}
