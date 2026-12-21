#pragma once
#include "title.h"

enum JourneyResult { JOURNEY_PLAY,JOURNEY_TITLE,JOURNEY_QUIT };
bool journeyLoad(FILE *file);
void journeyExit(void);
bool journeyActive(void);
void journeyStart(enum StartChoice start);
int journeyInput(u32 down,touchPosition touch,float dt);
void journeyDraw(C3D_Tex *shading,int transform);
