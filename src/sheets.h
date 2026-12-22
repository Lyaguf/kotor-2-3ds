#pragma once
#include "plot.h"
#ifdef __3DS__
#include <3ds.h>
#else
#include "logbook.h"  // Shared host touchPosition.
#endif

bool sheetsLoad(FILE *file,uint32_t length);
void sheetsExit(void);
int sheetsFaceCount(bool female);
unsigned sheetsFaceAppearance(bool female,int index);
const uint16_t *sheetsPortrait(uint32_t id);
void sheetsOpen(int tab);
void sheetsRequest(Request cmd);
bool sheetsInput(uint32_t down,touchPosition touch);
#ifdef __3DS__
void sheetsTop(void);
void sheetsBottom(void);
void sheetsDrawFace(int x,int y,bool female,int index);
#endif
