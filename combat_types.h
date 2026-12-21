#pragma once
#include <stdint.h>

// UTI property tuple. Zero marks an unused slot. For immunities/resistance
// (14/17/24) sub + param store the type mask, cost the actual amount. For
// repeated attack/damage properties (38/11), param is their multiplicity.
typedef struct { uint8_t type, sub, cost, param; } CombatBonus;
typedef struct {
    uint8_t charges, chargeCost, noDrop, capacity;
    union { uint16_t spell, scaledLevel; };
    uint8_t balance, naturalAC;
    CombatBonus bonus[20];
} CombatObject;
