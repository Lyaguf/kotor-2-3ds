#pragma once
#include <assert.h>
// Read the packed flight paths and live pose, but drive only the controls.
// Keep the turret's private game state distinct from the campaign's.
#define game gunner
#include "../src/turret.c"
#undef game

static void steer(float yaw, float pitch) {
    float x = remainderf(yaw-gunner.yaw,6.28318530718f);
    float y = pitch-gunner.pitch;
    turretStep(1/60.f,clamp(x*18/gunner.map.speed,-1,1),clamp(y*18/gunner.map.speed,-1,1),true,false);
    assert(gunner.count <= gunner.capacity);
}

static void trackFighters(int stopAfter) {
    int target = -1;
    for (int frame = 0; frame < 120*60 && !gunner.ended; ++frame) {
        if (gunner.result.kills >= stopAfter) {
            turretStep(1/60.f,0,0,false,false);
            continue;
        }
        if (target < 0 || !gunner.actors[target].active) {
            float best = -INFINITY;
            for (uint32_t i = 0; i < gunner.map.targets; ++i) {
                Actor *a = &gunner.actors[i];
                if (!a->active) continue;
                V delta = sub(a->pose.pos,gunner.eye);
                float score = dot(normal(delta),gunner.forward);
                if (score > best) { best = score; target = (int)i; }
            }
        }
        assert(target >= 0 && gunner.actors[target].active);
        Actor *a = &gunner.actors[target];
        Track *tr = &gunner.tracks[a->track];
        V lead = sub(a->pose.pos,gunner.eye);
        for (int j = 0; j < 5; ++j) {
            float time = sqrtf(dot(lead,lead))/gunner.guns[0].speed+.05f;
            lead = sub(fly(tr,fmodf(a->time+time,tr->duration)).pos,gunner.eye);
        }
        steer(atan2f(lead.x,lead.y),atan2f(lead.z,hypotf(lead.x,lead.y)));
    }
    assert(gunner.ended);
}
