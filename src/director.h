#pragma once
#include "plot.h"
#include "talks.h"
#include "turret.h"
#include "swoop.h"
#include "pazaak.h"

typedef struct {
    uint32_t (*line)(const TalkInfo *info,const TalkNode *node);
    void (*stunt)(uint32_t actor,const char *model);
    void (*track)(const char *name);
    bool (*playing)(uint32_t actor,int animation);
} Performance;
extern Talk *conversation;
bool directorStart(bool skipPrologue);
const char *directorRepairHint(void);
bool directorBegin(const Request *r,Performance api);
// In-dialogue films run at the issuing node, before the next spoken line.
bool directorMovie(Request *r);
TalkState directorAdvance(uint32_t ms,bool skip,int choice);
void directorClose(void);
void directorPlanet(int id);
void directorTurret(const TurretResult *r);
void directorPazaak(const Request *r,const PazaakResult *out);
bool directorRace(const char *module);
bool directorGuns(const char *module);
