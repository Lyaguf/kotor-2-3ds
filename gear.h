#pragma once
#include "squad.h"
#include <stdio.h>

bool gearLoad(FILE *file);
void gearInit(Squad *s);
bool gearValid(const Squad *s);
int gearVariant(int id);
void gearApply(int id, CrewActor *actor);

const char *gearNameFor(int id, bool weapon);
const char *gearDescriptionFor(int id, bool weapon);
const u16 *gearIconFor(int id, bool weapon);

void gearOpen(int id);
bool gearInput(u32 down, touchPosition touch);
void gearHud(void);
void gearTop(void);
