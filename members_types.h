#pragma once
#include <stdint.h>

// Asset fields follow the common object record. Damage is twice mean die damage.
enum MemberFlags {
    MF_IDENTIFIED=1, MF_BLOCKED=2, MF_RANGED=4, MF_TWO_HANDED=8, MF_INFINITE=16,
    MF_BUYS=32, MF_SELLS=64, MF_HUMAN=128, MF_DROID=256
};
typedef struct {
    float challenge;
    int32_t gold, bonusFP;
    uint32_t slots, properties[4];
    int16_t markup, markdown, reqFeat, damage, ac, flags;
    int16_t stats[6], skills[8], saves[3];
    uint16_t maxStack;
} MemberObject;

typedef struct {
    uint32_t player, lastEquipped, levelling;
    int32_t partyAI, stealthMax, stealthXP, stealthDecrement, stealthEnabled;
    int32_t nativeAlignment[12];
    uint32_t source[15];
} MemberState;
