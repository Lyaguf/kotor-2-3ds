#include "voyage.h"
#include "matches.h"

void aboard(void) {
    // Returning to the Hawk can start several companion scenes in succession.
    // Some don't set the cutscene flag until the first delayed command fires.
    for (int i=0;i<32;++i) {
        waitFrames(160); settle();
        if (interaction.kind==REQ_PAZAAK) {
            Request cards=interaction;
            interaction=(Request){0};
            assert(!conversation && !strcasecmp(cards.name,"a_next_scene"));
            playMatch(&cards,840,true);
            continue;
        }
        if (conversation) { choose(0); continue; }
        if (!strcmp(world.module,"003ebo") && !worldNumber("003_cutscene_mode") &&
            !worldFrozen() && !worldNumber("003_IN_COMBAT") && !worldBusy()) {
            assert(worldPC()==W_EXILE);
            return;
        }
    }
    inspectScene();
    fprintf(stderr,"The Hawk never returned control to the Exile\n");
    abort();
}

void huntSquad(const char *trigger,int signal) {
    assert(!conversation && restored);
    stepAt(trigger);
    if (conversation) chooseText("Don't you ever know when to quit?");
    assert(world.unescapable && !conversation);
    if (signal) expectStage("hkfactory",10+10*signal);
    engageSquad();
    const char *const squad[]={"HK503","HK502","HK501"};
    for (unsigned i=0;i<COUNT(squad);++i) {
        uint32_t droid=byTag(squad[i]);
        assert(world.objects[droid].flags&WF_HOSTILE);
        assert(effectsDamage(worldPC(),droid,10000,FX_UNIVERSAL,0)>0);
        settle();
    }
    assert(!world.unescapable && worldNumber("000_HK_50_Encounter")==signal);
}

void flyTo(int planet) {
    assert(!strcmp(world.module,"003ebo") && !conversation);
    useTag("Galaxymap");
    assert(interaction.kind==REQ_PLANETS && worldSelectable(planet));
    directorPlanet(planet); waitFrames(320); settle();
}
