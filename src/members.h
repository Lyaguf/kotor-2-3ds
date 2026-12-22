#pragma once
#include "world.h"
#include <stddef.h>

bool membersLoad(const void *p, size_t size);
int membersNextXP(uint32_t id);
bool membersLevelUp(uint32_t id);

// Called after character generation, never on a module transition or save load.
void membersInit(void);
bool membersInParty(uint32_t id);
bool membersJoin(int npc);
bool membersLeave(int npc);
void membersTalkEnd(void);
void membersXP(int xp);
void membersAlignment(int shift);
int membersSkill(uint32_t id, int skill);
int membersAbility(uint32_t id, int ability);
bool membersFeat(uint32_t id, int feat);
void membersGrantFeat(uint32_t id, int feat);
uint32_t membersSlot(uint32_t id, int slot);
bool membersEquip(uint32_t id, uint32_t item, int slot);

// Transfer to zero drops an item at the previous owner's location. Call Lose
// just before destroying an owned item to signal the module's inventory events.
bool membersTransfer(uint32_t item, uint32_t owner);
void membersLose(uint32_t item);
void membersConsume(uint32_t item,unsigned count);
// Buying is from the player's perspective. Bonus is the corresponding OpenStore
// argument. Price is per unit, negative if the transaction is not permitted.
int membersPrice(uint32_t store, uint32_t item, bool buying, int bonus);
bool membersTrade(uint32_t store, uint32_t item, bool buying, int bonus, int quantity);

bool membersAction(uint32_t self, uint16_t id, const NcsValue *a, uint8_t argc, NcsValue *out);
