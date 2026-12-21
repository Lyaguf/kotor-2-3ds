#pragma once
#include "journal.h"

enum StartChoice { TITLE_STAY, TITLE_BACK, TITLE_DROID, TITLE_EXILE,
                   TITLE_LOADED, TITLE_QUIT, TITLE_CONTINUE, TITLE_SAVES };
bool titleLoad(FILE *file);
void titleExit(void);
void titleOpen(void);
enum StartChoice titleInput(Scene *scene, Camera *camera, enum ShipPhase *phase, u32 down, touchPosition touch);
void titleDraw(int transform);
void panelDraw(int transform, bool refresh);
void panelTexture(int transform, C3D_Tex *texture);
void panelOverlay(int transform,const float rgba[4]);
