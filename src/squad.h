#pragma once
#include "scene.h"

// Roster indices are stable on disk. Active members are packed leader-first.
enum { CREW_T3, CREW_EXILE, CREW_ATTON, CREW_KREIA, CREW_COUNT, TEAM_MAX = 3, GEAR_SLOTS = 9 };
typedef struct {
    u8 members[TEAM_MAX], count;
    u8 gear[CREW_COUNT][GEAR_SLOTS];
} Squad;
extern Squad squad;

typedef struct {
    char name[48];
    u16 hp;
    s16 attack, defense;
    u8 dice, sides, threat, multiplier;
    s16 bonus;
    u16 portrait;
    u8 ranged, droid;
    u32 model;
    s16 fortitude, stunDC, pushDC, level, reflex, will, forceDC, awareness;
} CrewActor;
_Static_assert(sizeof(CrewActor) == 84, "battle actor layout");
enum { LOADOUT_DEFAULT, LOADOUT_MELEE, LOADOUT_EMPTY, LOADOUT_COUNT };
extern CrewActor crew[CREW_COUNT][LOADOUT_COUNT];
const u16 *crewPortrait(int id);
CrewActor crewStats(int id);
void squadInit(Squad *s, bool human);
bool squadValid(const Squad *s, bool human);
void squadOpen(void);
bool squadInput(u32 down, touchPosition touch);
void squadHud(void);
void squadTop(void);
