#pragma once
#include "engine.h"
#include "director.h"
#include "cinema.h"
#undef NDEBUG
#include <assert.h>
#include <stdlib.h>

// All commands below run the production simulation. Checkpoint setup may
// establish prerequisite states, never the objective being asserted.
extern bool restored;
extern bool checkTargets;
void useObject(uint32_t id);
extern const char *archivePath;
extern Request interaction;
FILE *fixture(const char *suffix,uint32_t *size);
void fresh(const char *module); // new world, actual module entry scripts
void prologue(bool female);
void warp(const char *module,const char *waypoint); // retains party, globals, area states
void settle(void); // advance through cinematic/automatic nodes, stop at choices or idle
void waitFrames(unsigned frames); // advance timers and accept automatic transitions
void useTag(const char *tag); // approach and invoke actual interaction
void stepAt(const char *tag); // visit the object's position or trigger center
void engageSquad(void); // approach HK-50s through the actual door before combat
void crossTo(const char *next); // use a linked exit in the current area
void choose(int index); // zero-based visible reply, then settle
void chooseText(const char *fragment); // case insensitive visible reply
void expectStage(const char *tag,int stage); // case insensitive; exact required
uint32_t byTag(const char *tag); // asserts the object exists
void inspectScene(void); // diagnostic listing of current dialogue and choices
void startTalk(const char *owner,const char *ref); // invokes real starting conditions; null owner uses PC
void cases(void); // supplied by the quest file being run
