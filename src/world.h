#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "ncs.h"
#include "members_types.h"
#include "combat_types.h"

// Stable IDs for the campaign. Zero is OBJECT_SELF only inside bytecode.
enum { W_MODULE=1, W_AREA, W_EXILE, W_NPC, W_PUP=W_NPC+12, W_FIRST=W_PUP+3,
       W_INVALID=0x7f000000, W_LIMIT=4096, W_PARTY=3 };
enum ObjectType { W_CREATURE=1, W_ITEM=2, W_TRIGGER=4, W_DOOR=8, W_WAYPOINT=32,
                  W_PLACEABLE=64, W_STORE=128, W_ENCOUNTER=256, W_SOUND=512 };
enum WorldEvent { WE_ENTER, WE_EXIT, WE_LOAD, WE_START, WE_HEARTBEAT, WE_USER, WE_SPAWN,
    WE_DIALOG, WE_USE, WE_CLICK, WE_OPEN, WE_CLOSE, WE_FAIL, WE_UNLOCK, WE_LOCK, WE_DIE,
    WE_DAMAGE, WE_NOTICE, WE_DISTURB, WE_ACQUIRE, WE_LOSE, WE_ATTACK,
    WE_END_ROUND, WE_END_DIALOG, WE_BLOCKED, WE_SPELL, WE_TRAP, WE_DISARM, WE_DYING, WE_RESPAWN,
    WE_REST, WE_LEVEL, WE_EXHAUST, W_EVENTS, WE_RECOVER };
enum ObjectFlags { WF_PLOT=1, WF_MIN_HP=2, WF_LOCKED=4, WF_OPEN=8, WF_USABLE=16, WF_TRAP=32,
    WF_INVENTORY=64, WF_HIDDEN=128, WF_STATIC=256, WF_KEY=512, WF_CONSUME_KEY=1024, WF_DEAD=2048,
    WF_INSIDE=4096, WF_DESTROYED=8192, WF_HOSTILE=16384, WF_UNSELECTABLE=32768, WF_PERCEIVED=65536,
    WF_PERSIST_BODY=131072, WF_NO_RAISE=262144, WF_SELECT_DEAD=524288, WF_NO_BLAST=1048576 };
typedef struct { float x,y,z,yaw; } WorldPos; // PC coordinates, degrees CCW from +X
// Immutable fields are converted once from the effective template and GIT instance.
typedef struct {
    char ref[20], tag[64], name[96], talk[20], destination[12], waypoint[64], key[40];
    char scripts[W_EVENTS][20];
    WorldPos pos;
    uint32_t type,flags,appearance,model,owner,stack,baseItem,cost;
    int32_t hp,maxHP,fp,maxFP,level,xp,alignment,gender,race,subrace,faction,dc;
    int16_t stats[6], skills[8], saves[3], classes[3], levels[3];
    int16_t slot, animation, trap, size, ai, npc, reserved;
    uint32_t polygon,points,contents,items;
    uint32_t feats[12], spells[12];
    MemberObject member;
    CombatObject combat;
} WorldObject;
typedef struct { float x,y,z; } WorldPoint;
typedef struct { uint32_t id; WorldPos pos; float pitch,fov; } WorldCamera;
typedef struct { char ref[20]; uint32_t count; int32_t slot; } WorldItem;
typedef struct {
    WorldObject *objects;
    WorldPoint *vertices;
    WorldCamera *cameras;
    WorldItem *contents;
    uint32_t count, vertexCount,cameraCount,contentCount, leader,party[W_PARTY],partySize;
    uint32_t available, selectable, puppets[3], puppetOwner[3];
    int32_t influence[12], credits, planet, pazaak, difficulty;
    uint32_t userEvent, source, target, lastUsed, lastItem, lastAttacker, lastDamaged, speaker, listener;
    uint32_t lastKiller, spellTarget, lastSpell, lastDamage, lastWeapon, lastSpeaker;
    bool solo, combat, restricted, unescapable, inDialog, loading, paused;
    char module[12], previous[12];
    float clock;
    MemberState members;
} World;
extern World world;
static inline WorldObject *worldGet(uint32_t id) {
    return id && id < world.count && world.objects[id].type && !(world.objects[id].flags & WF_DESTROYED) ? world.objects+id : NULL;
}
// Scripted DEAD_PRONE is a resting pose, not a death event. The actor can
// still be interacted with but must not turn toward a conversation partner.
static inline bool worldProne(const WorldObject *o) { return o->type==W_CREATURE && o->animation==30; }
static inline uint32_t worldPC(void) { return world.leader; }
uint32_t worldFind(const char *tag, unsigned occurrence, uint32_t types);
uint32_t worldSpawn(const char *ref, uint32_t type, WorldPos pos, uint32_t owner, int count);
void worldDestroy(uint32_t id);
bool worldEvent(uint32_t id, enum WorldEvent event, uint32_t source);
bool worldMineVisible(const WorldObject *obj);
bool worldScript(const char *ref, uint32_t self, int var, int *result);
uint32_t worldRandom(uint32_t count);
int worldNumber(const char *name);
void worldSetNumber(const char *name, int value);
void worldSetBoolean(const char *name, bool value);
int worldLocal(uint32_t id, int index, bool boolean);
void worldSetLocal(uint32_t id, int index, bool boolean, int value);
void worldCopyLocals(uint32_t from,uint32_t to);
void worldMessage(const char *text);
const char *worldText(uint32_t strref);
void worldTransition(const char *module, const char *waypoint);
void worldConversation(uint32_t owner, uint32_t listener, const char *ref);
void worldMovie(const char *ref);
void worldReward(int xp, int alignment);
int worldPlotXP(const char *plot);
int worldSpellCost(uint32_t caster, int spell);
void worldAttack(uint32_t attacker, uint32_t target);
void worldVisual(uint32_t target,WorldPos pos,int effect,float duration);
enum { BODY_HAND, BODY_CHEST, BODY_HEAD, BODY_LEFT, BODY_RIGHT };
void worldBeam(uint32_t source,int node,uint32_t target,WorldPos pos,int effect,float duration);
void worldFeat(uint32_t actor,uint32_t target,int feat);
bool worldMove(uint32_t actor,WorldPos *at,WorldPos to,float distance);
void worldAction(uint32_t id, uint16_t action, uint32_t target, WorldPos pos, float seconds, int param);
uint32_t worldLocation(WorldPos pos);
WorldPos worldPosition(uint32_t location);
