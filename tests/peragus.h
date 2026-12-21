#pragma once
#include "paths.h"

typedef enum { RECORDINGS, IMITATION, SABOTAGE } Route;
void peragusArrival(Route route);
void continuePeragus(Route route);
void recoverPart(const char *tag);
void winOrbit(void);
