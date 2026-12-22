// Include the rules unit so deterministic edge cases can start mid-set.
#undef NDEBUG
#include <assert.h>
#include "../src/pazaak.c"

static PazaakResult result;

static bool key(uint32_t buttons) {
    return pazaakInput(buttons, 0, 0, 1, &result);
}

static void tap(int x, int y) {
    assert(!pazaakInput(KEY_TOUCH, x, y, 0, &result));
}

static void setup(void) {
    PazaakDeck deck = {0};
    pazaakAdd(&deck, "G_I_PazCard_019", 2);
    pazaakAdd(&deck, "g_i_pazcard_023", 1);
    pazaakAdd(&deck, "g_i_pazcard_0234", 1);
    pazaakAdd(&deck, "g_i_pazcard_000", 1);
    pazaakAdd(&deck, "g_i_pazdeck", 1);
    deck.chosen[0] = VARIABLE;
    deck.chosen[1] = FLIP36;
    assert(pazaakStart(1, 500, false, 34, &deck, "Mebla", 31));
    assert(g.wager == 34 && g.phase == BET);
    tap(28, 99);
    key(KEY_DLEFT);
    assert(g.wager == 23);
    tap(210, 178);
    assert(g.phase == BUILD && g.chosen[0] == VARIABLE && g.chosen[1] == FLIP36);
    key(KEY_Y);
    key(KEY_START);
    assert(!g.prompt && g.selected == 0);
    tap(26, 132);
    key(KEY_A);
    key(KEY_A);
    key(KEY_A);
    assert(g.selected == 2 && g.chosen[1] == VARIABLE);
    key(KEY_X);
    tap(225, 133);
    key(KEY_A);
    key(KEY_A);
    assert(g.selected == 2 && g.chosen[1] == FLIP36);
    key(KEY_R);
    tap(212, 215);
    assert(g.prompt == DEAL);
    key(KEY_B);
    assert(g.phase == BUILD && !g.prompt);
    key(KEY_START);
    key(KEY_A);
    key(KEY_B);
    assert(key(KEY_A));
    assert(result.forfeited && !result.result && result.creditDelta == -23 && result.wager == 23);
    assert(result.chosen[1] == FLIP36 && !key(KEY_A));
    assert(pazaakStart(1, 10, false, 100, NULL, NULL, 21));
    key(KEY_B);
    assert(key(KEY_A) && result.creditDelta == 0);
    assert(pazaakStart(1, 10, true, 100, NULL, NULL, 21));
    assert(g.phase == BUILD && !g.wager && g.lesson);
    key(KEY_A);
    key(KEY_START);
    key(KEY_A);
    assert(g.phase == TURN && g.lesson && g.turn == HUMAN);
    key(KEY_B);
    assert(!g.lesson && g.phase == TURN);
}

static void scenario(int total, int value, int id, int opposingTotal) {
    g.phase = TURN;
    g.cursor = HUMAN;
    g.turn = HUMAN;
    g.played = false;
    g.field[HUMAN] = (Field){.used=1, .total=total, .board={{MAIN_CARD, value}}};
    g.field[CPU] = (Field){.standing=true, .total=opposingTotal};
    g.hand[HUMAN][0] = id;
    g.mode[0] = 0;
    g.won[HUMAN] = g.won[CPU] = 0;
}

static void special(void) {
    scenario(22, 7, VARIABLE, 19);
    tap(48, 138);
    tap(146, 138);
    tap(262, 138);
    assert(g.field[HUMAN].total == 20 && !g.hand[HUMAN][0]);
    key(0);
    assert(g.phase == SET_OVER && g.winner == HUMAN);
    scenario(12, 4, DOUBLE, 17);
    g.hand[HUMAN][1] = 4;
    key(KEY_A);
    key(KEY_DRIGHT);
    key(KEY_A);
    assert(g.field[HUMAN].total == 16 && g.hand[HUMAN][1] == 4);
    key(KEY_L);
    assert(g.winner == CPU);
    for (int id = FLIP24; id <= FLIP36; ++id) {
        int n = id == FLIP24 ? 2 : 3;
        scenario(n*2, n, id, 19);
        Field *f = &g.field[HUMAN];
        f->board[f->used++] = (Card){12+2*n, 2*n};
        f->board[f->used++] = (Card){6+n, -n};
        key(KEY_A);
        assert(f->total == -4*n && f->board[2].value == -n && f->board[1].value == -2*n);
        assert(f->used == 4 && f->board[3].id == id);
    }
    scenario(21, 9, BREAKER, 20);
    key(KEY_X);
    key(KEY_A);
    key(0);
    assert(g.winner == HUMAN && g.won[HUMAN] == 1);
    scenario(19, 9, BREAKER, 20);
    g.field[CPU].breaker = true;
    key(KEY_A);
    key(0);
    assert(g.winner == TIE && !g.won[HUMAN] && !g.won[CPU]);
    key(KEY_A);
    assert(!g.hand[HUMAN][0] && g.turn == CPU && !g.field[HUMAN].breaker);
    scenario(13, 3, 7, 20);
    g.field[HUMAN].used = 8;
    key(KEY_A);
    key(0);
    assert(g.winner == HUMAN);
    scenario(21, 3, 7, 15);
    g.field[HUMAN].used = 9;
    key(KEY_A);
    assert(g.winner == CPU && g.hand[HUMAN][0] == 7);
    scenario(20, 6, 8, 20);
    key(KEY_A);
    assert(g.winner == TIE && g.hand[HUMAN][0] == 8);
    scenario(22, 8, 8, 19);
    key(KEY_R);
    assert(g.winner == CPU);
    scenario(20, 10, 0, 22);
    g.field[HUMAN].standing = true;
    g.field[CPU].standing = false;
    g.field[CPU].used = 1;
    g.field[CPU].board[0].value = 8;
    g.turn = CPU;
    memset(g.hand[CPU], 0, HAND);
    g.hand[CPU][2] = VARIABLE;
    key(0);
    assert(g.field[CPU].total == 20 && !g.hand[CPU][2]);
    key(0);
    assert(g.winner == TIE);
}

static void replay(uint32_t row, uint32_t seed) {
    assert(pazaakStart(row, 100, false, 92, NULL, NULL, seed));
    key(KEY_A);
    key(KEY_START);
    key(KEY_A);
    int counts[PAZAAK_CARDS+1] = {0};
    for (int i = 0; i < PAZAAK_SIDE; ++i) ++counts[g.opposingDeck[i]];
    for (int i = 0; i < HAND; ++i) assert(--counts[g.hand[CPU][i]] >= 0);
    for (int turns = 0; turns < 512; ++turns) {
        // Deal conservation, including ties and the standing player's skipped turns.
        int shoe[11] = {0};
        for (int i = 0; i < g.left; ++i) ++shoe[g.shoe[i]];
        for (int who = 0; who < 2; ++who) {
            Field *f = &g.field[who];
            assert(f->used <= BOARD);
            int total = 0;
            for (int i = 0; i < f->used; ++i) {
                Card c = f->board[i];
                if (!c.id) ++shoe[abs(c.value)];
                total += c.value;
            }
            assert(total == f->total);
        }
        for (int i = 1; i <= 10; ++i) assert(shoe[i] == 4);
        if (g.phase == MATCH_OVER) {
            int won = g.won[HUMAN] == 3;
            assert(won || g.won[CPU] == 3);
            assert(key(KEY_A) && result.result == won && !result.forfeited);
            assert(result.creditDelta == (won ? 92 : -92));
            assert(!key(KEY_A));
            return;
        }
        if (g.phase == SET_OVER) key(KEY_A);
        else if (g.turn == CPU || automatic(&g.field[HUMAN])) key(0);
        else {
            int total = g.field[HUMAN].total;
            int id = g.hand[HUMAN][g.cursor];
            if (!g.played && id && total+valueOf(id, 0) == 20) key(KEY_A);
            else key(total >= 17 ? KEY_L : KEY_R);
        }
    }
    assert(!"Match failed to terminate");
}

int main(int argc, char **argv) {
    assert(argc == 2);
    FILE *f = fopen(argv[1], "rb");
    uint32_t rows;
    assert(f && fread(&rows, sizeof(rows), 1, f));
    size_t n = rows*PAZAAK_SIDE;
    uint8_t *expected = malloc(n);
    assert(expected && fread(expected, n, 1, f));
    long pos = ftell(f);
    fseek(f, 0, SEEK_END);
    uint32_t len = ftell(f)-pos;
    fseek(f, pos, SEEK_SET);
    assert(!pazaakLoad(f, len-1));
    fseek(f, pos, SEEK_SET);
    assert(pazaakLoad(f, len) && art->rows == rows && !memcmp(art->decks, expected, n));
    free(expected);
    fclose(f);
    setup();
    special();
    unsigned wins = 0;
    for (uint32_t i = 0; i < rows; ++i) {
        for (uint32_t seed = 1; seed <= 64; ++seed) {
            replay(i, seed*0x9e3779b9u);
            wins += result.result;
        }
    }
    assert(wins && wins < rows*64);
    printf("%u decks, %u matches: %u wins, %u losses\n", (unsigned)rows, (unsigned)rows*64,
           wins, (unsigned)rows*64-wins);
    pazaakFree();
}
