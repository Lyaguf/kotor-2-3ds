#pragma once
#include "scene.h"

bool sectorOpen(u32 offset);
void sectorDraw(const C3D_Mtx *vp, Point eye, Point focus, C3D_Tex *shading, int transform);
void sectorClose(void);
