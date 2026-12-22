#pragma once
#include "world.h"

// Values shared with NWScript (EFFECT_TYPE_*). Additional named conditions
// without a public EFFECT_TYPE constant are identified by their constructor.
enum EffectType {
    FX_RESIST=1, FX_REGEN=3, FX_REDUCTION=7, FX_TEMP_HP=9, FX_ENTANGLE=11,
    FX_IMMUNITY=15, FX_AREA=20, FX_BEAM=21, FX_CONFUSED=24, FX_FEAR=25,
    FX_PARALYZE=27, FX_STUN=29, FX_SLEEP=30, FX_POISON=31, FX_HASTE=36, FX_SLOW=37,
    FX_ABILITY=38, FX_ATTACK=40, FX_DAMAGE=42, FX_DAMAGE_IMMUNITY=44, FX_AC=46,
    FX_MOVEMENT=48, FX_SAVE=50, FX_FORCE_RESIST=52, FX_SKILL=54, FX_INVISIBLE=56,
    FX_SHIELD=60, FX_DISGUISE=62, FX_TRUE_SEEING=64, FX_SEE_INVISIBLE=65,
    FX_TIME_STOP=66, FX_BLIND=67, FX_ABSORB=68, FX_MISS=71, FX_CONCEAL=72,
    FX_SPELL_IMMUNITY=73, FX_ASSURED_HIT=74, FX_VISUAL=75, FX_SABER_THROW=76,
    FX_JUMP=77, FX_DEFLECT=78, FX_DROID_CONFUSED=79, FX_TRICK=80, FX_SCRAMBLE=81,
    FX_KNOCKDOWN=134, FX_TEMP_FP=156, FX_CHOKE=159, FX_DEFLECTION=469,
    FX_ATTACKS=485, FX_DAMAGE_SHIELD=487, FX_WHIRLWIND=703, FX_FORCE_BODY=770,
    FX_FURY=777, FX_FP_REGEN=779, FX_HP_REGEN=780, FX_CRUSH=781, FX_SIGHT=823
};
enum EffectDamageType {
    FX_BLUNT=1, FX_PIERCE=2, FX_SLASH=4, FX_UNIVERSAL=8, FX_ACID=16,
    FX_COLD=32, FX_LIGHT=64, FX_ELECTRIC=128, FX_FIRE=256, FX_DARK=512,
    FX_SONIC=1024, FX_ION=2048, FX_ENERGY=4096
};

bool effectsLoad(FILE *file);
void effectsInit(void);
void effectsExit(void);
void effectsModule(void);
void effectsClear(uint32_t id);
void effectsTick(float dt);
bool effectsSave(FILE *file);
bool effectsRestore(FILE *file);
bool effectsAction(uint32_t self,uint16_t id,const NcsValue *a,uint8_t argc,NcsValue *out);
// Execute a queued cast at the head of the actor's command list. Returns the
// animation time to reserve before advancing to the next command.
float effectsCommand(uint32_t actor,uint16_t action,uint32_t target,WorldPos pos,int param);

// Between top-level scripts only: mark all scheduler-owned closures before collecting.
bool effectsNeedsCollection(void);
void effectsMark(const NcsClosure *closure);
void effectsCollect(void);

bool effectsHas(uint32_t id,int effectType);
bool effectsDebilitated(uint32_t id);
bool effectsCondition(uint32_t source,uint32_t target,int effectType,float seconds);
// Net bonus. subtype is ability, skill, attack hand (0=any,1=main,2=off),
// damage type, or saving throw (1=Fort,2=Reflex,3=Will); -1 for no filter.
// FX_MOVEMENT returns a percent delta. FX_DAMAGE rolls scripted bonus dice.
int effectsModifier(uint32_t id,int effectType,int subtype,uint32_t versus);
// Power is 0 for normal hits. Updates lastDamage/lastDamaged/lastAttacker,
// dispatches WE_DAMAGE/DYING/DIE, and returns actual HP lost.
int effectsDamage(uint32_t source,uint32_t target,int amount,int damageType,int power);
uint32_t effectsDamageType(void);
typedef struct {
    uint32_t name;
    float range;
    uint16_t category;
    int8_t userType;
    uint8_t hostile,passive,targeting,side;
} EffectSpell;
const EffectSpell *effectsSpell(int spell);
int effectsForm(uint32_t actor);
void effectsCombatFeat(uint32_t actor,int feat);
int effectsCost(uint32_t actor,int spell);
bool effectsCast(uint32_t caster,int spell,uint32_t target);
// Execute an item power using the item's identity and without spending caster FP.
bool effectsCastItem(uint32_t caster,uint32_t item,int spell,uint32_t target,WorldPos position);
