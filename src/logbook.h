#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#ifdef __3DS__
#include <3ds.h>
#else
typedef struct { uint16_t px, py; } touchPosition;
#endif

// Borrowed stream, positioned at the start of the indexed journal resource.
bool logbookLoad(FILE *borrowed, uint32_t length);
void logbookExit(void);
uint32_t logbookProfile(void);
int logbookXP(const char *tag, int stage);

bool logbookHasSave(void);
bool logbookAutosave(void);
// Both restore functions require a freshly initialized world.
bool logbookContinue(void);
bool logbookRestore(void);

enum BookResult { BOOK_STAY, BOOK_CLOSE, BOOK_LOAD, BOOK_TITLE, BOOK_QUIT, BOOK_SOUND, BOOK_LANGUAGE };
void logbookOpen(int tab); // 5 journal, 7 game menu, 8 load from title
void logbookOpenObjective(const char *tag);
int logbookInput(uint32_t down, touchPosition touch);
#ifdef __3DS__
void logbookTop(void);
void logbookBottom(void);
#endif
