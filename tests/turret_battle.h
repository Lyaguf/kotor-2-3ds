#pragma once
#include "paths.h"
#include "turret_aim.h"

typedef enum { SHOT_DOWN, TIMEOUT, VICTORY } Outcome;

static void fight(bool dxun, Outcome outcome) {
    assert(!conversation && !strcasecmp(world.module,dxun ? "421dxn" : "505ond"));
    assert(directorGuns(world.module));
    int total=dxun ? 6 : 8;
    int xp=world.objects[W_EXILE].xp;
    uint32_t size;
    FILE *f=fixture(".turret",&size);
    assert(turretOpen(f,size,world.module,directorTurret));
    fclose(f);
    // Leave enough fighters alive for the clock to run out, or never fire.
    int stopAfter=outcome==TIMEOUT ? (dxun ? 4 : 5) : outcome==VICTORY ? total : 0;
    trackFighters(stopAfter);
    int kills=gunner.result.kills;
    assert(gunner.result.total==total && gunner.result.won==(outcome==VICTORY));
    assert(gunner.result.timedOut==(outcome==TIMEOUT));
    assert((gunner.result.hp==0)==(outcome==SHOT_DOWN));
    if (outcome==VICTORY) assert(kills==total);
    else if (outcome==SHOT_DOWN) assert(kills==0);
    else assert(kills>=stopAfter && kills<total);
    turretStep(.5f,0,0,false,true);
    turretStep(1,0,0,false,true);
    assert(!turretActive());
    turretClose();
    assert(worldNumber(dxun ? "421DXN_Total_Enemies" : "505OND_Total_Enemies")==total);
    assert(worldNumber(dxun ? "421DXN_Dead_Enemies" : "505OND_Dead_Enemies")==kills);
    assert(world.objects[W_EXILE].xp==xp+100*kills);
    if (dxun) assert(worldNumber("401DXN_STARTED")==4);
    printf("%s: %d/%d fighters, %s\n",world.module,kills,
           total,outcome==VICTORY ? "victory" : outcome==TIMEOUT ? "timeout" : "shot down");
    waitFrames(1);
    assert(!strcasecmp(world.module,dxun ? "003ebo" : "504ond"));
    if (!dxun) assert(worldDistance(position(worldPC()),position(byTag("From_505OND")))<.1f);
    settle();
}
