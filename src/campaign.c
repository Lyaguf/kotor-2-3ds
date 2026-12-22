#include "campaign.h"
#include "ui.h"
#include "language.h"
#include "battle.h"
#include "field.h"
#include "squad.h"
#include <stdlib.h>
#include <string.h>

enum { MAX_MODULES = 96, WIDTH = 264, HEIGHT = 120, PIXELS = WIDTH * HEIGHT };
typedef struct {
    char module[7], area[7], title[64];
    u8 source, map;
} Entry;

static Entry entries[MAX_MODULES];
static const char *const sources[] = { "Base", "Patched", "Added" };
static u8 (*maps)[PIXELS];
static u16 palette[256], image[PIXELS];
static int count, current;
static bool dirty, fighting, unavailable;

bool campaignLoad(FILE *file) {
    u32 sizes[2];
    if (!fread(sizes, sizeof(sizes), 1, file) || !sizes[0] || sizes[0] > MAX_MODULES ||
        !sizes[1] || sizes[1] > sizes[0]) return false;
    count = sizes[0];
    if (!fread(palette, sizeof(palette), 1, file) ||
        fread(entries, sizeof(Entry), sizes[0], file) != sizes[0]) return false;
    for (int i = 0; i < count; ++i) {
        const Entry *entry = &entries[i];
        if (entry->map >= sizes[1] || entry->source >= 3 || entry->module[6] ||
            entry->area[6] || entry->title[63]) return false;
    }
    maps = malloc(sizes[1] * sizeof(*maps));
    if (!maps || fread(maps, sizeof(*maps), sizes[1], file) != sizes[1]) {
        campaignExit();
        return false;
    }
    current = 0;
    return true;
}

void campaignExit(void) {
    free(maps);
    maps = NULL;
}

void campaignOpen(void) {
    battleEnterArea(entries[current].module);
    dirty = true;
}

// The three-letter region suffixes form contiguous runs in module order.
static int groupStart(int index) {
    while (index && !strcmp(entries[index-1].module+3, entries[index].module+3)) --index;
    return index;
}

static const struct {
    const char *label;
    u32 key;
} buttons[] = {
    { "< Zone", KEY_L }, { "< Area", KEY_LEFT }, { "Back", KEY_B },
    { "Area >", KEY_RIGHT }, { "Zone >", KEY_R }
};
enum { LEFT = 22, TOP = 195, STEP = 56, SPAN = 52, BUTTONS = sizeof(buttons)/sizeof(buttons[0]) };

bool campaignInput(u32 down, touchPosition touch, float dt) {
    if (unavailable) {
        if ((down & (KEY_A|KEY_B)) || ((down & KEY_TOUCH) && touch.py >= 190)) {
            unavailable = false;
            dirty = true;
        }
        return false;
    }
    if (fighting) {
        if (battleInput(down, touch, dt)) {
            fighting = false;
            dirty = true;
        }
        return false;
    }
    bool tap = (down & KEY_TOUCH) && touch.px >= 27 && touch.px < 293 && touch.py >= 161 && touch.py < 189;
    if (battleRemaining() && ((down & (KEY_A|KEY_X)) || tap)) {
        fieldEntry((down & KEY_X) || (tap && touch.px >= 160));
        fighting = battleStart();
        if (!fighting) unavailable = dirty = true;
        return false;
    }
    if ((down & KEY_TOUCH) && touch.py >= TOP && touch.py < TOP+27) {
        for (int i = 0; i < BUTTONS; ++i) {
            int x = LEFT + i*STEP;
            if (touch.px >= x && touch.px < x+SPAN) down |= buttons[i].key;
        }
    }
    if (down & KEY_B) return true;
    int next = current;
    if (down & (KEY_L | KEY_UP)) {
        next = groupStart((groupStart(current) + count-1) % count);
    } else if (down & (KEY_R | KEY_DOWN)) {
        do {
            next = (next+1) % count;
        } while (next && !strcmp(entries[current].module+3, entries[next].module+3));
    } else if (down & KEY_LEFT) {
        next = (current + count-1) % count;
    } else if (down & KEY_RIGHT) {
        next = (current+1) % count;
    }
    if (next != current) {
        current = next;
        campaignOpen();
    }
    return false;
}

void campaignTop(void) {
    const Entry *entry = &entries[current];
    uiCenter(200,16,entry->title,GOLD);
    uiRect(18,37,364,1,0x23ed);
    const u8 *indices = maps[entry->map];
    for (int i = 0; i < PIXELS; ++i) image[i] = palette[indices[i]];
    uiBlit(68,47,WIDTH,HEIGHT,image);
    uiLabel(25,172,80,entry->module,MINT);
    uiLabel(291,172,85,sources[entry->source],DIM);
    uiCenter(200,172,entry->area,PALE);
    if (battleRemaining()) uiCenter(200,204,"Circle Pad: Move    C Stick: Look    L: Pause",MINT);
    else uiCenter(200,204,"Atlas",MINT);
}

void campaignHud(void) {
    if (fighting) { battleHud(); return; }
    if (!dirty) return;
    dirty = false;
    const Entry *entry = &entries[current];
    char text[64];
    uiBegin(true);
    if (unavailable) {
        uiCenter(160,22,"Battle",GOLD);
        uiParagraph(28,85,264,"Cannot load the combat scene. Check the game data.",PALE);
        uiButton(27,194,266,"Back",true);
        uiPresent();
        return;
    }
    snprintf(text, sizeof(text), "%s  %d/%d", languageText("Atlas"), current+1, count);
    uiLabel(27, 22, 99, text, MINT);
    uiCenter(164, 22, entry->module, GOLD);
    if (battleRemaining()) {
        snprintf(text, sizeof(text), "%s  %d", languageText("Enemies"), battleRemaining());
        uiLabel(209,22,82,text,GOLD);
    }
    uiLabel(27, 49, 266, entry->title, PALE);
    for (int i = 0; i < squad.count; ++i) {
        int x = 28+i*90, id = squad.members[i];
        uiBlit(x+26,74,32,32,crewPortrait(id));
        uiLabel(x+4,110,80,crew[id][0].name,PALE);
    }
    if (battleRemaining()) {
        uiCenter(160,137,"Choose an entry point",MINT);
        uiButton(27,161,130,"A: Entrance",false);
        uiButton(163,161,130,"X: Near enemies",true);
    } else uiCenter(160,155,"No active enemies",DIM);
    for (int i = 0; i < BUTTONS; ++i)
        uiButton(LEFT + i*STEP, TOP, SPAN, buttons[i].label, false);
    uiPresent();
}
