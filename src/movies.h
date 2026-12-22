#pragma once
#include <stdbool.h>

// Pass the original resource name (with or without .bik) and DSP availability.
bool movieStart(const char *resref, bool sound);
bool movieActive(void);
// Call on the top render target. False means skipped, finished or unreadable.
bool movieStep(int transform, bool skip);
void movieStop(void);
