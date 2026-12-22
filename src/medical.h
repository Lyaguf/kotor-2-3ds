#pragma once
#include "scene.h"
#include <stdio.h>

// unlocked bits in route order: outer door, inner door, storage bin.
typedef struct { u32 unlocked, stage, medpacs, looted; } MedicalState;
extern MedicalState medical;

bool medicalLoad(FILE *file, Scene *scene);
bool medicalValid(const MedicalState *state);
void medicalReset(void);
u32 medicalLocks(void);
const char *medicalPrompt(const Camera *camera);
Vec2 medicalGoal(void);
bool medicalInput(const Camera *camera, u32 down, touchPosition touch);
bool medicalActive(void);
bool medicalFinished(void);
void medicalHud(void);
