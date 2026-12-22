#pragma once
#include "journal.h"

typedef struct {
    u32 human, xp, level, alignment;
    u8 ranks[8];  // Increases above the actor's initial ranks, in skills.2da order.
} Hero;
extern Hero hero;

bool partyLoad(FILE *file);
void partyReset(bool human);
bool partyValid(const Hero *h);
void partyReward(u32 xp, int alignmentChange);
int partySkill(int index);
u32 partyMaxHP(void);
enum PartyPage { CHARACTER, SKILLS, INVENTORY, TABS };
bool partyCanLevel(void);
void partyOpen(enum PartyPage page);
void partyTop(void);
bool partyInput(u32 down, touchPosition touch);
void partyHud(enum ShipPhase phase);
