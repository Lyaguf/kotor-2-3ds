#pragma once
#include "formation.h"

typedef struct { CrewActor actor; Point pos; float yaw; } Placement;
_Static_assert(sizeof(Placement)==100,"PC creature placement");

bool fieldOpen(u32 stage, const Placement *actors, int count);
void fieldClose(void);
void fieldReset(void);
void fieldEntry(bool nearEnemies);
int fieldEnemies(int *indices);
void fieldSpawn(Formation *f);
bool fieldStep(Formation *f, float dt, bool ordered);
bool fieldReady(int attacker, int target, bool ranged);
void fieldDraw(Formation *f, C3D_Tex *shading, int transform);
void fieldWon(void);
void fieldPush(int attacker, int target, float meters);
void fieldMap(const Formation *f);
bool fieldRediscover(int selected);
