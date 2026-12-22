#include "journal.h"
#include "language.h"
#include "save.h"
#include "story.h"
#include "ui.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>

// JRL stage numbers are sparse and shared across quests. Resolve by tag and ID.
typedef struct { u32 tag, title, id, text, end; } Entry;
static struct { u32 profile, count, bytes; } header;
static Entry *entries;
static char *strings;
static enum { READING, MENU, LANGUAGES, SLOTS, SAVING, LOADING, QUITTING, SAVED, SAVE_ERROR, LOAD_ERROR } state;
static bool treatment, dirty, cancel, fromTitle, writing, listed;
static int selected, slot;
static SaveList saves;
enum { ROW_Y = 47, ROW_STEP = 29, ROW_HEIGHT = 28 };
static const char *const options[] = {"Save", "Load", "Language", "Quit", "Resume"};
enum { OPTIONS = sizeof(options)/sizeof(options[0]) };

static const Entry *lookup(const char *tag, u32 id) {
    for (u32 i = 0; i < header.count; ++i)
        if (entries[i].id == id && !strcmp(strings+entries[i].tag, tag)) return &entries[i];
    return NULL;
}

bool journalLoad(FILE *file) {
    listed = false;
    if (!fread(&header, sizeof(header), 1, file) || !header.count || header.count > 8192 ||
        !header.bytes || header.bytes > 2*1024*1024) return false;
    entries = malloc(header.count*sizeof(Entry));
    strings = malloc(header.bytes);
    if (!entries || !strings || fread(entries, sizeof(Entry), header.count, file) != header.count ||
        fread(strings, 1, header.bytes, file) != header.bytes || strings[header.bytes-1]) return false;
    for (u32 i = 0; i < header.count; ++i) {
        Entry *e = &entries[i];
        if (e->tag >= header.bytes || e->title >= header.bytes || e->text >= header.bytes) return false;
    }
    return lookup("tutorial_fix_ebo", 10) && lookup("tutorial_heal_pc", 10) &&
           lookup("tutorial_heal_pc", 14) && lookup("tutorial_heal_pc", 20) && lookup("tutorial_heal_pc", 90);
}

void journalExit(void) {
    free(entries);
    free(strings);
}

void journalOpen(bool menu) {
    fromTitle = false;
    state = menu ? MENU : READING;
    treatment = medical.stage != 0;
    selected = 0;
    dirty = true;
}

static void refreshSaves(void) {
    saveList(header.profile, &saves);
    listed = true;
}

bool journalHasSave(void) {
    if (!listed) refreshSaves();
    return saves.latest >= 0;
}

static void openSlots(bool save) {
    refreshSaves();
    state = SLOTS;
    dirty = true;
    writing = save;
    slot = saves.latest < 0 ? 0 : saves.latest;
    if (save) {
        for (int i = 0; i < SAVE_SLOTS; ++i) {
            if (saves.slots[i].state == SLOT_EMPTY) {
                slot = i;
                break;
            }
        }
    }
}

void journalOpenLoad(void) {
    fromTitle = true;
    openSlots(false);
}

static bool restore(Scene *scene, Camera *camera, enum ShipPhase *phase, const Progress *saved) {
    Camera next = {.pos = saved->pos, .room = saved->room, .firstPerson = saved->firstPerson,
                   .yaw = saved->yaw, .pitch = saved->pitch, .facing = saved->facing};
    if (!restoreCamera(scene, &next)) return false;
    *camera = next;
    *phase = saved->phase;
    hero = saved->hero;
    squad = saved->squad;
    decision = saved->decision;
    medical = saved->medical;
    medicalReset();
    scene->holdUnlocked = saved->phase >= OPEN;
    scene->lockedDoors = medicalLocks();
    scene->hold->open = scene->holdUnlocked ? 1 : 0;
    updateDoors(scene, camera, 1);
    return true;
}

static bool confirming(void) {
    return state == SAVING || state == LOADING || state == QUITTING;
}

enum PanelResult journalInput(Scene *scene, Camera *camera, enum ShipPhase *phase, u32 down, touchPosition touch) {
    if (!down) return PANEL_STAY;
    if (state == LANGUAGES) {
        if (languageInput(down, touch)) {
            state = MENU;
            dirty = true;
        }
        return PANEL_STAY;
    }
    dirty = true;
    bool tap = down & KEY_TOUCH;
    bool bottom = tap && touch.px >= 27 && touch.px < 293 && touch.py >= 194 && touch.py < 221;
    if (state == READING) {
        if (bottom || (down & (KEY_B | KEY_X))) return PANEL_CLOSE;
        if (medical.stage && tap && touch.py >= 16 && touch.py < 43) treatment = touch.px >= 160;
        if (medical.stage && (down & (KEY_DLEFT | KEY_DRIGHT | KEY_L | KEY_R))) treatment = !treatment;
        if (down & KEY_START) journalOpen(true);
    } else if (state == MENU) {
        if (down & (KEY_B | KEY_START)) return PANEL_CLOSE;
        if ((down & KEY_Y) || (tap && touch.px >= 123 && touch.px < 293 &&
                               touch.py >= 14 && touch.py < 41)) return PANEL_VOICE;
        if (down & KEY_DUP) selected = (selected + OPTIONS-1) % OPTIONS;
        if (down & KEY_DDOWN) selected = (selected+1) % OPTIONS;
        if (tap && touch.px >= 27 && touch.px < 293 && touch.py >= 54 && touch.py < 221) {
            int row = touch.py-54;
            if (row%35 < 27) {
                selected = row/35;
                down |= KEY_A;
            }
        }
        if (down & KEY_A) {
            cancel = false;
            switch (selected) {
                case 0: openSlots(true); break;
                case 1: openSlots(false); break;
                case 2: languageOpen(); state = LANGUAGES; break;
                case 3: state = QUITTING; cancel = true; break;
                default: return PANEL_CLOSE;
            }
        }
    } else if (state == SLOTS) {
        if (bottom || (down & KEY_B)) {
            if (fromTitle) return PANEL_TITLE;
            state = MENU;
            return PANEL_STAY;
        }
        if (down & KEY_DUP) slot = (slot + SAVE_SLOTS-1) % SAVE_SLOTS;
        if (down & KEY_DDOWN) slot = (slot+1) % SAVE_SLOTS;
        if (tap && touch.px >= 27 && touch.px < 293 && touch.py >= ROW_Y) {
            int y = touch.py-ROW_Y;
            if (y/ROW_STEP < SAVE_SLOTS && y%ROW_STEP < ROW_HEIGHT) {
                slot = y/ROW_STEP;
                down |= KEY_A;
            }
        }
        if (down & KEY_A) {
            const SaveSlot *s = &saves.slots[slot];
            if (writing) {
                state = s->state == SLOT_UNREADABLE ? SAVE_ERROR : SAVING;
                cancel = s->state != SLOT_EMPTY;
            } else if (s->state != SLOT_READY) {
                state = LOAD_ERROR;
            } else if (fromTitle) {
                if (restore(scene, camera, phase, &s->progress)) return PANEL_CLOSE;
                state = LOAD_ERROR;
            } else {
                state = LOADING;
                cancel = true;
            }
        }
    } else if (!confirming()) {
        if (bottom || (down & (KEY_A | KEY_B))) {
            if (state == SAVED) state = MENU;
            else {
                refreshSaves();
                state = SLOTS;
            }
        }
    } else {
        if (down & (KEY_DLEFT | KEY_DRIGHT)) cancel = !cancel;
        if (bottom) {
            cancel = touch.px >= 160;
            down |= KEY_A;
        }
        if ((down & KEY_B) || (cancel && (down & KEY_A))) state = state == QUITTING ? MENU : SLOTS;
        else if (down & KEY_A) {
            if (state == SAVING) {
                Progress snapshot = {.pos = camera->pos, .yaw = camera->yaw, .pitch = camera->pitch,
                    .facing = camera->facing, .room = camera->room, .firstPerson = camera->firstPerson,
                    .phase = *phase, .medical = medical, .decision = decision, .hero = hero, .squad = squad};
                state = saveWrite(&saves, slot, &snapshot) ? SAVED : SAVE_ERROR;
                listed = false;
            } else if (state == LOADING) {
                if (restore(scene, camera, phase, &saves.slots[slot].progress)) return PANEL_CLOSE;
                state = LOAD_ERROR;
            } else return PANEL_QUIT;
        }
    }
    return PANEL_STAY;
}

static const char *progressLabel(const Progress *p) {
    switch (p->phase) {
        case SEARCH: return "Find the Plasteel Cylinder";
        case HAS_SPIKE: return "Slice the Communications Console";
        case BYPASSED: return "Open the door at the console";
        case OPEN: return "Enter the Main Hold";
    }
    if (p->medical.stage == 90) return p->hero.human ? "Passenger stabilized" : "Exile stabilized";
    if (p->medical.stage == 20) return p->hero.human ? "Treat the passenger" : "Stabilize the Exile";
    return (p->medical.unlocked & 3) == 3 ? "Find a Medpac" : "Unlock the way to Medical";
}

static void slotRow(int i, int y, bool active) {
    const SaveSlot *s = &saves.slots[i];
    char number[] = {'1'+i, 0};
    uiButton(27, y, 32, number, active);
    if (s->state != SLOT_READY) {
        const char *text = s->state == SLOT_EMPTY ? "Empty." :
                           s->state == SLOT_DAMAGED ? "Damaged save" : "Cannot read SD card";
        uiLabel(68, y+6, 225, text, active ? GOLD : DIM);
        return;
    }
    const Hero *h = &s->progress.hero;
    char name[96];
    snprintf(name, sizeof(name), "%s   %s %lu", languageText(h->human ? "The Exile" : "T3-M4"),
             languageText("Level"), (unsigned long)h->level);
    uiLabel(68, y, 116, name, active ? GOLD : MINT);
    time_t timestamp = s->timestamp;
    char date[24];
    if (timestamp) strftime(date, sizeof(date), "%Y-%m-%d %H:%M", localtime(&timestamp));
    uiLabel(189, y, 104, timestamp ? date : "Legacy save", PALE);
    uiLabel(68, y+14, 225, progressLabel(&s->progress), active ? PALE : DIM);
}

static const char *passengerLog(void) {
    switch (medical.stage) {
        case 90: return "The passenger is stable. He'll need further treatment on Peragus.";
        case 20: return "I found a Medpac. I can use it to treat the wounded passenger in the medical room.";
        case 14: return "The passenger is in critical condition. I should check the medical storage bin for a Medpac.";
        default: return "There's a wounded passenger in the medical room. I need to reach him and find medical supplies.";
    }
}

void journalTop(const char *objective) {
    const Progress *saved = NULL;
    if ((state == SLOTS || state == SAVING || state == LOADING) &&
        saves.slots[slot].state == SLOT_READY) saved = &saves.slots[slot].progress;
    const Hero *h = saved ? &saved->hero : &hero;
    const Squad *s = saved ? &saved->squad : &squad;
    uiCenter(200,17,state == READING ? "Journal" : saved ? (writing ? "Save" : "Load") : "Ebon Hawk",GOLD);
    uiRect(18,39,364,1,0x236c);
    for (int i = 0; i < s->count; ++i) {
        int x = 22+122*i, id = s->members[i];
        uiBlit(x+36,54,32,32,crewPortrait(id));
        uiLabel(x+12,92,104,crew[id][0].name,i ? PALE : GOLD);
    }
    char text[64];
    snprintf(text,sizeof(text),"%s  %lu      %s  %lu      %s  %lu",languageText("Level"),
             (unsigned long)h->level,languageText("XP"),(unsigned long)h->xp,
             languageText("Alignment"),(unsigned long)h->alignment);
    uiCenter(200,120,text,MINT);
    uiRect(18,148,364,1,0x236c);
    uiCenter(200,163,"Objective",MINT);
    uiCenter(200,190,saved ? progressLabel(saved) : objective,PALE);
}

void journalHud(const char *objective, const char *voice, bool canSwitch) {
    if (state == LANGUAGES) { languageHud(); return; }
    if (!dirty) return;
    dirty = false;
    uiBegin(true);
    if (state == READING) {
        const Entry *entry = treatment ? lookup("tutorial_heal_pc", medical.stage) : lookup("tutorial_fix_ebo", 10);
        if (medical.stage) {
            uiButton(27, 16, 129, "Ebon Hawk", !treatment);
            uiButton(164, 16, 129, "Medical Room", treatment);
        } else uiCenter(160, 23, "Journal", MINT);
        bool passenger = treatment && hero.human;
        const char *title = passenger ? "Wounded Passenger" : languageText(strings+entry->title);
        if (!strncmp(title, "(Prologue) ", 11)) title += 11;
        uiLabel(28, 50, 264, title, entry->end ? GOLD : MINT);
        uiParagraph(28, 69, 264, passenger ? passengerLog() : strings+entry->text, PALE);
        if (entry->end || treatment == (medical.stage != 0))
            uiLabel(28, 169, 264, entry->end ? "Completed" : objective, GOLD);
        uiButton(27, 194, 266, "Back", false);
    } else if (state == MENU) {
        uiText(29, 22, "Menu", MINT);
        if (canSwitch) uiButton(123, 14, 170, voice, false);
        else uiLabel(123, 22, 167, voice, DIM);
        for (int i = 0; i < OPTIONS; ++i) uiButton(27, 54+i*35, 266, options[i], i == selected);
    } else if (state == SLOTS) {
        uiCenter(160, 14, writing ? "Save" : "Load", MINT);
        for (int i = 0; i < SAVE_SLOTS; ++i) slotRow(i, ROW_Y+i*ROW_STEP, i == slot);
        uiButton(27, 194, 266, "Back", false);
    } else {
        bool prompt = state == SAVING || state == LOADING;
        uiCenter(160, 22, prompt ? (writing ? "Save" : "Load") : "Menu", MINT);
        if (prompt) slotRow(slot, 52, true);
        const char *text = state == SAVING ? (saves.slots[slot].state == SLOT_EMPTY ?
            "Save your current progress to the SD card?" : "Overwrite this save with your current progress?") :
            state == LOADING ? "Load this save? Unsaved progress will be lost." :
            state == QUITTING ? "Quit the game? Unsaved progress will be lost." :
            state == SAVED ? "Game saved." : state == SAVE_ERROR ? "Save failed. Check free space and SD card access." :
            "Cannot load this slot.";
        uiParagraph(28, prompt ? 98 : 75, 264, text, PALE);
        if (confirming()) {
            uiButton(27, 194, 129, state == SAVING ? "Save" : state == LOADING ? "Load" : "Quit", !cancel);
            uiButton(164, 194, 129, "Cancel", cancel);
        } else uiButton(27, 194, 266, "Back", false);
    }
    uiPresent();
}
