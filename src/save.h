#pragma once
#include "scene.h"
#include "medical.h"
#include "party.h"
#include "squad.h"

typedef struct {
    Point pos;
    float yaw, pitch, facing;
    u32 room, firstPerson, phase;
    MedicalState medical;
    u32 decision;
    Hero hero;
    Squad squad;
} Progress;

enum { SAVE_SLOTS = 5 };
typedef struct {
    enum { SLOT_EMPTY, SLOT_READY, SLOT_DAMAGED, SLOT_UNREADABLE } state;
    u32 generation, timestamp;
    Progress progress;
} SaveSlot;

typedef struct {
    u32 profile;
    int latest;
    SaveSlot slots[SAVE_SLOTS];
} SaveList;

void saveList(u32 profile, SaveList *list);
bool saveWrite(const SaveList *list, int slot, const Progress *progress);
