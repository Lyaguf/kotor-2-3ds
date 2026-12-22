#pragma once
#include "scene.h"
#include <stdio.h>

bool campaignLoad(FILE *file);
void campaignExit(void);
void campaignOpen(void);
bool campaignInput(u32 down, touchPosition touch, float dt);
void campaignHud(void);
void campaignTop(void);
