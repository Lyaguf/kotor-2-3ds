#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

enum { PAZAAK_CARDS = 23, PAZAAK_SIDE = 10 };

typedef struct {
    // Acquired cards, in g_i_pazcard_001..023 order. The basic deck is implicit.
    uint32_t count[PAZAAK_CARDS];
    uint8_t chosen[PAZAAK_SIDE];  // Last selection (1-based inventory IDs; 0 = empty).
} PazaakDeck;

typedef struct {
    int result, wager, creditDelta;
    bool forfeited;
    uint8_t chosen[PAZAAK_SIDE];
} PazaakResult;

bool pazaakLoad(FILE *file, uint32_t length);
void pazaakFree(void);
void pazaakAdd(PazaakDeck *deck, const char *ref, uint32_t quantity);
// Inventory is sampled now. The optional opponent label must live until completion.
bool pazaakStart(int deck, int maxWager, bool tutorial, int credits,
                 const PazaakDeck *inventory, const char *opponent, uint32_t seed);
// libctru keys-down mask, touch pixels, elapsed seconds. True exactly once:
// apply creditDelta and publish result to GetLastPazaakResult before EndScript.
bool pazaakInput(uint32_t down, int x, int y, float dt, PazaakResult *out);
#ifdef __3DS__
void pazaakTop(void);
void pazaakBottom(void);
#endif
