#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

// The archive remains owned by the caller and seekable until castClose.
bool castOpen(FILE *borrowed, uint32_t bytes);
void castClose(void);
enum { CAST_SWING=400, CAST_FIRE, CAST_DEFLECT, CAST_DODGE, CAST_HIT, CAST_FALL };
void castShot(uint32_t id, uint32_t target, float seconds, uint32_t tint);
// Negative ID clears; a script duration of -1 sustains a looping animation.
void castAnimate(uint32_t id, int animation, float speed, float duration);
// DLG WaitFlags 4 waits for the first pass, never for a loop to end.
bool castPlaying(uint32_t id, int animation);
bool castDoorOpening(uint32_t id);
// Temporary DLG stunt model; pass NULL to restore the object's costume.
void castStunt(uint32_t id, const char *model);
#ifdef __3DS__
#include "scene.h"
void castDraw(const C3D_Mtx *vp, Point eye, C3D_Tex *shading, int transform,
              const uint32_t *exclude, int count);
#endif
