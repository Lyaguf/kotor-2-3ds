#pragma once
#include "paths.h"

Request matchRequest(int reply);
void playMatch(const Request *req,uint32_t seed,bool win);
