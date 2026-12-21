#pragma once
#include "squad.h"

enum { FIELD_MAX = TEAM_MAX * 2 };
// One track per actor. Time since the current action began (negative during
// round preparation); target is an absolute field index. Allies come first.
typedef struct {
    float elapsed;
    int target, move;
    bool ranged, hit, critical;
} ActionTrack;
typedef struct {
    float clock;
    Point position[FIELD_MAX], eye;
    float yaw[FIELD_MAX];
    bool moving[FIELD_MAX], disengaged[FIELD_MAX], stunned[FIELD_MAX];
    bool hidden[TEAM_MAX];
    float speedUntil[TEAM_MAX];
    C3D_Mtx vp;
    int allies, count, selected, target;
    float health[FIELD_MAX];
    float fallen[FIELD_MAX]; // elapsed since death, advance until FALL_TIME
    ActionTrack action[FIELD_MAX];
} Formation;
