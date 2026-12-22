#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

// A Peragus result launches Atton's dialog in the current map. The two
// aerial encounters instead deliver a module transition, even on defeat.
typedef struct {
    const char *module, *destination, *waypoint, *dialog;
    int kills, total, boarded, xp, hp;
    bool won, timedOut;
} TurretResult;

bool turretOpen(FILE *file, uint32_t length, const char *module, void (*finish)(const TurretResult *));
void turretClose(void);
bool turretActive(void);
// Axes in [-1,1], positive right/up. Confirm acknowledges the result once.
void turretStep(float dt, float horizontal, float vertical, bool firing, bool confirm);

#ifdef __3DS__
#include "scene.h"
void turretUpdate(uint32_t down, uint32_t held, float dt);
void turretDraw(C3D_Tex *shading, int transform);
void turretBottom(void);
#endif
