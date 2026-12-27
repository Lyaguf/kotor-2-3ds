#pragma once
#include "world.h"

// Offsets are relative to the PLT2 table, so host checks use the same bytes
// independently of the size and position of the 3DS mesh/texture banks.
typedef struct { uint32_t type; char module[12], name[32]; uint32_t offset, size; } PlotResource;
enum PlotTable { P_XP, P_PLANETS, P_TUTORIAL, P_SPELLS, P_TRAPS, P_FEEDBACK, P_TABLES };
typedef struct {
    union {
        char label[60];
        struct { char script[20], kit[20]; uint8_t setDC,detectDC,disarmDC; } trap;
    };
    uint32_t value;
} PlotRow;
bool plotLoad(FILE *file);
void plotFree(void);
const PlotResource *plotFind(uint32_t type,const char *module,const char *name);
FILE *plotRead(const PlotResource *entry);
const char *plotSignature(void *ctx,uint16_t id);
void plotExile(WorldObject *actor);
int plotReputation(int a,int b);
const PlotRow *plotRow(enum PlotTable table,unsigned id);
unsigned plotCount(enum PlotTable table);
const PlotResource *plotDirectory(uint32_t *count);

enum RequestKind { REQ_NONE,REQ_DIALOG,REQ_MODULE,REQ_MOVIE,REQ_PAZAAK,REQ_PLANETS,REQ_PARTY,REQ_STORE,
    REQ_UPGRADE,REQ_UNLOCK,REQ_MESSAGE,REQ_CONTAINER,REQ_AUTOSAVE,REQ_END,REQ_TUTORIAL,REQ_COMBAT,REQ_TURRET };
typedef struct {
    enum RequestKind kind;
    uint32_t actor,target;
    char name[64],other[64];
    int a,b,c;
} Request;
typedef struct { char tag[64]; int stage; } Quest;
typedef struct {
    void (*animate)(uint32_t actor,int animation,float rate,float duration);
    void (*kill)(uint32_t source,uint32_t target);
    void (*balance)(uint32_t actor);
    void (*feat)(uint32_t actor,uint32_t target,int feat);
    int (*journalXP)(const char *name,int stage);
    void (*effect)(uint32_t actor,WorldPos at,int effect,float duration);
    void (*beam)(uint32_t source,int node,uint32_t target,WorldPos at,int effect,float duration);
    bool (*minigame)(uint16_t action,const NcsValue *args,NcsValue *result);
    void (*audio)(int action,int row,const char *name);
    void (*visual)(int action,const NcsValue *args);
    bool (*move)(uint32_t actor,WorldPos *at,WorldPos to,float distance);
    bool (*sight)(WorldPos from,WorldPos to);
    bool (*doorOpening)(uint32_t id);
    void (*trace)(const char *kind,const char *ref,int value);
} WorldHooks;
void worldInit(WorldHooks hooks,uint32_t seed);
void worldExit(void);
bool worldEnter(const char *module,const char *waypoint,bool restoring);
void worldTick(float dt);
bool worldPoll(Request *out);
void worldRequest(Request cmd);
bool worldBusy(void);
void worldTalkEnd(uint32_t owner);
bool worldTalkScript(void *ctx,const char *ref,const int32_t params[5],const char *str,bool condition);
void worldJournal(const char *name,int stage,bool override);
const Quest *worldQuests(int *count);
int worldStage(const char *name);
const char *worldNotice(void);
void worldFormat(char *dest,size_t bytes,const char *text);
void worldUse(uint32_t target);
bool worldInside(const WorldObject *obj,WorldPos pos);
float worldDistance(WorldPos a,WorldPos b);
int worldReputation(uint32_t a,uint32_t b);
void worldDoor(uint32_t id,bool opened);
bool worldSelectable(int planet);
bool worldConversationPaused(void);
int worldCamera(void);
void worldSetCamera(int camera);
bool worldFrozen(void);
const char *worldError(void);
void worldClearError(void);
bool worldSave(FILE *file);
bool worldRestore(FILE *file);
