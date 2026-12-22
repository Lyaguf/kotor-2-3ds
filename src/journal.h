#pragma once
#include "scene.h"
#include <stdio.h>

enum ShipPhase { SEARCH, HAS_SPIKE, BYPASSED, OPEN, INSIDE };

bool journalLoad(FILE *file);
void journalExit(void);
enum PanelResult { PANEL_STAY, PANEL_CLOSE, PANEL_QUIT, PANEL_VOICE, PANEL_TITLE };
bool journalHasSave(void);
void journalOpenLoad(void);
void journalOpen(bool menu);
void journalTop(const char *objective);
enum PanelResult journalInput(Scene *scene, Camera *camera, enum ShipPhase *phase, u32 down, touchPosition touch);
void journalHud(const char *objective, const char *voice, bool canSwitch);
