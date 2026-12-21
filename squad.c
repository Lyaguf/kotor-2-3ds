#include "squad.h"
#include "party.h"
#include "gear.h"
#include "story.h"
#include "ui.h"

Squad squad;
static bool dirty;
static int selected;

void squadInit(Squad *s, bool human) {
    *s = (Squad){.members = {human}, .count = 1};
    gearInit(s);
}

bool squadValid(const Squad *s, bool human) {
    if (!s->count || s->count > TEAM_MAX || s->members[0] != human) return false;
    unsigned seen = 0;
    for (int i = 0; i < s->count; ++i) {
        unsigned id = s->members[i];
        if (id >= CREW_COUNT || (seen & BIT(id))) return false;
        seen |= BIT(id);
    }
    return gearValid(s);
}

CrewActor crewStats(int id) {
    CrewActor a = crew[id][gearVariant(id)];
    if (id == (int)hero.human) {
        int gained = hero.level-(hero.human ? 1 : 3);
        a.hp = partyMaxHP();
        a.level += gained;
        a.stunDC += gained;
        a.pushDC += gained;
        a.forceDC += gained;
        a.fortitude += gained/2;
        a.reflex += gained/2;
        a.will += gained/2;
        a.attack += gained + (decision == 2 ? 2 : 0);
        a.defense += gained/2 + (decision == 1 ? 2 : 0);
        a.bonus += gained/3;
    }
    gearApply(id,&a);
    return a;
}

void squadOpen(void) {
    selected = squad.members[0];
    dirty = true;
}

bool squadInput(u32 down, touchPosition touch) {
    return (down & (KEY_A|KEY_B|KEY_X)) ||
           ((down & KEY_TOUCH) && touch.px>=27 && touch.px<293 && touch.py>=194 && touch.py<221);
}

void squadHud(void) {
    if (!dirty) return;
    dirty = false;
    uiBegin(true);
    uiLabel(28,22,182,"Party selection",GOLD);
    char count[12];
    snprintf(count,sizeof(count),"%d / %d",squad.count,TEAM_MAX);
    uiLabel(241,22,50,count,MINT);
    uiBlit(27,49,32,32,crewPortrait(selected));
    uiLabel(65,57,116,crew[selected][0].name,GOLD);
    uiLabel(198,57,92,"Leader",GOLD);
    uiCenter(160,118,"Party locked",DIM);
    uiButton(27,194,266,"Close",true);
    uiPresent();
}

static void stat(int x, int y, const char *label, int n) {
    char text[16];
    snprintf(text,sizeof(text),"%d",n);
    uiLabel(x,y,78,label,MINT);
    uiLabel(x+81,y,36,text,PALE);
}

void squadTop(void) {
    uiCenter(200,14,"Party",GOLD);
    uiRect(16,35,368,1,0x236c);
    for (int i = 0; i < TEAM_MAX; ++i) {
        int x = 14+i*126;
        uiRect(x,45,120,112,0x0945);
        if (i >= squad.count) { uiCenter(x+60,91,"Empty",DIM); continue; }
        int id = squad.members[i];
        CrewActor a = crewStats(id);
        uiRect(x+42,51,36,36,id == selected ? GOLD : MINT);
        uiBlit(x+44,53,32,32,crewPortrait(id));
        uiLabel(x+8,91,105,a.name,id == selected ? GOLD : PALE);
        stat(x+8,110,"Vitality",a.hp);
        stat(x+8,128,"Defense",a.defense);
    }
    CrewActor a = crewStats(selected);
    uiLabel(18,166,135,a.name,GOLD);
    uiLabel(156,166,224,gearNameFor(selected,true),PALE);
    stat(18,186,"Attack",a.attack);
    stat(155,186,"Defense",a.defense);
    stat(280,186,"HP",a.hp);
    uiLabel(18,211,364,"Party locked",MINT);
}
