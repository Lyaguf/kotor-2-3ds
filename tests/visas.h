#pragma once
#include "paths.h"

static void recruitVisas(bool critical) {
    assert(!strcasecmp(world.module,"003ebo") && worldNumber("003_IN_COMBAT"));
    assert(!worldNumber("003EBO_VISAS_ARRIVES") && !strcasecmp(game.dialogue,"visasmarr"));
    chooseText("Prepare to defend");
    waitFrames(80); settle();
    uint32_t foe=byTag("VisasCut");
    assert(!conversation && world.objects[foe].hp>1);
    int hp=world.objects[foe].hp;
    assert(effectsDamage(worldPC(),foe,critical ? hp : hp/2+1,FX_UNIVERSAL,0)>0);
    waitFrames(80); settle();
    if (restored) {
        assert(!conversation && worldNumber("003_IN_COMBAT") && worldLocal(foe,40,true));
        assert((world.objects[foe].hp==1)==critical);
        effectsDamage(worldPC(),foe,hp,FX_UNIVERSAL,0);
        waitFrames(80); settle();
    }
    assert(conversation && !strcasecmp(game.dialogue,"visasmarr"));
    chooseText("I will not kill");
    for (int i=0;i<16 && conversation && !strcasecmp(game.dialogue,"visasmarr");++i) {
        // Atton's questions about Miraluka form a loop until the Exile
        // asks about Visas's condition.
        int answer=0;
        for (unsigned j=0;j<talk_count(conversation);++j)
            if (strstr(talk_choice(conversation,j)->text,"Is she going to be all right")) answer=j;
        choose(answer);
    }
    assert(!conversation || strcasecmp(game.dialogue,"visasmarr"));
    assert((world.available&(1u<<9)) && !worldNumber("003_IN_COMBAT"));
}
