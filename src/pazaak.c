#include "pazaak.h"
#include <stdlib.h>
#include <string.h>
#ifdef __3DS__
#include "ui.h"
#else
// Same HID bit positions for a portable replay or host test.
enum {
    KEY_A = 1, KEY_B = 2, KEY_SELECT = 4, KEY_START = 8,
    KEY_DRIGHT = 16, KEY_DLEFT = 32, KEY_DUP = 64, KEY_DDOWN = 128,
    KEY_R = 256, KEY_L = 512, KEY_X = 1024, KEY_Y = 2048, KEY_TOUCH = 1 << 20
};
#endif

enum { HAND = 4, BOARD = 9, SHOE = 40, LIMIT = 20, MATCH = 3 };
enum { HUMAN, CPU, TIE };
enum { MAIN_CARD, SWITCH = 13, VARIABLE = 19, DOUBLE, BREAKER, FLIP24, FLIP36 };
enum { NEGATE = 1, TWO = 2 };
enum Face { GREEN, BLUE, RED, BLUE_RED, RED_BLUE, SPECIAL, BACK, FACES };
enum Text {
    ASK_WAGER, MAX_WAGER, ASK_DECK, CHOOSE_DECK, SELECT_CARD, PLAY, AVAILABLE, CHOSEN,
    PLAYER_HAND, CPU_HAND, PLAY_CARD, FLIP_CARD, END_TURN, STAND, SET_WON, SET_LOST,
    MATCH_WON, MATCH_LOST, SET_TIED, PLAYER, OPPONENT, WAGER, CLEAR, FORFEIT, CONTINUE,
    CANCEL, RULES, TIP, LESSON = TIP + 8, NAME = LESSON + 14, TEXT_COUNT = NAME + PAZAAK_CARDS
};

typedef struct {
    char magic[4];
    uint32_t rows;
    uint16_t setup[400*240], table[400*240];
    uint16_t small[FACES][30*31], large[FACES][46*56];
    uint8_t decks[];
} Assets;

static Assets *art;
static const char *text[TEXT_COUNT];

typedef struct { uint8_t id; int8_t value; } Card;
typedef struct {
    Card board[BOARD];
    int used, total;
    bool standing, breaker;
} Field;

enum Phase { IDLE, BET, BUILD, TURN, SET_OVER, MATCH_OVER };
enum Prompt { NONE, DEAL, QUIT };
static struct {
    enum Phase phase;
    enum Prompt prompt;
    int lesson;
    bool tutorial;
    const char *opponent;
    uint32_t rng;
    int maximum, wager;
    const uint8_t *opposingDeck;
    uint32_t available[PAZAAK_CARDS];
    uint8_t chosen[PAZAAK_SIDE];
    int selected, cursor;
    uint8_t hand[2][HAND], mode[HAND], shoe[SHOE];
    int left, starter, turn, won[2], winner;
    Field field[2];
    bool played;
    float delay;
} g;

void pazaakFree(void) {
    free(art);
    art = NULL;
    g.phase = IDLE;
}

bool pazaakLoad(FILE *file, uint32_t length) {
    pazaakFree();
    if (length < sizeof(Assets)) return false;
    art = malloc(length);
    if (!art || !fread(art, length, 1, file) || memcmp(art->magic, "PZK1", 4) ||
        !art->rows || art->rows > (length-sizeof(Assets))/PAZAAK_SIDE) goto fail;
    uint32_t bytes = art->rows*PAZAAK_SIDE;
    for (uint32_t i = 0; i < bytes; ++i)
        if (!art->decks[i] || art->decks[i] > PAZAAK_CARDS) goto fail;
    const char *end = (const char *)art+length;
    const char *p = (const char *)art->decks+bytes;
    for (int i = 0; i < TEXT_COUNT; ++i) {
        text[i] = p;
        const char *zero = memchr(p, 0, end-p);
        if (!zero || zero == p) goto fail;
        p = zero+1;
    }
    if (p == end) return true;
fail:
    pazaakFree();
    return false;
}

void pazaakAdd(PazaakDeck *deck, const char *ref, uint32_t quantity) {
    static const char prefix[] = "g_i_pazcard_";
    for (int i = 0; prefix[i]; ++i) {
        char c = *ref++;
        if (c >= 'A' && c <= 'Z') c += 'a'-'A';
        if (c != prefix[i]) return;
    }
    if (ref[0] != '0' || ref[1] < '0' || ref[1] > '2' || ref[2] < '0' || ref[2] > '9' || ref[3]) return;
    int id = (ref[1]-'0')*10 + ref[2]-'0';
    if (id && id <= PAZAAK_CARDS) deck->count[id-1] += quantity;
}

static bool addCard(int id) {
    if (g.selected == PAZAAK_SIDE || !g.available[id-1]) return false;
    --g.available[id-1];
    g.chosen[g.selected++] = id;
    return true;
}

static void removeCard(int id) {
    for (int i = g.selected-1; i >= 0; --i) {
        if (g.chosen[i] != id) continue;
        ++g.available[id-1];
        --g.selected;
        memmove(g.chosen+i, g.chosen+i+1, g.selected-i);
        g.chosen[g.selected] = 0;
        return;
    }
}

static void fillDeck(void) {
    // KOTOR II grants +1..6 and -1..4. Row zero of PazaakDecks is a legacy
    // opponent deck (two each +1..5), not the player's inventory.
    for (int id = 1; id <= PAZAAK_SIDE && g.selected < PAZAAK_SIDE; ++id) {
        if (!memchr(g.chosen, id, g.selected)) addCard(id);
    }
}

bool pazaakStart(int deck, int maxWager, bool tutorial, int credits,
                 const PazaakDeck *inventory, const char *opponent, uint32_t seed) {
    if (!art || (uint32_t)deck >= art->rows) return false;
    memset(&g, 0, sizeof(g));
    g.opposingDeck = art->decks+(uint32_t)deck*PAZAAK_SIDE;
    g.opponent = opponent && *opponent ? opponent : text[OPPONENT];
    g.rng = seed ? seed : 0x94ad1685;
    g.tutorial = tutorial;
    if (!tutorial && maxWager > 0 && credits > 0)
        g.maximum = credits < maxWager ? credits : maxWager;
    g.wager = g.maximum;
    g.phase = g.maximum ? BET : BUILD;
    g.lesson = tutorial ? 1 : 0;
    if (inventory) memcpy(g.available, inventory->count, sizeof(g.available));
    for (int i = 0; i < PAZAAK_SIDE; ++i) ++g.available[i];
    if (inventory)
        for (int i = 0; i < PAZAAK_SIDE; ++i) {
            int id = inventory->chosen[i];
            if (id && id <= PAZAAK_CARDS) addCard(id);
        }
    fillDeck();
    return true;
}

// Draw without replacement. Both players share the forty-card main deck;
// only their side hands persist from one set to the next.
static int drawRandom(uint8_t *deck, int left) {
    uint32_t x = g.rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g.rng = x;
    int i = (int)(((uint64_t)x*left) >> 32);
    int card = deck[i];
    deck[i] = deck[left-1];
    return card;
}

static void dealHand(int who, const uint8_t *side) {
    uint8_t deck[PAZAAK_SIDE];
    memcpy(deck, side, sizeof(deck));
    for (int i = 0; i < HAND; ++i) g.hand[who][i] = drawRandom(deck, PAZAAK_SIDE-i);
}

static void beginTurn(int who) {
    Field *f = &g.field[who];
    g.turn = who;
    g.played = false;
    int value = drawRandom(g.shoe, g.left--);
    f->board[f->used++] = (Card){MAIN_CARD, value};
    f->total += value;
    g.delay = .62f;
    if (who == HUMAN && !g.hand[HUMAN][g.cursor]) {
        for (int i = 0; i < HAND; ++i)
            if (g.hand[HUMAN][i]) { g.cursor = i; break; }
    }
}

static void beginSet(void) {
    memset(g.field, 0, sizeof(g.field));
    g.left = SHOE;
    for (int i = 0; i < SHOE; ++i) g.shoe[i] = i%10+1;
    g.phase = TURN;
    beginTurn(g.starter);
    g.starter ^= 1;
}

static bool reversible(int id) {
    return (id >= SWITCH && id <= VARIABLE) || id == BREAKER;
}

static int valueOf(int id, int mode) {
    if (id <= 6) return id;
    if (id < SWITCH) return 6-id;
    int sign = mode & NEGATE ? -1 : 1;
    if (id < VARIABLE) return sign*(id-12);
    if (id == VARIABLE) return sign*(mode & TWO ? 2 : 1);
    if (id == BREAKER) return sign;
    return 0;
}

// Preview, AI and committed plays use the same arithmetic. The in-game
// description (TLK 128424/5) flips positives only, including played hand cards.
static int effect(const Field *f, int id, int mode, Field *commit) {
    int value = valueOf(id, mode);
    int total = f->total;
    if (id == DOUBLE) value = f->board[f->used-1].value;
    if (id == FLIP24 || id == FLIP36) {
        int target = id == FLIP24 ? 2 : 3;
        for (int i = 0; i < f->used; ++i) {
            int n = f->board[i].value;
            if (n != target && n != 2*target) continue;
            total -= 2*n;
            if (commit) commit->board[i].value = -n;
        }
    }
    if (commit) {
        commit->board[commit->used++] = (Card){id, value};
        commit->breaker |= id == BREAKER;
        commit->total = total+value;
    }
    return total+value;
}

static bool automatic(const Field *f) {
    return f->used == BOARD || f->total == LIMIT || (g.played && f->total > LIMIT);
}

static void playCard(int slot, int mode) {
    Field *f = &g.field[g.turn];
    int id = g.hand[g.turn][slot];
    if (!id || g.played || automatic(f)) return;
    effect(f, id, mode, f);
    g.hand[g.turn][slot] = 0;
    g.played = true;
    g.delay = .55f;
}

static int compare(int total, bool breaker, const Field *other) {
    if (total != other->total) return total-other->total;
    return (int)breaker-(int)other->breaker;
}

static void finishTurn(bool stand) {
    Field *f = &g.field[g.turn], *other = &g.field[1-g.turn];
    f->standing = stand || automatic(f);
    if (f->total > LIMIT) g.winner = 1-g.turn;
    else if (f->used == BOARD) g.winner = g.turn;
    else if (f->standing && other->standing) {
        int diff = compare(f->total, f->breaker, other);
        g.winner = diff == 0 ? TIE : diff > 0 ? g.turn : 1-g.turn;
    } else {
        beginTurn(other->standing ? g.turn : 1-g.turn);
        return;
    }
    g.phase = SET_OVER;
    if (g.winner != TIE && ++g.won[g.winner] == MATCH) g.phase = MATCH_OVER;
}

// Rank every legal declaration, including declining to play. Conserve versatile
// cards and win cheaply against a standing opponent. No access to their hand
// or to the order of the shoe is needed.
static int rating(int id, int mode) {
    const Field *f = &g.field[CPU], *other = &g.field[HUMAN];
    int total = id ? effect(f, id, mode, NULL) : f->total;
    if (total > LIMIT) return -1000;
    bool breaker = f->breaker || id == BREAKER;
    int diff = compare(total, breaker, other);
    bool full = f->used+(id != 0) == BOARD;
    int cost = id ? 6 + (reversible(id) ? 2 : 0) + (id >= VARIABLE ? 1 : 0) : 0;
    if (full || (other->standing && diff > 0)) return 200-cost;
    if (other->standing && !diff) return 125-cost;
    if (other->standing && total == LIMIT) return -500;
    if (total == LIMIT) return 120+breaker*5-cost;
    if (total >= 17 && !other->standing && diff >= 0) return 76+9*(total-17)-cost;
    // While forced to hit, leave room for the next draw. A deeply negative
    // total after a flip often makes a nine-card win possible.
    int room = LIMIT-total;
    return 40 + (room < 10 ? room : 10) - cost;
}

static void opponentMove(void) {
    Field *f = &g.field[CPU], *other = &g.field[HUMAN];
    if (!g.played) {
        int best = rating(0, 0), slot = -1, mode = 0;
        for (int i = 0; i < HAND; ++i) {
            int id = g.hand[CPU][i];
            if (!id) continue;
            int variants = id == VARIABLE ? 4 : reversible(id) ? 2 : 1;
            for (int j = 0; j < variants; ++j) {
                int score = rating(id, j);
                if (score > best) { best = score; slot = i; mode = j; }
            }
        }
        if (slot >= 0) { playCard(slot, mode); return; }
    }
    int diff = compare(f->total, f->breaker, other);
    finishTurn(diff >= 0 && (other->standing || f->total >= 17));
}

static bool complete(PazaakResult *out, bool forfeited) {
    bool won = !forfeited && g.winner == HUMAN;
    out->result = won;
    out->forfeited = forfeited;
    out->wager = g.phase >= TURN ? g.wager : 0;
    out->creditDelta = won ? out->wager : -out->wager;
    memcpy(out->chosen, g.chosen, sizeof(out->chosen));
    g.phase = IDLE;
    return true;
}

static void bet(int change) {
    if (change > g.maximum-g.wager) g.wager = g.maximum;
    else if (change < 1-g.wager) g.wager = 1;
    else g.wager += change;
}

static void build(uint32_t down) {
    int id = g.cursor+1;
    if (down & KEY_DLEFT) g.cursor = (g.cursor+PAZAAK_CARDS-1)%PAZAAK_CARDS;
    else if (down & KEY_DRIGHT) g.cursor = (g.cursor+1)%PAZAAK_CARDS;
    else if (down & KEY_DUP) g.cursor = (g.cursor+18)%24;
    else if (down & KEY_DDOWN) g.cursor = (g.cursor+6)%24;
    else if (down & KEY_X) removeCard(id);
    else if (down & KEY_A) addCard(id);
    else if (down & KEY_Y) {
        while (g.selected) removeCard(g.chosen[g.selected-1]);
    } else if (down & KEY_R) fillDeck();
    else if ((down & KEY_START) && g.selected == PAZAAK_SIDE) g.prompt = DEAL;
    else if ((down & KEY_B) && g.maximum) g.phase = BET;
    else if (down & KEY_B) g.prompt = QUIT;
    if (g.cursor == PAZAAK_CARDS) g.cursor = down & KEY_DUP ? 17 : 5;
}

// The touch screen selects a card without spending it. Actions below the
// selection carry the same semantics as the physical controls.
static uint32_t touch(int x, int y) {
    if (g.lesson) {
        if (y < 197) return 0;
        return x < 105 ? KEY_DLEFT : x < 214 ? KEY_B : KEY_A;
    }
    if (g.prompt) return y < 159 || y > 185 ? 0 : x < 160 ? KEY_B : KEY_A;
    if (g.phase >= SET_OVER) return y >= 159 && y <= 185 ? KEY_A : 0;
    if (g.phase == BET) {
        if (y >= 91 && y < 118) return x < 83 ? KEY_DDOWN : x < 160 ? KEY_DLEFT : x < 237 ? KEY_DRIGHT : KEY_DUP;
        if (y >= 123 && y < 150) return x < 160 ? KEY_L : KEY_R;
        if (y >= 174 && y < 201) return x < 160 ? KEY_B : KEY_A;
    } else if (g.phase == BUILD) {
        if (y >= 25 && y < 153 && x >= 10 && x < 310) {
            int id = (y-25)/32*6+(x-10)/50;
            if (id < PAZAAK_CARDS) g.cursor = id;
            else return KEY_SELECT;
        }
        if (y >= 167 && y < 194) return x < 80 ? KEY_A : x < 160 ? KEY_X : x < 240 ? KEY_Y : KEY_R;
        if (y >= 200 && y < 227) return x < 100 ? KEY_B : KEY_START;
    } else {
        if (y >= 26 && y < 90) g.cursor = x/80;
        if (y >= 131 && y < 158) return x < 106 ? KEY_X : x < 212 ? KEY_Y : KEY_A;
        if (y >= 163 && y < 190) return x < 160 ? KEY_L : KEY_R;
        if (y >= 199 && y < 226) return x < 160 ? KEY_B : KEY_SELECT;
    }
    return 0;
}

bool pazaakInput(uint32_t down, int x, int y, float dt, PazaakResult *out) {
    if (g.phase == IDLE) return false;
    if ((down & KEY_TOUCH) && (unsigned)x < 320 && (unsigned)y < 240) down = touch(x, y);
    if (g.lesson) {
        if (down & (KEY_B | KEY_SELECT)) g.lesson = 0;
        else if ((down & KEY_DLEFT) && g.lesson > 1) --g.lesson;
        else if (down & (KEY_A | KEY_DRIGHT)) {
            int last = g.tutorial && g.phase == BUILD ? 1 : (NAME-LESSON)/2;
            if (++g.lesson > last) g.lesson = 0;
        }
    } else if (g.prompt) {
        if (down & KEY_B) g.prompt = NONE;
        else if (down & KEY_A) {
            if (g.prompt == QUIT) return complete(out, true);
            g.prompt = NONE;
            dealHand(HUMAN, g.chosen);
            dealHand(CPU, g.opposingDeck);
            g.cursor = 0;
            beginSet();
            if (g.tutorial) g.lesson = 2;
        }
    } else if (g.phase >= SET_OVER) {
        if (down & KEY_A) {
            if (g.phase == MATCH_OVER) return complete(out, false);
            beginSet();
        }
    } else if (down & KEY_SELECT) g.lesson = 1;
    else if (g.phase == BET) {
        if (down & KEY_B) g.prompt = QUIT;
        else if (down & KEY_A) g.phase = BUILD;
        else if (down & KEY_L) g.wager = 1;
        else if (down & KEY_R) g.wager = g.maximum;
        else if (down & KEY_DRIGHT) bet(1);
        else if (down & KEY_DLEFT) bet(-1);
        else if (down & KEY_DUP) bet(10);
        else if (down & KEY_DDOWN) bet(-10);
    } else if (g.phase == BUILD) build(down);
    else if (down & KEY_B) g.prompt = QUIT;
    else if (automatic(&g.field[g.turn])) {
        if ((g.delay -= dt) <= 0) finishTurn(true);
    } else if (g.turn == CPU) {
        if ((g.delay -= dt) <= 0) opponentMove();
    } else {
        int id = g.hand[HUMAN][g.cursor];
        if (down & KEY_L) finishTurn(true);
        else if (down & KEY_R) finishTurn(false);
        else if (down & KEY_DLEFT) g.cursor = (g.cursor+HAND-1)%HAND;
        else if (down & KEY_DRIGHT) g.cursor = (g.cursor+1)%HAND;
        else if ((down & KEY_X) && reversible(id)) g.mode[g.cursor] ^= NEGATE;
        else if ((down & KEY_Y) && id == VARIABLE) g.mode[g.cursor] ^= TWO;
        else if (down & KEY_A) playCard(g.cursor, g.mode[g.cursor]);
    }
    return false;
}

#ifdef __3DS__
static int tip(int id) {
    return TIP + (id < VARIABLE ? (id-1)/6 : id-VARIABLE+3);
}

static const char *cardText(char buf[12], int id, int8_t value, bool undeclared) {
    if (id == FLIP24) return "2&4";
    if (id == FLIP36) return "3&6";
    if (id == DOUBLE && !value) return "D";
    if (id == VARIABLE && undeclared) return "1/2";
    if (id == BREAKER && undeclared) return "1T";
    if (id == BREAKER) snprintf(buf, 12, "%+dT", value);
    else if (id == DOUBLE) snprintf(buf, 12, "D%d", value);
    else if (undeclared && reversible(id)) snprintf(buf, 12, "+/-%d", value);
    else if (id == MAIN_CARD) snprintf(buf, 12, "%d", value);
    else snprintf(buf, 12, "%+d", value);
    return buf;
}

static void card(int x, int y, int id, int value, bool large, bool undeclared) {
    int face = id >= VARIABLE ? SPECIAL : id >= SWITCH ? (value < 0 ? RED_BLUE : BLUE_RED) :
               id == MAIN_CARD && value > 0 ? GREEN : value < 0 ? RED : BLUE;
    int w = large ? 46 : 30, h = large ? 56 : 31;
    uiBlit(x, y, w, h, large ? art->large[face] : art->small[face]);
    char buf[12];
    const char *title = cardText(buf, id, value, undeclared);
    int baseline = y+(large ? 16 : 6);
    uiRect(x+3, baseline, w-6, 14, 0);
    if (!large && strlen(title) > 2) uiLabel(x+4, baseline, w-8, title, PALE);
    else uiCenter(x+w/2, baseline, title, PALE);
}

static void setupTop(void) {
    uiBlit(0, 0, 400, 240, art->setup);
    uiRect(36, 16, 329, 15, 0);
    uiLabel(40, 16, 112, text[AVAILABLE], MINT);
    uiLabel(159, 16, 108, text[CHOOSE_DECK], GOLD);
    uiLabel(276, 16, 88, text[CHOSEN], MINT);
    for (int i = 0; i < PAZAAK_CARDS; ++i) {
        int x = 36+i%6*40, y = 35+i/6*34;
        if (i == g.cursor) uiRect(x-2, y-2, 34, 35, GOLD);
        if (g.available[i]) card(x, y, i+1, valueOf(i+1, 0), false, true);
        else if (i == g.cursor) uiRect(x, y, 30, 31, 0x2104);
    }
    for (int i = 0; i < g.selected; ++i) {
        int id = g.chosen[i];
        card(294+i%2*40, 35+i/2*34, id, valueOf(id, 0), false, true);
    }
    uiRect(34, 168, 235, 49, 0x0082);
    uiLabel(39, 170, 223, text[NAME+g.cursor], GOLD);
    uiParagraph(39, 185, 222, text[tip(g.cursor+1)], PALE);
    char count[24];
    snprintf(count, sizeof(count), "%d / 10", g.selected);
    uiRect(276, 204, 89, 15, 0);
    uiCenter(320, 204, count, g.selected == PAZAAK_SIDE ? MINT : GOLD);
}

void pazaakTop(void) {
    if (g.phase < TURN) { setupTop(); return; }
    uiBlit(0, 0, 400, 240, art->table);
    for (int who = 0; who < 2; ++who) {
        const Field *f = &g.field[who];
        int x = who ? 211 : 46;
        bool active = g.phase == TURN && g.turn == who;
        uiRect(x, 23, 144, 15, 0);
        uiLabel(x+2, 23, 114, who ? g.opponent : text[PLAYER], active ? GOLD : MINT);
        char score[16];
        snprintf(score, sizeof(score), "%d%s", f->total, f->breaker ? "T" : "");
        uiLabel(x+116, 23, 28, score, f->total > LIMIT ? 0xfbe9 : PALE);
        int sx = who ? 343 : 51;
        for (int s = 0; s < MATCH; ++s) {
            uiRect(sx, 46+s*19, 9, 14, s < g.won[who] ? GOLD : 0x2104);
            uiRect(sx+1, 47+s*19, 7, 2, s < g.won[who] ? PALE : DIM);
        }
        for (int i = 0; i < f->used; ++i) {
            Card c = f->board[i];
            card((who ? 216 : 79)+i%3*37, 41+i/3*34, c.id, c.value, false, false);
        }
        for (int i = 0; i < HAND; ++i) {
            int id = g.hand[who][i];
            if (!id) continue;
            int left = x+i*37;
            if (who) uiBlit(left, 153, 30, 31, art->small[BACK]);
            else card(left, 153, id, valueOf(id, g.mode[i]), false, false);
        }
        uiRect(x, 186, 144, 15, 0);
        uiLabel(x+4, 186, 136, text[who ? CPU_HAND : PLAYER_HAND], DIM);
        uiRect(x, 201, 144, 17, 0);
        const char *status = f->total > LIMIT && (g.phase != TURN || automatic(f)) ? "Bust" :
                             f->used == BOARD ? "Full board" : f->standing ? text[STAND] :
                             active ? (who ? g.opponent : text[PLAYER]) : "";
        uiLabel(x+4, 202, 136, status, active ? GOLD : MINT);
    }
    uiRect(46, 220, 309, 15, 0x0082);
    char status[56];
    snprintf(status, sizeof(status), "%d   :   %d         %s  %d", g.won[HUMAN], g.won[CPU], text[WAGER], g.wager);
    uiCenter(200, 220, status, PALE);
}

static void setupBottom(void) {
    uiCenter(160, 6, text[CHOOSE_DECK], GOLD);
    for (int i = 0; i < PAZAAK_CARDS; ++i) {
        int x = 10+i%6*50, y = 25+i/6*32, used = 0;
        for (int j = 0; j < g.selected; ++j) used += g.chosen[j] == i+1;
        bool selected = i == g.cursor;
        uiRect(x, y, 48, 30, selected ? GOLD : used ? 0x352e : 0x1269);
        uiRect(x+1, y+1, 46, 28, selected ? 0x1206 : 0x0082);
        char buf[24];
        int id = i+1;
        uiCenter(x+24, y+1, cardText(buf, id, valueOf(id, 0), true),
                 id >= VARIABLE ? GOLD : id <= 6 ? 0x869f : id < SWITCH ? 0xfbef : PALE);
        uint32_t total = g.available[i]+used;
        snprintf(buf, sizeof(buf), "%d/%lu", used, (unsigned long)total);
        uiLabel(x+10, y+14, 36, buf, used ? MINT : DIM);
    }
    uiButton(260, 121, 48, "Help", false);
    uiCenter(160, 153, "Chosen / owned", DIM);
    uiButton(8, 167, 73, "A  Add", false);
    uiButton(85, 167, 72, "X  Remove", false);
    uiButton(161, 167, 73, "Y  Clear", false);
    uiButton(238, 167, 74, "R  Fill", false);
    uiButton(8, 200, 90, "B  Back", false);
    char buf[40];
    snprintf(buf, sizeof(buf), "START   %s   %d / 10", text[PLAY], g.selected);
    uiButton(103, 200, 209, buf, g.selected == PAZAAK_SIDE);
}

static void wagerBottom(void) {
    uiCenter(160, 15, g.opponent, MINT);
    uiCenter(160, 35, text[ASK_WAGER], GOLD);
    uiLabel(60, 53, 142, text[MAX_WAGER], DIM);
    char value[24];
    snprintf(value, sizeof(value), "%d", g.maximum);
    uiLabel(205, 53, 100, value, PALE);
    snprintf(value, sizeof(value), "%d", g.wager);
    uiCenter(160, 72, value, GOLD);
    uiButton(8, 91, 73, "-10", false);
    uiButton(85, 91, 72, "-1", false);
    uiButton(161, 91, 73, "+1", false);
    uiButton(238, 91, 74, "+10", false);
    uiButton(8, 123, 149, "L   Min", g.wager == 1);
    uiButton(162, 123, 150, "R   Max", g.wager == g.maximum);
    uiButton(8, 174, 149, text[CANCEL], false);
    uiButton(162, 174, 150, text[WAGER], true);
    uiCenter(160, 208, "D-pad: adjust    A: accept    B: quit", DIM);
}

static void turnBottom(void) {
    const Field *f = &g.field[HUMAN];
    bool player = g.turn == HUMAN && !automatic(f);
    int id = g.hand[HUMAN][g.cursor];
    bool can = player && id && !g.played;
    if (can) {
        uiLabel(12, 6, 216, text[NAME+id-1], GOLD);
        char buf[24];
        int next = effect(f, id, g.mode[g.cursor], NULL);
        snprintf(buf, sizeof(buf), "%d -> %d", f->total, next);
        uiLabel(233, 6, 78, buf, next > LIMIT ? 0xfbe9 : MINT);
    } else uiCenter(160, 6, g.turn == CPU ? g.opponent : text[PLAYER_HAND], MINT);
    for (int i = 0; i < HAND; ++i) {
        int c = g.hand[HUMAN][i];
        int x = 17+80*i;
        uiRect(x-3, 26, 52, 62, player && i == g.cursor ? GOLD : 0x1269);
        uiRect(x-2, 27, 50, 60, 0);
        if (c) card(x, 29, c, valueOf(c, g.mode[i]), true, false);
    }
    if (can) uiParagraph(12, 93, 296, text[tip(id)], PALE);
    else if (g.turn == CPU) uiCenter(160, 100, text[CPU_HAND], DIM);
    else if (player) uiCenter(160, 100, g.played ? "One hand card per turn" : text[SELECT_CARD], DIM);
    else uiCenter(160, 100, f->total > LIMIT ? "Bust" : text[STAND], MINT);
    uiButton(7, 131, 96, "X   +/-", can && reversible(id));
    uiButton(111, 131, 96, "Y   1 / 2", can && id == VARIABLE);
    uiButton(215, 131, 98, "A   Play card", can);
    uiButton(7, 163, 149, "L   Stand", player);
    uiButton(163, 163, 150, "R   End turn", player);
    uiButton(7, 199, 149, "B   Forfeit", false);
    uiButton(163, 199, 150, "SELECT   Rules", false);
}

void pazaakBottom(void) {
    uiBegin(true);
    uiRect(4, 4, 312, 232, 0x0082);
    if (g.lesson) {
        uiLabel(18, 10, 219, text[RULES], GOLD);
        char page[12];
        snprintf(page, sizeof(page), "%u / %d", (unsigned)(uint8_t)g.lesson, (NAME-LESSON)/2);
        uiLabel(250, 10, 62, page, MINT);
        int first = LESSON+(g.lesson-1)*2;
        uiParagraph(14, 30, 292, text[first], PALE);
        uiParagraph(14, 114, 292, text[first+1], MINT);
        uiButton(8, 197, 94, "<", false);
        uiButton(110, 197, 99, "B   Close", false);
        uiButton(217, 197, 95, "A   Next", true);
    } else if (g.prompt) {
        bool quit = g.prompt == QUIT;
        int label = !quit ? ASK_DECK : g.phase < TURN ? CANCEL : FORFEIT;
        uiCenter(160, 63, text[label], GOLD);
        if (quit && g.phase == TURN && g.wager) {
            char amount[20];
            snprintf(amount, sizeof(amount), "-%d", g.wager);
            uiCenter(160, 95, amount, 0xfbe9);
        }
        uiButton(15, 159, 139, "B   Back", false);
        uiButton(165, 159, 139, quit ? "A   Quit" : "A   Deal", true);
    } else if (g.phase >= SET_OVER) {
        int label = g.phase == MATCH_OVER ? (g.winner == HUMAN ? MATCH_WON : MATCH_LOST) :
                    g.winner == TIE ? SET_TIED : g.winner == HUMAN ? SET_WON : SET_LOST;
        uiCenter(160, 51, text[label], GOLD);
        char buf[48];
        snprintf(buf, sizeof(buf), "%d  :  %d", g.won[HUMAN], g.won[CPU]);
        uiCenter(160, 80, buf, PALE);
        if (g.phase == MATCH_OVER && g.wager) {
            snprintf(buf, sizeof(buf), "%+d", g.winner == HUMAN ? g.wager : -g.wager);
            uiCenter(160, 107, buf, g.winner == HUMAN ? MINT : 0xfbe9);
        }
        uiButton(56, 159, 208, text[CONTINUE], true);
    } else if (g.phase == BET) wagerBottom();
    else if (g.phase == BUILD) setupBottom();
    else turnBottom();
    uiPresent();
}
#endif
