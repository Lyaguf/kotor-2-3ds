#pragma once
#include "paths.h"

// Follow the remaining Master leads without resetting the Exile or quest log.
void flightToPeragus(bool female,bool repairShip);
void beginVoyage(bool female);
void aboard(void); // finish queued companion scenes after boarding the Hawk
void flyTo(int planet); // real galaxy map through the destination's first scene
void dantooine(void);
void narShaddaa(void);
void huntSquad(const char *trigger,int signal);
void traceFactory(void);
void commissionFactory(void);
void onderon(bool supportVaklu);
void civilWar(void);
void reconvene(void);
void boardRavager(void);
void ending(void);
