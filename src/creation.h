#pragma once
#include "world.h"

// Job is the menu index (Guardian, Sentinel, Consular), not a classes.2da row.
typedef struct { int job,stats[6],skills[8],feat; } Creation;

bool creationLoad(FILE *file,uint32_t bytes);
void creationQuick(Creation *c,int job);
void creationRecommendSkills(Creation *c);
int creationAttributes(const Creation *c);
int creationSkills(const Creation *c);
int creationSkillCost(const Creation *c,int i);
bool creationChange(Creation *c,bool skill,int index,int delta);
int creationFeats(const Creation *c,int *ids);
const char *creationFeatName(int id);
const char *creationFeatDescription(int id);
bool creationApply(const Creation *c,WorldObject *o);
