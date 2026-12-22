#include "story.h"
#include "ui.h"
#include "campaign.h"
#include "journal.h"
#include "medical.h"
#include "party.h"
#include "language.h"
#include "battle.h"
#include "title.h"
#include "journey.h"
#include "gear.h"
#include <math.h>
#include <string.h>

enum Station { CYLINDER, CONSOLE, HOLD, MAP, STATIONS, NONE = -1 };
enum Line {
    ADRIFT, POWER, DROID, TAKE, ACQUIRED, LOGIN, TUTORIAL, FAILED, SLICED, RESUME,
    OPENED, FINISHED, SLICE, UNLOCK, LOGOUT, SEALED, GALAXY, SPIKE,
    LINES, WALK = -1, EMPTY = -2, JOURNAL = -3, ATLAS = -4, PARTY = -5,
    TITLE = -6, DISTRESS = -7, OUTCOME = -8, ROSTER = -9, EQUIP = -10
};
typedef struct { Vec2 pos; u32 room; char name[40]; } Station;
typedef struct { View view; float fov; } Shot;
typedef struct { char text[384]; u32 offset, samples; } Line;
static struct {
    u32 gate, restored, count, samples;
    Station stations[STATIONS];
    Shot intro[3];
    Line lines[LINES];
} data;
static s16 *audio;
static ndspWaveBuf wave;
static bool sound, dirty, quit;
static struct {
    FILE *file;
    bool alternate;
    u32 offsets[LINES], samples[LINES];
    s16 *clip;
} voices;
static enum ShipPhase phase;
static const char *treatmentTarget;
static enum Station near = NONE;
static enum Line page = WALK;
static float remaining;
static int choice;
u32 decision;

// Keep only the longest alternate line in linear memory. Missing lines play
// from the original voice bank, even when a partial SD pack is installed.
static bool openVoices(FILE *file) {
    struct { char magic[4]; u32 count; } header;
    if (!fread(&header, sizeof(header), 1, file) || memcmp(header.magic, "DVO1", 4) ||
        header.count != LINES || !fread(voices.samples, sizeof(voices.samples), 1, file)) return false;
    u32 offset = sizeof(header) + sizeof(voices.samples), longest = 0, total = 0;
    for (int i = 0; i < LINES; ++i) {
        u32 count = voices.samples[i];
        if (count > 180*22050-total) return false;
        total += count;
        if (count > longest) longest = count;
        voices.offsets[i] = offset;
        offset += (count*2+31) & ~31u;
    }
    if (!longest || fseek(file, 0, SEEK_END) || ftell(file) != (long)offset) return false;
    voices.clip = linearAlloc(longest*sizeof(s16));
    if (!voices.clip) return false;
    voices.file = file;
    return true;
}

bool storyLoad(FILE *file, Scene *scene) {
    if (!fread(&data, sizeof(data), 1, file) || data.count != LINES ||
        data.gate >= scene->header.doors || data.samples > 22050*180) return false;
    for (int i = 0; i < STATIONS; ++i) {
        Station *s = &data.stations[i];
        if (s->room >= ROOM_COUNT || s->name[sizeof(s->name)-1]) return false;
    }
    for (int i = 0; i < 3; ++i)
        if (data.intro[i].view.room >= ROOM_COUNT) return false;
    for (int i = 0; i < LINES; ++i) {
        Line *l = &data.lines[i];
        if (l->text[sizeof(l->text)-1] || l->offset > data.samples ||
            l->samples > data.samples-l->offset) return false;
    }
    scene->hold = &scene->doors[data.gate];
    scene->hold->open = 0;
    if (data.samples) {
        audio = linearAlloc(data.samples*sizeof(s16));
        if (!audio || fread(audio, sizeof(s16), data.samples, file) != data.samples) return false;
    }
    if (!journalLoad(file) || !medicalLoad(file, scene) || !campaignLoad(file) ||
        !partyLoad(file) || !battleLoad(file, !memcmp(scene->header.magic, "EB13", 4)) ||
        !journeyLoad(file) || !languageLoad(file)) return false;
    scene->lockedDoors = medicalLocks();
    sound = audio && R_SUCCEEDED(ndspInit());
    if (sound) {
        FILE *pack = fopen("sdmc:/3ds/Deckwalk/voices.bin", "rb");
        if (pack && !openVoices(pack)) fclose(pack);
        DSP_FlushDataCache(audio, data.samples*sizeof(s16));
        ndspChnSetFormat(0, NDSP_FORMAT_MONO_PCM16);
        ndspChnSetRate(0, 22050);
        float mix[12] = {.8f, .8f};
        ndspChnSetMix(0, mix);
    } else if (audio) {
        linearFree(audio);
        audio = NULL;
    }
    return true;
}

void storyExit(void) {
    journeyExit();
    battleExit();
    languageExit();
    campaignExit();
    journalExit();
    if (sound) {
        ndspChnWaveBufClear(0);
        ndspExit();
    }
    if (voices.file) fclose(voices.file);
    if (voices.clip) linearFree(voices.clip);
    if (audio) linearFree(audio);
}

static void show(enum Line next) {
    dirty = true;
    page = next;
    choice = 0;
    if (sound) ndspChnWaveBufClear(0);
    if (page < 0) return;
    Line *line = &data.lines[page];
    u32 count = line->samples;
    s16 *pcm = count && audio ? audio+line->offset : NULL;
    if (voices.alternate && voices.samples[page] &&
        !fseek(voices.file, voices.offsets[page], SEEK_SET) &&
        fread(voices.clip, sizeof(s16), voices.samples[page], voices.file) == voices.samples[page]) {
        count = voices.samples[page];
        pcm = voices.clip;
        DSP_FlushDataCache(pcm, count*sizeof(s16));
    }
    remaining = count ? count/22050.f + .35f : 7;
    if (sound && count) {
        wave = (ndspWaveBuf){.data_pcm16 = pcm, .nsamples = count};
        ndspChnWaveBufAdd(0, &wave);
    }
}

void storyStart(void) {
    titleOpen();
    show(TITLE);
}

bool storyTitle(void) {
    return page == TITLE;
}

static bool intro(void) {
    return page >= ADRIFT && page <= DROID;
}

static const char *voiceLabel(void) {
    return voices.alternate ? "Voice: SD card" : "Voice: English";
}

bool storyShot(View *view, C3D_Mtx *projection) {
    if (!intro()) return false;
    Shot *shot = &data.intro[page];
    *view = shot->view;
    Mtx_PerspTilt(projection, C3D_AngleFromDegrees(shot->fov), C3D_AspectRatioTop, .06f, 85, false);
    return true;
}

static enum Station nearest(const Camera *camera) {
    enum Station best = NONE;
    float limit = 2.45f*2.45f;
    for (int i = 0; i < STATIONS; ++i) {
        Station *s = &data.stations[i];
        if (s->room != camera->room || (i == HOLD && phase >= OPEN)) continue;
        float x = s->pos.x-camera->pos.x, y = s->pos.y-camera->pos.y;
        float dist = x*x+y*y;
        if (dist < limit) {
            best = i;
            limit = dist;
        }
    }
    return best;
}

static enum Line action(void) {
    if (page == TUTORIAL) return SLICE;
    if (page == SLICED || page == RESUME) return UNLOCK;
    return WALK;
}

bool storySound(void) {
    return sound;
}

bool storyQuit(void) {
    return quit;
}

u32 storyTouch(touchPosition point) {
    if (journeyActive()) return 0;
    if (page == TITLE || page == JOURNAL || page == ATLAS || page == PARTY ||
        page == ROSTER || page == EQUIP || medicalActive()) return 0;
    int x = point.px, y = point.py;
    if (page == WALK) {
        if (y >= 201) return treatmentTarget ? 0 : near == NONE ? KEY_X : KEY_A;
        if (y < 40) return 0; // Original eight tabs are routed by storyInput.
        return x < 166 ? KEY_ZL : 0;
    }
    if (page == DISTRESS || action() != WALK) {
        if (x < 27 || x >= 293 || y < 162 || (y >= 189 && y < 194) || y >= 221) return 0;
        choice = y >= 191;
        return KEY_A;
    }
    if (intro() && voices.file && x >= 166 && x < 293 && y >= 14 && y < 41) return KEY_Y;
    if (y < 188 || y > 227) return 0;
    return x < 160 ? KEY_A : KEY_B;
}

enum Shortcut { GEAR, BAG, INFO, ABILITIES, GROUP, QUESTS, ATLAS_MAP, OPTIONS };

static void openPage(enum Shortcut tab, int id) {
    switch (tab) {
        case GEAR: gearOpen(id); show(EQUIP); break;
        case GROUP: squadOpen(); show(ROSTER); break;
        case BAG: case INFO: case ABILITIES:
            partyOpen(tab == BAG ? INVENTORY : tab == INFO ? CHARACTER : SKILLS);
            show(PARTY);
            break;
        case ATLAS_MAP: campaignOpen(); show(ATLAS); break;
        case QUESTS: case OPTIONS: journalOpen(tab == OPTIONS); show(JOURNAL); break;
    }
}

bool storyInput(Scene *scene, Camera *camera, u32 down, touchPosition touch, float dt) {
    if (journeyActive()) {
        int result=journeyInput(down,touch,dt);
        if (result==JOURNEY_TITLE) storyStart();
        if (result==JOURNEY_QUIT) quit=true;
        return true;
    }
    if (page == TITLE) {
        enum StartChoice start = titleInput(scene,camera,&phase,down,touch);
        if (start == TITLE_QUIT) quit = true;
        if (start == TITLE_LOADED) {
            near = nearest(camera);
            treatmentTarget = phase == INSIDE ? medicalPrompt(camera) : NULL;
            show(WALK);
        } else if (start != TITLE_STAY && start != TITLE_QUIT) {
            show(WALK);
            journeyStart(start);
        }
        return true;
    }
    if (page == DISTRESS) {
        if (down & (KEY_DUP|KEY_DDOWN)) {
            choice ^= 1;
            dirty = true;
        }
        if (down & KEY_A) {
            decision = choice+1;
            partyReward(500, choice ? -20 : 20);
            show(OUTCOME);
        }
        return true;
    }
    if (page == OUTCOME) {
        if (down & (KEY_A|KEY_B)) show(hero.human ? WALK : OPENED);
        return true;
    }
    if (page == ATLAS) {
        if (campaignInput(down, touch, dt)) show(WALK);
        return true;
    }
    if (page == ROSTER || page == EQUIP) {
        if (page == ROSTER ? squadInput(down,touch) : gearInput(down,touch)) show(WALK);
        return true;
    }
    if (page == PARTY) {
        if (partyInput(down, touch)) show(WALK);
        return true;
    }
    if (page == JOURNAL) {
        enum PanelResult result = journalInput(scene, camera, &phase, down, touch);
        if (result == PANEL_QUIT) quit = true;
        if (result == PANEL_VOICE && voices.file) voices.alternate = !voices.alternate;
        if (result == PANEL_CLOSE) {
            near = nearest(camera);
            treatmentTarget = phase == INSIDE ? medicalPrompt(camera) : NULL;
            show(WALK);
        }
        return true;
    }
    if (intro()) {
        if (voices.file && (down & KEY_Y)) {
            voices.alternate = !voices.alternate;
            show(page);
            return true;
        }
        remaining -= dt;
        if (down & KEY_B) show(WALK);
        else if ((down & KEY_A) || remaining <= 0) show(page == DROID ? WALK : page+1);
        return true;
    }
    if (page == WALK) {
        enum Station target = nearest(camera);
        if (near != target) dirty = true;
        near = target;
        if (phase == OPEN && camera->room == 4) {
            phase = INSIDE;
            medical.stage = 10;
            dirty = true;
        }
        if (phase == INSIDE) {
            if (medicalFinished() && ((down & KEY_X) || ((down & KEY_TOUCH) &&
                touch.px>=27 && touch.px<293 && touch.py>=162 && touch.py<189))) {
                medicalReset();
                storyStart();
                return true;
            }
            const char *prompt = medicalPrompt(camera);
            if (prompt != treatmentTarget) dirty = true;
            treatmentTarget = prompt;
            if ((medicalActive() || prompt) && medicalInput(camera, down, touch)) {
                scene->lockedDoors = medicalLocks();
                if (!medicalActive()) {
                    treatmentTarget = medicalPrompt(camera);
                    dirty = true;
                }
                return true;
            }
        }
        if ((down & KEY_TOUCH) && touch.py < 40) openPage(touch.px/40,hero.human);
        else if ((down & KEY_TOUCH) && touch.px >= 166 && touch.py < 201) {
            int index = (touch.py-40)/53;
            if (index >= squad.count) openPage(GROUP,hero.human);
            else openPage(!index && partyCanLevel() ? ABILITIES : GEAR,squad.members[index]);
        } else if (down & KEY_ZL) openPage(ATLAS_MAP,hero.human);
        else if (down & (KEY_X | KEY_START)) openPage(down & KEY_START ? OPTIONS : QUESTS,hero.human);
        else if (down & (KEY_Y | KEY_ZR)) openPage(down & KEY_ZR ? INFO : BAG,hero.human);
        else if (down & KEY_A) {
            if (near == CYLINDER) show(phase == SEARCH ? TAKE : EMPTY);
            if (near == CONSOLE) show(phase >= OPEN ? FINISHED : phase == BYPASSED ? RESUME : LOGIN);
            if (near == HOLD) show(SEALED);
            if (near == MAP) show(GALAXY);
        }
        return page != WALK;
    }
    if (down & KEY_B) {
        show(WALK);
    } else if (action() != WALK && (down & (KEY_DUP | KEY_DDOWN))) {
        choice ^= 1;
        dirty = true;
    } else if (down & KEY_A) {
        if (choice) show(WALK);
        else switch (page) {
            case TAKE:
                phase = HAS_SPIKE;
                partyReward(100,0);
                show(ACQUIRED);
                break;
            case LOGIN: show(TUTORIAL); break;
            case TUTORIAL:
                if (phase != HAS_SPIKE) show(FAILED);
                else {
                    phase = BYPASSED;
                    partyReward(150,0);
                    show(SLICED);
                }
                break;
            case SLICED: case RESUME:
                phase = OPEN;
                scene->holdUnlocked = true;
                partyReward(250,0);
                show(decision ? OPENED : DISTRESS);
                break;
            default: show(WALK); break;
        }
    }
    return true;
}

static const char *objective(void) {
    if (phase == INSIDE) {
        if (medical.stage == 90) return hero.human ? "Passenger stabilized" : "Exile stabilized";
        if (medical.stage == 20) return hero.human ? "Treat the passenger" : "Stabilize the Exile";
        if (medicalLocks()) return "Unlock the way to Medical";
        return "Find a Medpac";
    }
    if (phase == OPEN) return "Enter the Main Hold";
    if (phase == BYPASSED) return "Open the door at the console";
    if (phase == HAS_SPIKE) return "Slice the Communications Console";
    return "Find the Plasteel Cylinder";
}

static void mapHud(const Camera *camera, bool refresh) {
    if (refresh) {
        uiBegin(false);
        for (int i = 0; i < TEAM_MAX; ++i) {
            int y = 41+53*i;
            if (i >= squad.count) {
                uiLabel(180,y+18,125,"Empty",DIM);
                continue;
            }
            int id = squad.members[i];
            CrewActor a = crewStats(id);
            uiBlit(175,y+9,32,32,crewPortrait(id));
            uiLabel(213,y+5,95,a.name,i ? PALE : GOLD);
            char hp[24];
            snprintf(hp,sizeof(hp),"%u / %u",a.hp,a.hp);
            uiLabel(213,y+21,94,hp,MINT);
            uiRect(213,y+38,94,4,0xd229);
            if (!i && partyCanLevel()) {
                uiRect(196,y+28,13,15,0x0082);
                uiLabel(199,y+28,11,"L",GOLD);
            }
        }
        const char *actionName = treatmentTarget ? treatmentTarget : near != NONE ? data.stations[near].name : NULL;
        uiIcon(12, 206, actionName ? USE : BOOK);
        uiLabel(42, 212, 265, actionName ? actionName : objective(), actionName ? GOLD : PALE);
    }
    enum Station goal = phase >= OPEN ? HOLD : phase == SEARCH ? CYLINDER : CONSOLE;
    Vec2 marker = phase == INSIDE ? medicalGoal() : data.stations[goal].pos;
    uiMap(camera, medical.stage == 90 ? NULL : &marker, refresh);
    if (refresh) uiPresent();
}

bool storyPanel(int transform, bool refresh) {
    if (page != PARTY && page != ROSTER && page != EQUIP && page != JOURNAL && page != ATLAS) return false;
    refresh |= dirty;
    if (refresh) {
        uiTopBegin();
        switch (page) {
            case PARTY: partyTop(); break;
            case ROSTER: squadTop(); break;
            case EQUIP: gearTop(); break;
            case JOURNAL: journalTop(objective()); break;
            case ATLAS: campaignTop(); break;
            default: break;
        }
    }
    panelDraw(transform,refresh);
    return true;
}

void storyHud(const Camera *camera, bool refresh) {
    refresh |= dirty;
    dirty = false;
    if (page == ATLAS) { campaignHud(); return; }
    if (page == PARTY) { partyHud(phase); return; }
    if (page == ROSTER) { squadHud(); return; }
    if (page == EQUIP) { gearHud(); return; }
    if (page == JOURNAL) {
        journalHud(objective(), sound ? voiceLabel() : "Audio unavailable", voices.file != NULL);
        return;
    }
    if (medicalActive()) { medicalHud(); return; }
    if (page == WALK) { mapHud(camera, refresh); return; }
    if (!refresh) return;
    uiBegin(true);
    if (page == DISTRESS || page == OUTCOME) {
        uiIcon(28,15,GALAXY_MAP);
        uiLabel(62,22,224,"Distress signal",GOLD);
        if (page == DISTRESS) {
            uiParagraph(28,53,264,"An escape pod is running out of air. The last power cell can restart its life support or charge your weapon.",PALE);
            uiButton(27,162,266,"Send power to the pod",!choice);
            uiButton(27,194,266,"Leave them. Charge my weapon.",choice);
        } else {
            uiParagraph(28,54,264,decision == 1 ?
                "Life support is back online. The survivors send you their shield codes. Defense +2." :
                "The signal fades. Your weapon hums with stolen power. Attack +2.", PALE);
            uiCenter(160,143,decision == 1 ? "Light Side +20   |   +500 XP" : "Dark Side +20   |   +500 XP",GOLD);
            uiButton(27,194,266,"Continue",true);
        }
        uiPresent();
        return;
    }
    static const enum Icon icons[] = {ITEM, USE, DOOR, GALAXY_MAP};
    uiIcon(28, 15, intro() ? PORTRAIT : icons[near]);
    uiText(62, 22, intro() ? "Ebon Hawk" : data.stations[near].name, MINT);
    if (intro()) {
        if (voices.file) uiButton(166, 14, 127, voiceLabel(), false);
        else uiText(222, 22, data.restored ? "TSLRCM" : "001EBO", DIM);
    }
    uiParagraph(28, 53, 264, page == EMPTY ? "Empty." : data.lines[page].text, PALE);
    if (action() != WALK) {
        uiText(28, 140, data.lines[SPIKE].text, MINT);
        uiText(165, 140, phase == HAS_SPIKE ? "x 1" : "x 0", MINT);
        uiButton(27, 162, 266, data.lines[action()].text, !choice);
        uiButton(27, 194, 266, data.lines[LOGOUT].text, choice);
    } else {
        uiButton(27, 194, 129, page == TAKE ? "Take" : "Continue", true);
        uiButton(164, 194, 129, intro() ? "Skip" : "Close", false);
    }
    uiPresent();
}
