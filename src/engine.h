#pragma once
#include "plot.h"
#include "members.h"
#include "effects.h"
#include <math.h>
#include <string.h>
#include <strings.h>

#define RAD (3.14159265359f/180.0f)
#define DOOR_CLEARANCE .33f
#define ENCOUNTER_RANGE 12.0f
#define COUNT(a) (sizeof(a)/sizeof((a)[0]))
#define COPY(dest,src) worldCopy(dest,sizeof(dest),src)
static inline void worldCopy(char *dest,size_t bytes,const char *src) {
    size_t n=strlen(src);
    if (n>=bytes) n=bytes-1;
    memmove(dest,src,n); dest[n]=0;
}
static inline void flag(WorldObject *o,uint32_t mask,int on) {
    if (o) o->flags=on ? o->flags|mask : o->flags&~mask;
}
static inline float bearing(WorldPos p,WorldPos q) { return atan2f(q.y-p.y,q.x-p.x)/RAD; }
static inline WorldPos position(uint32_t id) { WorldObject *o=worldGet(id); return o ? o->pos : (WorldPos){0}; }

typedef struct { char key[64]; int value; } Number;
typedef struct { char key[64],text[256]; WorldPos pos; } String;
typedef struct { uint32_t owner; int32_t key,value; } Local;
typedef struct {
    uint32_t attack,blocker,follow,encounter,lastHostile;
    bool noCommand,orientLocked,headLocked,always,listen,fake,noOrient,saber,seen,run;
    uint32_t patterns;
    int form,action,damage,attackResult,combatFeat;
    float radius,soundVariance;
} ActorState;
// Combat actions share the script-visible action field. Never cancel a
// queued script command (e.g. walking to a cutscene mark) on combat exit.
enum { ROUND_ATTACK=3, ROUND_SPELL=4, ROUND_ITEM=19 };
static inline void clearRoundAction(ActorState *s) {
    if (s->action==ROUND_ATTACK || s->action==ROUND_SPELL || s->action==ROUND_ITEM) s->action=0;
}
typedef struct {
    ActorState actors[W_LIMIT];
    Local locals[8192];
    int localCount;
    float heartbeat;
    uint32_t areaCursor,shapeCursor,zoneCursor;
} AreaState;
typedef struct {
    uint32_t actor,target;
    uint16_t action,volume;
    int param;
    WorldPos pos;
    float remaining,range,rate;
    bool parallel,started,run;
    char text[64];
    NcsClosure *closure;
} Command;
typedef struct {
    Number numbers[4096];
    Quest quests[256];
    String strings[256];
    uint32_t random, locNext;
    int numberCount,questCount,stringCount;
    WorldPos locations[4096];
    int reputation[32][32];
    uint32_t selectable,available;
    int camera, returnString, returnQuery, inputClass, forfeitFlags, lastViolation;
    uint32_t scriptObject, interaction, spellCaster, spellHarmful, lostLeader;
    float controls, noticeTime;
    bool conversationPaused, disableMap, disableTransit, keepStealth, noSwitch, showReturn, reveal, allSongs;
    char notice[1024], movieQueue[16][32], dialogue[64];
    uint8_t chosen[10], unskippable[16];
    int movieCount;
    Request requests[128];
    unsigned pending;
} Campaign;
extern AreaState area;
extern Campaign game;
extern WorldHooks hooks;
extern Command commands[2048];
extern unsigned commandCount;
extern int runVar;
extern bool cinematicDeath;
extern int32_t scriptParams[5];
extern const char *scriptString;

void worldFault(const char *code,const char *name,int n);
void worldPlayerGlobals(void);
String *worldString(const char *key,bool create);
Command *queueCommand(uint32_t actor,uint16_t action);
void clearCommands(uint32_t actor,bool delayed);
void handoffConversation(uint32_t actor);
void tickCommands(float dt);
bool engineAction(void *ctx,uint32_t self,uint16_t id,const NcsValue *a,uint8_t argc,NcsValue *out);
bool worldResume(uint32_t self,NcsClosure *closure);
void worldBegin(uint32_t actor,uint32_t target,const char *ref,int mode);
void worldWalk(uint32_t actor,WorldPos dest,float distance);
void worldCrossings(uint32_t actor,WorldPos before);
uint32_t worldBlocking(WorldPos a,WorldPos b);
static inline bool worldCombatSight(WorldPos a,WorldPos b) {
    return hooks.sight ? hooks.sight(a,b) : !worldBlocking(a,b);
}
static inline bool partySide(uint32_t id) {
    if (id>=W_PUP && id<W_FIRST) return world.puppets[id-W_PUP]==id && membersInParty(world.puppetOwner[id-W_PUP]);
    return membersInParty(id);
}
bool worldCanEngage(uint32_t attacker,uint32_t target);
bool navWorldSight(WorldPos a,WorldPos b);
bool navWorldMove(uint32_t id,WorldPos *at,WorldPos to,float distance);
uint32_t worldTarget(uint32_t selected,bool next);
void worldDoorState(uint32_t id,bool opened,uint32_t source);
void worldLoadInventory(uint32_t owner,const WorldItem *items,uint32_t n);
void worldSpeak(uint32_t actor,const char *text,int volume);
int worldListenMatch(uint32_t actor);
void worldLock(uint32_t id,bool locked);
void worldUnlock(uint32_t id,uint32_t actor,int skill);
bool worldPick(uint32_t id,uint32_t actor,int skill,int bonus);
void worldBurn(uint32_t id);
int worldMineEffect(int trap);
bool worldBashable(const WorldObject *obj);
bool worldExplosive(const WorldObject *obj,const WorldObject *it);
bool worldBlast(uint32_t actor,uint32_t target,uint32_t item);
void engineFree(void);
