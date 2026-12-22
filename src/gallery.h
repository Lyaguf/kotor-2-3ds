#pragma once
#include <3ds.h>

void galleryOpen(void);
void galleryUnlock(const char *movie);
// True to return to the title menu, or when the upper screen shows a film.
bool galleryInput(u32 down, touchPosition touch);
bool galleryDraw(int transform);
