#pragma once
#include "world.h"

bool skirmishLoad(FILE *file);
const uint16_t *skirmishPortrait(uint32_t appearance);
void skirmishBalance(uint32_t actor);
void skirmishStart(uint32_t attacker,uint32_t target);
void skirmishFeat(uint32_t actor,uint32_t target,int feat);
void skirmishKill(uint32_t source,uint32_t target);
void skirmishExit(void);
bool skirmishPaused(void);
bool skirmishEngaged(void);
uint32_t skirmishTarget(void);
int skirmishItemSpell(uint32_t item);
bool skirmishUse(uint32_t actor,uint32_t item,uint32_t target);
bool skirmishCast(uint32_t actor,int spell,uint32_t target);
// Non-interactive advance for NPC combat and host simulation.
void skirmishStep(float dt);
#ifdef __3DS__
#include "scene.h"
void skirmishInput(uint32_t down,uint32_t held,touchPosition touch,float dt);
void skirmishCamera(WorldPos *eye,WorldPos *focus);
void skirmishBottom(void);
#endif
