#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef struct {
    const char *module, *waypoint;  // Owned by the race until swoopClose.
    bool forfeit;
    uint32_t centiseconds;
} SwoopResult;

bool swoopOpen(FILE *file, uint32_t length, const char *module);
void swoopClose(void);
// Steer from -1 (left) to +1 (right). Buttons are edges, not held states.
// Return true when the race has ended and the campaign should change module.
bool swoopStep(float dt, float steer, bool shift, bool jump, bool pause);
SwoopResult swoopResult(void);
void swoopApply(void (*setNumber)(const char *, int), void (*setBoolean)(const char *, bool));

#ifdef __3DS__
#include "scene.h"
bool swoopUpdate(uint32_t down, uint32_t held, float dt);
void swoopDraw(C3D_Tex *shading, int transform);
void swoopHUD(void);
#endif
