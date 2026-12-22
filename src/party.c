#include "party.h"
#include "medical.h"
#include "ui.h"
#include "gear.h"

enum Row { SPIKE, MEDKIT, ARMOR, WEAPON };
enum { MAX_LEVEL = 20, FIRST_SKILL_Y = 74, SKILL_STEP = 15 };
static const int rowY[] = {62, 92, 136, 165};

// party.py writes byte fields followed by little-endian RGB565 columns.
typedef struct { u8 rank; s8 untrained, bonus; } Skill;
typedef struct {
    u8 level, maximum, hpGain, points, scores[6];
    Skill skills[8];
    char name[24], job[32], feats[6][48];
} Actor;
typedef struct { char name[32], source[48], description[256]; } Supply;
static struct {
    Actor actors[2];
    char abilities[6][24], skillNames[8][24], immunities[3][48];
    Supply items[2];
    u16 portraits[2][64*64], skillIcons[8][14*14], featIcons[2][6][20*20];
    u16 alignmentBar[259*8], marker[5*14];
} sheet;
Hero hero;
static enum PartyPage tab;
static enum Row selected;
static int skill;
static bool detail, dirty;

bool partyLoad(FILE *file) {
    if (!fread(&sheet, sizeof(sheet), 1, file)) return false;
    for (int i = 0; i < 6; ++i)
        if (sheet.abilities[i][23]) return false;
    for (int i = 0; i < 8; ++i)
        if (sheet.skillNames[i][23]) return false;
    for (int i = 0; i < 3; ++i)
        if (sheet.immunities[i][47]) return false;
    for (int i = 0; i < 2; ++i) {
        const Actor *actor = &sheet.actors[i];
        if (actor->level != (i ? 1 : 3) || !actor->maximum || !actor->hpGain || !actor->points ||
            actor->name[23] || actor->job[31]) return false;
        for (int j = 0; j < 6; ++j)
            if (actor->feats[j][47]) return false;
        for (int j = 0; j < 8; ++j)
            if (actor->skills[j].rank > actor->level+3) return false;
        const Supply *item = &sheet.items[i];
        if (item->name[31] || item->source[47] || item->description[255]) return false;
    }
    if (!gearLoad(file)) return false;
    partyReset(false);
    return true;
}

static const Actor *actor(void) {
    return &sheet.actors[hero.human];
}

void partyReset(bool human) {
    hero = (Hero){ .human=human, .level=sheet.actors[human].level, .alignment=50 };
    squadInit(&squad,human);
    dirty = true;
}

static u32 nextCost(const Hero *h) {
    return 1000 + 500*(h->level-sheet.actors[h->human].level);
}

// Bank enough for successive upgrades but no unusable XP beyond level 20.
static u32 remainingXP(const Hero *h) {
    u32 levels = MAX_LEVEL-h->level;
    return levels*(nextCost(h) + 250*levels - 250);
}

static int pointsLeft(const Hero *h) {
    const Actor *base = &sheet.actors[h->human];
    int points = (h->level-base->level)*base->points;
    for (int i = 0; i < 8; ++i) points -= h->ranks[i];
    return points;
}

bool partyValid(const Hero *h) {
    if (h->human > 1 || h->alignment > 100 || h->level > MAX_LEVEL) return false;
    const Actor *base = &sheet.actors[h->human];
    if (h->level < base->level || h->xp > remainingXP(h) || pointsLeft(h) < 0) return false;
    for (int i = 0; i < 8; ++i)
        if (base->skills[i].rank+h->ranks[i] > (int)h->level+3) return false;
    return true;
}

void partyReward(u32 xp, int alignmentChange) {
    u32 room = remainingXP(&hero)-hero.xp;
    hero.xp += xp < room ? xp : room;
    int alignment = hero.alignment;
    hero.alignment = alignmentChange < -alignment ? 0 : alignmentChange > 100-alignment ? 100 :
                     alignment+alignmentChange;
    dirty = true;
}

static int rank(int i) {
    return actor()->skills[i].rank + hero.ranks[i];
}

int partySkill(int index) {
    const Skill *base = &actor()->skills[index];
    int value = rank(index);
    return value ? value + base->bonus : base->untrained;
}

u32 partyMaxHP(void) {
    return actor()->maximum + (hero.level-actor()->level)*actor()->hpGain;
}

bool partyCanLevel(void) {
    return hero.level < MAX_LEVEL && hero.xp >= nextCost(&hero);
}

void partyOpen(enum PartyPage page) {
    tab = page;
    selected = page != INVENTORY ? ARMOR : medical.medpacs ? MEDKIT : SPIKE;
    skill = 0;
    detail = false;
    dirty = true;
}

static bool touched(touchPosition touch, int x, int y, int width) {
    return touch.px >= x && touch.px < x+width && touch.py >= y && touch.py < y+27;
}

static void skillsInput(u32 down, touchPosition touch) {
    bool tap = down & KEY_TOUCH;
    if ((down & KEY_Y) || (tap && touched(touch, 27, 194, 99))) {
        u32 cost = nextCost(&hero);
        if (hero.level < MAX_LEVEL && hero.xp >= cost) {
            hero.xp -= cost;
            ++hero.level;
        }
    } else if ((down & KEY_ZR) || (tap && touched(touch, 130, 194, 71))) {
        detail = true;
    } else if (down & KEY_DUP) skill = (skill+7)%8;
    else if (down & KEY_DDOWN) skill = (skill+1)%8;
    else {
        if (tap && touch.px >= 27 && touch.px < 293 && touch.py >= FIRST_SKILL_Y &&
            touch.py < FIRST_SKILL_Y+8*SKILL_STEP)
            skill = (touch.py-FIRST_SKILL_Y)/SKILL_STEP;
        else if (!(down & KEY_A)) return;
        if (pointsLeft(&hero) && rank(skill) < (int)hero.level+3) ++hero.ranks[skill];
    }
}

bool partyInput(u32 down, touchPosition touch) {
    if (!down) return false;
    dirty = true;
    if ((down & KEY_X) || ((down & KEY_TOUCH) && touched(touch, 208, 194, 85))) return true;
    if (detail) {
        if ((down & (KEY_A | KEY_B)) || ((down & KEY_TOUCH) && touched(touch, 27, 194, 174)))
            detail = false;
        return false;
    }
    if (down & KEY_B) return true;
    if (down & (KEY_DLEFT | KEY_L)) tab = (tab+TABS-1) % TABS;
    else if (down & (KEY_DRIGHT | KEY_R)) tab = (tab+1) % TABS;
    else {
        if (down & KEY_TOUCH) {
            for (int i = 0; i < TABS; ++i)
                if (touched(touch, 27+90*i, 16, 86)) tab = i;
        }
        int last = WEAPON;
        if (tab == SKILLS) skillsInput(down, touch);
        else if (tab == INVENTORY) {
            if (down & KEY_TOUCH) {
                for (int i = 0; i <= last; ++i) {
                    if (!touched(touch, 27, rowY[i], 266)) continue;
                    selected = i;
                    detail = true;
                }
            } else if (down & KEY_DUP) selected = (selected+last) % (last+1);
            else if (down & KEY_DDOWN) selected = (selected+1) % (last+1);
            else if (down & KEY_A) detail = true;
        } else if ((down & KEY_A) || ((down & KEY_TOUCH) && touched(touch, 27, 194, 174))) {
            selected = (down & KEY_TOUCH) && touch.px >= 106 ? WEAPON : ARMOR;
            detail = true;
        }
    }
    return false;
}

static void xpHud(int x, int y) {
    uiLabel(x, y, 34, "XP", MINT);
    if (hero.level == MAX_LEVEL) {
        uiLabel(x+36, y, 96, "Max level", GOLD);
        return;
    }
    char value[24];
    u32 cost = nextCost(&hero);
    snprintf(value, sizeof(value), "%lu / %lu", (unsigned long)hero.xp, (unsigned long)cost);
    uiLabel(x+36, y, 96, value, hero.xp >= cost ? GOLD : PALE);
}

static const char *gearName(enum Row row) {
    return gearNameFor(hero.human,row == WEAPON);
}

static const u16 *gearIcon(enum Row row) {
    return gearIconFor(hero.human,row == WEAPON);
}

static void gearButton(enum Row row, int x, int y, int width, bool active) {
    uiButton(x, y, width, "", active);
    uiBlit(x+3, y+2, 22, 22, gearIcon(row));
    uiLabel(x+28, y+6, width-31, gearName(row), active ? GOLD : MINT);
}

static void characterHud(void) {
    const Actor *base = actor();
    uiBlit(28, 48, 64, 64, sheet.portraits[hero.human]);
    uiLabel(101, 48, 101, base->name, GOLD);
    uiLabel(101, 64, 188, base->job, PALE);
    uiLabel(101, 80, 85, "Vitality", MINT);
    uiLabel(206, 48, 55, "Level", MINT);
    char value[16];
    snprintf(value, sizeof(value), "%lu", (unsigned long)hero.level);
    uiCenter(278, 48, value, GOLD);
    snprintf(value, sizeof(value), "%u", crewStats(hero.human).hp);
    uiLabel(190, 80, 80, value, PALE);
    xpHud(101, 96);
    for (int i = 0; i < 6; ++i) {
        int x = i < 3 ? 28 : 167, y = 114+16*(i%3);
        uiLabel(x, y, 99, sheet.abilities[i], PALE);
        snprintf(value, sizeof(value), "%d", base->scores[i]);
        uiCenter(x+112, y, value, MINT);
    }
    uiLabel(28, 162, 58, "Dark", 0xfb6d);
    uiLabel(91, 162, 109, "Alignment", MINT);
    snprintf(value, sizeof(value), "%lu", (unsigned long)hero.alignment);
    uiCenter(214, 162, value, GOLD);
    uiLabel(245, 162, 48, "Light", 0x659f);
    uiBlit(30, 180, 259, 8, sheet.alignmentBar);
    uiBlit(28+(258*hero.alignment+50)/100, 177, 5, 14, sheet.marker);
    gearButton(ARMOR, 27, 194, 77, false);
    gearButton(WEAPON, 107, 194, 94, false);
}

static void skillsHud(void) {
    int points = pointsLeft(&hero);
    char value[16];
    xpHud(28, 46);
    uiLabel(175, 46, 75, "Points", MINT);
    snprintf(value, sizeof(value), "%d", points);
    uiCenter(268, 46, value, points ? GOLD : DIM);
    uiLabel(28, 60, 110, "A: Raise skill", points ? GOLD : DIM);
    uiCenter(164, 60, "Rank", MINT);
    uiCenter(213, 60, "Bonus", MINT);
    uiCenter(259, 60, "Total", GOLD);
    for (int i = 0; i < 8; ++i) {
        int y = FIRST_SKILL_Y+SKILL_STEP*i;
        int current = rank(i), cap = hero.level+3, total = partySkill(i);
        uiBlit(28, y, 14, 14, sheet.skillIcons[i]);
        uiLabel(45, y, 94, sheet.skillNames[i], i == skill ? GOLD : PALE);
        snprintf(value, sizeof(value), "%d/%d", current, cap);
        uiCenter(164, y, value, current == cap ? DIM : PALE);
        snprintf(value, sizeof(value), "%+d", total-current);
        uiCenter(213, y, value, MINT);
        snprintf(value, sizeof(value), "%d", total);
        uiCenter(259, y, value, total ? GOLD : DIM);
        if (points && current < cap) uiText(281, y, "+", GOLD);
    }
    uiButton(27, 194, 99, hero.level == MAX_LEVEL ? "Max level" : "Y: Level Up", hero.xp >= nextCost(&hero));
    uiButton(130, 194, 71, "Feats", false);
}

static void featsHud(void) {
    uiCenter(160, 22, "Feats", MINT);
    for (int i = 0; i < 6; ++i) {
        int y = 50+23*i;
        uiBlit(28, y, 20, 20, sheet.featIcons[hero.human][i]);
        uiLabel(56, y+3, 236, actor()->feats[i], PALE);
    }
}

static void supplyHud(enum Row row, int y, enum ShipPhase phase) {
    u32 count = row == SPIKE ? (u32)(phase == HAS_SPIKE) : medical.medpacs;
    char value[16];
    snprintf(value, sizeof(value), "x %lu", (unsigned long)count);
    uiIcon(29, y, row == SPIKE ? ITEM : MEDPAC);
    uiCenter(260, y+6, value, count ? PALE : DIM);
}

static void inventoryHud(enum ShipPhase phase) {
    uiText(28, 47, actor()->name, MINT);
    uiCenter(260, 47, "Quantity", MINT);
    for (enum Row row = SPIKE; row < ARMOR; ++row) {
        uiButton(27, rowY[row], 266, sheet.items[row].name, row == selected);
        supplyHud(row, rowY[row], phase);
    }
    uiText(28, 121, "Equipment", MINT);
    gearButton(ARMOR, 27, rowY[ARMOR], 266, selected == ARMOR);
    gearButton(WEAPON, 27, rowY[WEAPON], 266, selected == WEAPON);
    uiLabel(28, 200, 173, "Tap an item for details.", PALE);
}

static void itemHud(enum ShipPhase phase) {
    if (selected >= ARMOR) {
        uiBlit(30, 18, 22, 22, gearIcon(selected));
        uiCenter(160, 22, gearName(selected), GOLD);
        if (hero.human || selected == WEAPON || *gearDescriptionFor(hero.human,false)) {
            uiCenter(160, 55, "Equipment", MINT);
            const char *description = gearDescriptionFor(hero.human,selected == WEAPON);
            uiParagraph(28, 80, 264, *description ? description : gearName(selected), PALE);
            return;
        }
        uiCenter(160, 55, "Immunity", MINT);
        for (int i = 0; i < 3; ++i) uiCenter(160, 81+22*i, sheet.immunities[i], PALE);
        uiParagraph(28, 160, 264, "This protection is always active.", MINT);
    } else {
        const Supply *item = &sheet.items[selected];
        supplyHud(selected, 16, phase);
        uiCenter(160, 22, item->name, GOLD);
        uiLabel(28, 50, 80, "Source", MINT);
        uiLabel(112, 50, 180, item->source, PALE);
        uiParagraph(28, 70, 264, item->description, PALE);
        uiParagraph(28, 160, 264, selected == SPIKE ? "Use at the cockpit console to unlock the door." :
                    hero.human ? "Treat the passenger" : "Use at the medical bed to treat the Exile.", MINT);
    }
}

void partyTop(void) {
    CrewActor stats = crewStats(hero.human);
    const Actor *base = actor();
    uiBlit(20,18,64,64,sheet.portraits[hero.human]);
    uiLabel(98,19,152,base->name,GOLD);
    uiLabel(98,40,205,base->job,PALE);
    uiLabel(265,19,70,"Level",MINT);
    char value[48];
    snprintf(value,sizeof(value),"%lu",(unsigned long)hero.level);
    uiLabel(348,19,34,value,GOLD);
    xpHud(98,63);
    if (partyCanLevel()) uiLabel(267,63,112,"Y: Level Up",GOLD);
    uiRect(18,92,364,1,0x236c);
    if (tab == SKILLS) {
        uiLabel(20,101,220,"Feats",MINT);
        for (int i = 0; i < 6; ++i) {
            int x = 20+(i/3)*187, y = 124+27*(i%3);
            uiBlit(x,y,20,20,sheet.featIcons[hero.human][i]);
            uiLabel(x+24,y+3,151,base->feats[i],PALE);
        }
        if (stats.droid) uiLabel(20,209,350,"Expert Droid",MINT);
        else uiLabel(20,209,350,"Force Heal",MINT);
    } else if (tab == INVENTORY || detail) {
        bool gear = selected >= ARMOR;
        const char *text = gear ? gearDescriptionFor(hero.human,selected == WEAPON) : sheet.items[selected].description;
        if (gear) uiBlit(20,101,22,22,gearIcon(selected));
        else uiIcon(20,101,selected == SPIKE ? ITEM : MEDPAC);
        uiLabel(57,106,320,gear ? gearName(selected) : sheet.items[selected].name,GOLD);
        if (*text) uiParagraph(20,134,359,text,PALE);
    } else {
        const char *labels[] = {"Vitality","Defense","Attack","Damage"};
        int values[] = {stats.hp,stats.defense,stats.attack};
        for (int i = 0; i < 4; ++i) {
            int x = 22+(i%2)*186, y = 107+25*(i/2);
            uiLabel(x,y,90,labels[i],MINT);
            if (i < 3) snprintf(value,sizeof(value),"%d",values[i]);
            else snprintf(value,sizeof(value),"%d - %d",stats.dice+stats.bonus,stats.dice*stats.sides+stats.bonus);
            uiLabel(x+95,y,76,value,PALE);
        }
        uiLabel(22,169,59,"Dark",0xfb6d);
        uiCenter(200,169,"Alignment",GOLD);
        uiLabel(333,169,47,"Light",0x659f);
        uiBlit(71,192,259,8,sheet.alignmentBar);
        uiBlit(69+(258*hero.alignment+50)/100,189,5,14,sheet.marker);
    }
}

void partyHud(enum ShipPhase phase) {
    if (!dirty) return;
    dirty = false;
    uiBegin(true);
    if (detail) {
        if (tab == SKILLS) featsHud();
        else itemHud(phase);
        uiButton(27, 194, 174, "Back", true);
    } else {
        uiButton(27, 16, 86, "Character", tab == CHARACTER);
        uiButton(117, 16, 86, "Skills", tab == SKILLS);
        uiButton(207, 16, 86, "Inventory", tab == INVENTORY);
        if (tab == CHARACTER) characterHud();
        else if (tab == SKILLS) skillsHud();
        else inventoryHud(phase);
    }
    uiButton(208, 194, 85, "Close", false);
    uiPresent();
}
