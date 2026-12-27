#pragma once
#include "scene.h"
#include "world.h"

typedef struct {
    const WorldObject *mines[32];
    unsigned count;
} MineView;

bool ordnanceOpen(void);
void ordnanceReset(void);
void ordnanceClose(void);
// Returns the corresponding sound resource, or NULL for unrelated effects.
const char *ordnanceBurst(Point center, int effect);
bool ordnanceImpact(uint32_t target, WorldPos at, int effect);
const char *ordnanceBeam(uint32_t source, int node, uint32_t target, WorldPos at, int effect, float duration);
bool ordnanceEmitting(uint32_t actor);
void ordnanceAttach(uint32_t actor, Point head, Point right, Point left);
// Appends to the actor stream, in world coordinates with the same depth buffer.
unsigned ordnanceDraw(const C3D_Mtx *vp, const MineView *view, Vertex *vertices, unsigned capacity);
