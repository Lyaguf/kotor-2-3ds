#pragma once
#include <3ds.h>
#include <stdio.h>

bool languageLoad(FILE *file);
void languageExit(void);
const char *languageText(const char *text);
const char *languageCode(void);
void languageOpen(void);
bool languageInput(u32 down, touchPosition touch);
void languageHud(void);

// Supplemental Latin and Cyrillic glyphs at the start of the language section.
bool uiLoadAlphabet(FILE *file);
