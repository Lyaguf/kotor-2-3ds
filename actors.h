#pragma once
#include "formation.h"
#include <stdio.h>

// Per-actor timing. Damage and the reaction clip start at contact.
#define HALF_ROUND 1.5f
#define FIRE_TIME .42f
#define CONTACT_TIME .70f
#define FALL_TIME 1.15f

enum Command { ATTACK, POWER, RAPID, PRECISE, REPAIR, PAUSE, RETREAT, UNDO, RETRY, BACK };
enum Cue { BLASTER, POWER_SHOT, SWING, METAL_HIT, ARMOR_HIT, RESTORE, BREAKDOWN, FALL, CUES };

bool actorsIndex(FILE *file, u32 models, u32 stages, u32 human);
u32 actorsAreaOffset(u32 stage);
void actorsExit(void);
void actorsStep(float distance, float dt);
void actorsPlayer(const C3D_Mtx *vp, const Camera *camera, C3D_Tex *shading, int transform);
bool actorsOpen(const u32 *models, int count, bool sound);
bool actorsMobile(int index);
void actorsClose(void);
void actorsSound(enum Cue cue);
void actorsPause(bool paused);
void actorsDraw(const Formation *frame, C3D_Tex *shading, int transform);
