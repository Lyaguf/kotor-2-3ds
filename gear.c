#include "gear.h"
#include "ui.h"
#include <string.h>

// Slots follow the PC equipment window, left to right. The handheld round
// resolves one weapon, so the left weapon is a ready-to-swap reserve.
enum Slot { IMPLANT, HEAD, HANDS, ARM_L, ARMOR, ARM_R, RESERVE, BELT, WEAPON };
enum { EMPTY, PISTOL, BLADE, LASER, CLOTHES, JACKET, ROBE, SUIT, PLATING, IMPACT, SHOCK,
       ITEM_COUNT = 27, ROWS = 5 };
typedef struct { u16 icon[22*22], tile[40*40]; } Art;
typedef struct {
    u16 slots, members;
    u8 hp, attack, defense, damage;
    char name[40];
    Art art;
} Item;
static Art emptyArt[2][GEAR_SLOTS];
static Item items[ITEM_COUNT+1];
static char descriptions[IMPACT][320];

static bool fits(int id, int slot, int item) {
    if (id == CREW_T3 && slot == WEAPON) return item == LASER;
    return !item || (item <= ITEM_COUNT && (items[item].members & (1 << id)) &&
                     (items[item].slots & (1 << slot)));
}

bool gearLoad(FILE *file) {
    u16 count;
    if (!fread(&count, sizeof(count), 1, file) || count != ITEM_COUNT ||
        !fread(emptyArt, sizeof(emptyArt), 1, file)) return false;
    int options[CREW_COUNT][GEAR_SLOTS] = {0};
    for (int i = 1; i <= count; ++i) {
        if (i <= IMPACT) {
            char *text = descriptions[i-1];
            if (!fread(text, sizeof(descriptions[0]), 1, file) || text[319]) return false;
        }
        Item *item = items+i;
        if (!fread(item, sizeof(*item), 1, file) || !item->name[0] || item->name[39] ||
            !item->slots || item->slots >= 1 << GEAR_SLOTS ||
            !item->members || item->members >= 1 << CREW_COUNT) return false;
        if (i > IMPACT && (item->slots & ((1 << WEAPON) | (1 << ARMOR) | (1 << RESERVE)))) return false;
        for (int id = 0; id < CREW_COUNT; ++id)
            for (int slot = 0; slot < GEAR_SLOTS; ++slot)
                if (fits(id, slot, i) && ++options[id][slot] >= ROWS) return false;
    }
    return true;
}

void gearInit(Squad *s) {
    static const u8 initial[CREW_COUNT][GEAR_SLOTS] = {
        [CREW_T3] = {[ARM_R] = SHOCK, [WEAPON] = LASER},
        [CREW_EXILE] = {[ARMOR] = CLOTHES, [WEAPON] = PISTOL},
        [CREW_ATTON] = {[ARMOR] = JACKET, [WEAPON] = PISTOL},
        [CREW_KREIA] = {[ARMOR] = ROBE, [WEAPON] = BLADE},
    };
    memcpy(s->gear, initial, sizeof(initial));
}

bool gearValid(const Squad *s) {
    for (int id = 0; id < CREW_COUNT; ++id) {
        u32 used = 0;
        for (int slot = 0; slot < GEAR_SLOTS; ++slot) {
            int item = s->gear[id][slot];
            if (!fits(id, slot, item)) return false;
            if (item && (used & (1u << item))) return false;
            used |= 1u << item;
        }
    }
    return true;
}

static int variant(int item) {
    return !item ? LOADOUT_EMPTY : item == BLADE ? LOADOUT_MELEE : LOADOUT_DEFAULT;
}

int gearVariant(int id) {
    return variant(squad.gear[id][WEAPON]);
}

static void adjust(CrewActor *actor, int item, int sign) {
    const Item *bonus = items+item;
    actor->hp += sign*bonus->hp;
    actor->attack += sign*bonus->attack;
    actor->defense += sign*bonus->defense;
    actor->bonus += sign*bonus->damage;
}

void gearApply(int id, CrewActor *actor) {
    for (int slot = 0; slot < GEAR_SLOTS; ++slot) {
        int item = squad.gear[id][slot];
        if (item && slot != WEAPON && slot != RESERVE) adjust(actor, item, 1);
    }
}

static const char *itemName(int slot, int item) {
    return item ? items[item].name : slot == WEAPON ? "Unarmed" : "Empty";
}

static const Art *artFor(int id, int slot, int item) {
    return item ? &items[item].art : &emptyArt[id == CREW_T3][slot];
}

const char *gearNameFor(int id, bool weapon) {
    int slot = weapon ? WEAPON : ARMOR;
    return itemName(slot, squad.gear[id][slot]);
}

const char *gearDescriptionFor(int id, bool weapon) {
    int item = squad.gear[id][weapon ? WEAPON : ARMOR];
    return item ? descriptions[item-1] : "";
}

const u16 *gearIconFor(int id, bool weapon) {
    int slot = weapon ? WEAPON : ARMOR;
    return artFor(id, slot, squad.gear[id][slot])->icon;
}

static int member, slot, row, count;
static u8 choices[ROWS];
static bool listing, dirty;
static int wearer(void) { return squad.members[member]; }
static int equipped(void) { return squad.gear[wearer()][slot]; }
static bool locked(void) { return wearer() == CREW_T3 && (slot == WEAPON || slot == RESERVE); }

static const char *slotName(void) {
    static const char *const names[2][GEAR_SLOTS] = {
        {"Implant", "Head", "Hands", "Left arm", "Armor", "Right arm", "Reserve", "Belt", "Weapon"},
        {"Interface", "Sensors", "Interface", "Left arm", "Plating", "Right arm", "Reserve", "Shield", "Weapon"},
    };
    return names[wearer() == CREW_T3][slot];
}

static void selectSlot(int next, bool open) {
    slot = next;
    row = count = 0;
    listing = open && !locked();
    int id = wearer();
    // Each kit has one copy of each item. A fitted band, interface or reserve
    // weapon cannot also appear in its owner's other compatible socket.
    u32 used = 0;
    for (int i = 0; i < GEAR_SLOTS; ++i)
        if (i != slot && squad.gear[id][i]) used |= 1u << squad.gear[id][i];
    for (int item = 0; item <= ITEM_COUNT; ++item) {
        if (!fits(id, slot, item) || (used & (1u << item))) continue;
        if (item == equipped()) row = count;
        choices[count++] = item;
    }
}

void gearOpen(int id) {
    member = 0;
    for (int i = 0; i < squad.count; ++i)
        if (squad.members[i] == id) member = i;
    selectSlot(wearer() == CREW_T3 ? ARMOR : WEAPON, false);
    dirty = true;
}

enum { GRID_X = 27, GRID_Y = 70, STEP = 36, LIST_X = 139, LIST_Y = 48, PITCH = 29 };

bool gearInput(u32 down, touchPosition touch) {
    if (!down) return false;
    dirty = true;
    int x = touch.px, y = touch.py;
    bool tap = (down & KEY_TOUCH) && x >= 27 && x < 293;
    bool footer = tap && y >= 194 && y < 221;
    bool listTap = tap && x >= LIST_X && y >= LIST_Y && y < LIST_Y+count*PITCH;
    if ((down & KEY_B) || (footer && x >= 212)) {
        if (!listing) return true;
        selectSlot(slot, false);
        return false;
    }
    bool header = tap && y >= 16 && y < 43;
    bool previous = (down & KEY_L) || (header && x < 62);
    if (previous || (down & KEY_R) || (header && x >= 258)) {
        member = (member+squad.count+(previous ? -1 : 1)) % squad.count;
        selectSlot(slot, false);
    } else if ((down & KEY_X) || (footer && x >= 122 && x < 208)) {
        if (wearer() != CREW_T3) {
            u8 *kit = squad.gear[wearer()];
            u8 primary = kit[WEAPON];
            kit[WEAPON] = kit[RESERVE];
            kit[RESERVE] = primary;
            selectSlot(WEAPON, false);
        }
    } else if (tap && x < GRID_X+3*STEP && y >= GRID_Y && y < GRID_Y+3*STEP) {
        selectSlot(3*((y-GRID_Y)/STEP)+(x-GRID_X)/STEP, true);
    } else if ((down & KEY_A) || (footer && x < 118) || listTap) {
        if (locked()) return false;
        int picked = listTap ? (y-LIST_Y)/PITCH : row;
        if (listing && picked == row) {
            squad.gear[wearer()][slot] = choices[row];
            listing = false;
        } else {
            row = picked;
            listing = true;
        }
    } else if (listing) {
        if (down & KEY_DUP) row = (row+count-1)%count;
        if (down & KEY_DDOWN) row = (row+1)%count;
    } else {
        int col = slot%3, line = slot/3;
        if (down & KEY_DLEFT) col = (col+2)%3;
        if (down & KEY_DRIGHT) col = (col+1)%3;
        if (down & KEY_DUP) line = (line+2)%3;
        if (down & KEY_DDOWN) line = (line+1)%3;
        selectSlot(line*3+col, false);
    }
    return false;
}

static void grid(int x, int y, int step, bool large) {
    int id = wearer();
    for (int i = 0; i < GEAR_SLOTS; ++i) {
        int left = x+step*(i%3), top = y+step*(i/3);
        int item = squad.gear[id][i];
        const Art *art = artFor(id, i, item);
        u16 edge = i == slot ? GOLD : item ? 0x248e : 0x11e7;
        uiRect(left, top, step-3, step-3, edge);
        uiRect(left+2, top+2, step-7, step-7, 0x00a2);
        if (large) uiBlit(left+3, top+3, 40, 40, art->tile);
        else uiBlit(left+5, top+5, 22, 22, art->icon);
    }
}

void gearHud(void) {
    if (!dirty) return;
    dirty = false;
    int id = wearer();
    uiBegin(true);
    if (squad.count > 1) {
        uiButton(27, 16, 35, "<", false);
        uiButton(258, 16, 35, ">", false);
    }
    uiLabel(69, 22, 112, crew[id][LOADOUT_DEFAULT].name, GOLD);
    uiLabel(183, 22, 71, "Equipment", MINT);
    uiLabel(28, 49, 106, slotName(), MINT);
    grid(GRID_X, GRID_Y, STEP, false);
    for (int i = 0; i < count; ++i) {
        int y = LIST_Y+PITCH*i, item = choices[i];
        bool marked = listing && row == i;
        uiButton(LIST_X, y, 154, "", marked);
        uiBlit(LIST_X+3, y+2, 22, 22, artFor(id, slot, item)->icon);
        uiLabel(LIST_X+29, y+6, 117, itemName(slot, item), marked ? GOLD : item == equipped() ? MINT : PALE);
        if (item == equipped()) uiRect(287, y+4, 3, 19, MINT);
    }
    const char *action = locked() ? (equipped() ? "Built-in" : "Empty") : !listing ? "A: Select" :
        choices[row] == equipped() ? (equipped() ? "Equipped" : "Empty") : choices[row] ? "A: Equip" : "A: Remove";
    uiButton(27, 194, 91, action, !locked() && (!listing || choices[row] != equipped()));
    if (id != CREW_T3) uiButton(122, 194, 86, "X: Swap", false);
    uiButton(212, 194, 81, listing ? "Back" : "Close", false);
    uiPresent();
}

// Compare without temporarily changing the squad, preserving level and story
// bonuses from crewStats. A reserve weapon is shown as if swapped in.
static void preview(CrewActor *actor, int item) {
    int id = wearer();
    if (slot != WEAPON && slot != RESERVE) {
        adjust(actor, equipped(), -1);
        adjust(actor, item, 1);
        return;
    }
    const CrewActor *old = &crew[id][gearVariant(id)], *next = &crew[id][variant(item)];
    actor->attack += next->attack-old->attack;
    actor->defense += next->defense-old->defense;
    actor->bonus += next->bonus-old->bonus;
    actor->dice = next->dice;
    actor->sides = next->sides;
    actor->threat = next->threat;
    actor->multiplier = next->multiplier;
}

static void stats(int x, const CrewActor *actor, u16 color) {
    char number[24];
    snprintf(number, sizeof(number), "%d", actor->hp);
    uiLabel(x, 131, 62, number, color);
    snprintf(number, sizeof(number), "%d", actor->defense);
    uiLabel(x, 152, 62, number, color);
    snprintf(number, sizeof(number), "%+d", actor->attack);
    uiLabel(x, 173, 62, number, color);
    int low = actor->dice+actor->bonus, high = actor->dice*actor->sides+actor->bonus;
    snprintf(number, sizeof(number), "%d - %d", low < 1 ? 1 : low, high < 1 ? 1 : high);
    uiLabel(x, 194, 62, number, color);
    snprintf(number, sizeof(number), "%d+ x%d", actor->threat, actor->multiplier);
    uiLabel(x, 215, 62, number, color);
}

void gearTop(void) {
    int id = wearer(), item = choices[row];
    CrewActor actor = crewStats(id);
    bool compare = slot == RESERVE ? item != EMPTY : item != equipped();
    uiLabel(10, 14, 111, "Equipment", MINT);
    uiLabel(128, 14, 136, actor.name, GOLD);
    for (int i = 0; i < squad.count; ++i) {
        int x = 274+40*i;
        uiRect(x, 4, 36, 36, i == member ? GOLD : 0x248e);
        uiBlit(x+2, 6, 32, 32, crewPortrait(squad.members[i]));
    }
    uiRect(8, 43, 384, 1, 0x23ed);
    grid(9, 49, 49, true);
    char hp[24];
    snprintf(hp, sizeof(hp), "%d / %d", actor.hp, actor.hp);
    uiLabel(10, 198, 76, "Vitality", MINT);
    uiLabel(87, 198, 66, hp, PALE);
    uiRect(10, 214, 142, 3, MINT);
    if (squad.count > 1) uiLabel(10, 220, 142, "L / R: Party", DIM);

    uiLabel(166, 49, 116, slotName(), GOLD);
    uiLabel(285, 49, 106, !equipped() ? "Empty" : locked() ? "Built-in" : "Equipped", MINT);
    uiBlit(166, 68, 22, 22, artFor(id, slot, equipped())->icon);
    uiLabel(195, 72, 196, itemName(slot, equipped()), PALE);
    if (item != equipped()) {
        uiBlit(166, 94, 22, 22, artFor(id, slot, item)->icon);
        uiLabel(195, 98, 196, itemName(slot, item), GOLD);
    } else if (compare) {
        uiLabel(166, 98, 225, "X: Swap", GOLD);
    }
    uiRect(166, 122, 225, 1, 0x23ed);
    const char *const labels[] = {"Vitality", "Defense", "Attack", "Damage", "Critical"};
    for (int i = 0; i < 5; ++i) uiLabel(166, 131+21*i, 82, labels[i], MINT);
    stats(254, &actor, PALE);
    if (compare) {
        preview(&actor, item);
        for (int i = 0; i < 5; ++i) uiLabel(317, 131+21*i, 12, ">", DIM);
        stats(331, &actor, GOLD);
    }
}
