#pragma once
#include <stdbool.h>

typedef struct { float x, y; } Vec2;
typedef struct { float x, y, z; } Point;

// One PC module, in world coordinates. Mesh indices are absolute; neighbours
// across a triangle edge AB, BC, CA are -1 at an impassable boundary.
typedef struct { Point p[3]; int next[3]; } Cell;
typedef struct { Point spawn; float yaw; int count; Cell *cells; } Sector;
extern Sector sector;

// Nav locations pair a PC position with its walkable triangle index.
typedef struct { Point pos; int cell; } Location;
bool navOpen(void);
void navClose(void);
Location navLocate(Point position);
float navClearance(Location from, Vec2 dir, float distance);
bool navSight(Location from, Location to);
bool navConnected(Location a, Location b);
bool navMove(Location *at, Vec2 delta);
bool navPursue(Location *at, Location goal, float stop, float step);
