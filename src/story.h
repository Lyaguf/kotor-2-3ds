#pragma once
#include "scene.h"
#include <stdio.h>

bool storyLoad(FILE *file, Scene *scene);
void storyExit(void);
void storyStart(void);
extern u32 decision;
bool storyTitle(void);
bool storyPanel(int transform, bool refresh);
u32 storyTouch(touchPosition point);
bool storySound(void);
bool storyQuit(void);
bool storyInput(Scene *scene, Camera *camera, u32 down, touchPosition touch, float dt);
bool storyShot(View *view, C3D_Mtx *projection);
void storyHud(const Camera *camera, bool refresh);
