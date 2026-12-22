#pragma once
#include "scene.h"
#include <stdio.h>

bool battleLoad(FILE *file, bool shared);
void battleExit(void);
void battleEnterArea(const char *module);
u32 battleSector(const char *module);
int battleRemaining(void);
bool battleStart(void);
bool battleDraw(C3D_Tex *shading, int transform);
bool battleInput(u32 down, touchPosition touch, float dt);
void battleHud(void);
