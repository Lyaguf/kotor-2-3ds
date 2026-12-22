#include "medical.h"
#include "ui.h"
#include "language.h"
#include "party.h"

MedicalState medical;

enum Target { OUTER, INNER, BIN, PATIENT, NONE };
enum { BOTH_DOORS = BIT(OUTER) | BIT(INNER), ALL_LOCKS = BOTH_DOORS | BIT(BIN) };
enum Name { GATE_NAME, BIN_NAME, PATIENT_NAME, ITEM_NAME, NAMES };
enum Page {
    // First six entries are the DLG records from medical.py.
    SECURITY, FOUND, CRITICAL, OFFER, SUCCESS, STABLE, LINES,
    BIN_LOCK, CONTENTS, EMPTY, UNLOCKED, FAILED, WALK
};
static struct {
    u32 gates[2], doorDC, binDC, quantity;
    Vec2 bin, bed;
    char names[NAMES][40], lines[LINES][256], replies[2][64];
} data;
static const Door *doors[2];
static u32 roomMask;
static enum Target target;
static enum Page page = WALK;
static bool cancel, dirty;

bool medicalLoad(FILE *file, Scene *scene) {
    if (!fread(&data, sizeof(data), 1, file) || !data.quantity) return false;
    for (int i = 0; i < 2; ++i) {
        u32 index = data.gates[i];
        if (index >= scene->header.doors || index >= 32 || data.replies[i][63]) return false;
        doors[i] = &scene->doors[index];
    }
    for (int i = 0; i < NAMES; ++i)
        if (data.names[i][39]) return false;
    for (int i = 0; i < LINES; ++i)
        if (data.lines[i][255]) return false;
    // Both gates border the corridor. Only the inner one borders the medical room.
    roomMask = doors[INNER]->mask & ~doors[OUTER]->mask;
    return roomMask && (doors[INNER]->mask & doors[OUTER]->mask);
}

bool medicalValid(const MedicalState *s) {
    // An opened bin can be left without taking anything, even before examining the bed.
    switch (s->stage) {
        case 0: return !s->unlocked && !s->medpacs && !s->looted;
        case 10: case 14:
            if (s->looted || s->medpacs) return false;
            if (s->unlocked == BOTH_DOORS || s->unlocked == ALL_LOCKS) return true;
            return s->stage == 10 && (s->unlocked == 0 || s->unlocked == BIT(OUTER));
        case 20: case 90:
            return s->unlocked == ALL_LOCKS && s->looted == 1 &&
                   s->medpacs == data.quantity - (s->stage == 90);
        default: return false;
    }
}

void medicalReset(void) {
    page = WALK;
    target = NONE;
    cancel = dirty = false;
}

u32 medicalLocks(void) {
    u32 mask = 0;
    for (int i = OUTER; i <= INNER; ++i)
        if (!(medical.unlocked & BIT(i))) mask |= BIT(data.gates[i]);
    return mask;
}

static enum Target goal(void) {
    if (!(medical.unlocked & BIT(OUTER))) return OUTER;
    if (!(medical.unlocked & BIT(INNER))) return INNER;
    return medical.looted ? PATIENT : BIN;
}

static Vec2 gatePosition(enum Target gate) {
    return (Vec2){doors[gate]->pos.x, doors[gate]->pos.y};
}

Vec2 medicalGoal(void) {
    enum Target next = goal();
    if (next <= INNER) return gatePosition(next);
    return next == BIN ? data.bin : data.bed;
}

static float distance2(const Camera *camera, Vec2 p) {
    float x = camera->pos.x-p.x, y = camera->pos.y-p.y;
    return x*x + y*y;
}

static enum Target nearest(const Camera *camera) {
    const float limit = 2.45f*2.45f;
    if (!medical.stage) return NONE;
    enum Target next = goal();
    if (next <= INNER) {
        if (!(doors[next]->mask & BIT(camera->room))) return NONE;
        return distance2(camera, gatePosition(next)) < limit ? next : NONE;
    }
    if (!(roomMask & BIT(camera->room))) return NONE;
    float bin = distance2(camera, data.bin), bed = distance2(camera, data.bed);
    if (bin >= limit && bed >= limit) return NONE;
    return bin < bed ? BIN : PATIENT;
}

static const char *title(enum Target station) {
    if (station == NONE) return NULL;
    if (hero.human && station == PATIENT) return "Wounded Passenger";
    return data.names[station == BIN ? BIN_NAME : station == PATIENT ? PATIENT_NAME : GATE_NAME];
}

const char *medicalPrompt(const Camera *camera) {
    return title(nearest(camera));
}

bool medicalActive(void) {
    return page != WALK;
}

bool medicalFinished(void) {
    return page == SUCCESS || page == STABLE;
}

static void show(enum Page next) {
    page = next;
    cancel = false;
    dirty = true;
}

static void examine(void) {
    if (target <= INNER) show(SECURITY);
    else if (target == BIN) {
        if (!(medical.unlocked & BIT(BIN))) show(BIN_LOCK);
        else show(medical.looted ? EMPTY : CONTENTS);
    } else if (medical.stage == 90) show(STABLE);
    else if (medical.medpacs) show(OFFER);
    else {
        medical.stage = 14;
        show(CRITICAL);
    }
}

static const char *action(void) {
    switch (page) {
        case SECURITY: case BIN_LOCK: return "Use Security";
        case CONTENTS: return "Take all";
        case OFFER: return hero.human ? "Treat the passenger" : data.replies[0];
        default: return NULL;
    }
}

static u32 difficulty(void) {
    return target == BIN ? data.binDC : data.doorDC;
}

static void confirmAction(void) {
    switch (page) {
        case SECURITY: case BIN_LOCK:
            if (20 + partySkill(6) < (int)difficulty()) show(FAILED);
            else {
                medical.unlocked |= BIT(target);
                show(target == BIN ? CONTENTS : UNLOCKED);
            }
            break;
        case CONTENTS:
            medical.medpacs = data.quantity;
            medical.looted = 1;
            medical.stage = 20;
            show(FOUND);
            break;
        case OFFER:
            --medical.medpacs;
            medical.stage = 90;
            partyReward(250,10);
            show(SUCCESS);
            break;
        default: show(WALK); break;
    }
}

bool medicalInput(const Camera *camera, u32 down, touchPosition touch) {
    if (page == WALK) {
        if (!(down & KEY_A) && !((down & KEY_TOUCH) && touch.py >= 201)) return false;
        target = nearest(camera);
        if (target == NONE) return false;
        examine();
        return true;
    }
    if (down & KEY_B) show(WALK);
    else if (down & KEY_TOUCH) {
        if (touch.px < 27 || touch.px >= 293) return true;
        if (touch.py >= 194 && touch.py < 221) show(WALK);
        else if (action() && touch.py >= 162 && touch.py < 189) confirmAction();
    } else if (down & KEY_A) {
        if (cancel) show(WALK);
        else confirmAction();
    } else if ((down & (KEY_DUP | KEY_DDOWN)) && action()) {
        cancel = !cancel;
        dirty = true;
    }
    return true;
}

void medicalHud(void) {
    if (page == WALK || !dirty) return;
    dirty = false;
    uiBegin(true);
    uiIcon(28, 15, target <= INNER ? DOOR : MEDPAC);
    uiText(62, 22, title(target), MINT);
    const char *text;
    switch (page) {
        case BIN_LOCK: text = "Locked."; break;
        case CONTENTS: text = "Contents"; break;
        case EMPTY: text = "Empty."; break;
        case UNLOCKED: text = "Unlocked."; break;
        case FAILED: text = "Security check failed."; break;
        default: text = data.lines[page]; break;
    }
    if (hero.human && (page == CRITICAL || page == OFFER))
        text = "The passenger is in critical condition. He needs a Medpac.";
    if (medicalFinished()) {
        uiFitLines(28,53,264,languageText("Patient stable. This test ends here. Select New Game on the main menu to play the campaign."),PALE,5);
        uiButton(27,162,266,"X: Main Menu (without saving)",false);
    } else uiParagraph(28, 53, 264, text, PALE);
    char status[160];
    if (target <= INNER || page == BIN_LOCK || page == FAILED) {
        snprintf(status, sizeof(status), "%s   %s  20 + %d     %s %lu", hero.human ? languageText("The Exile") : "T3-M4",
                 languageText("Security"), partySkill(6), languageText("DC"), difficulty());
    } else if (page == CONTENTS) {
        snprintf(status, sizeof(status), "%s   x %lu", languageText(data.names[ITEM_NAME]), data.quantity);
    } else {
        snprintf(status, sizeof(status), "%s   %s   x %lu", languageText("Inventory:"),
                 languageText(data.names[ITEM_NAME]), medical.medpacs);
    }
    uiLabel(28, 140, 264, status, MINT);
    const char *primary = action();
    if (primary) {
        uiButton(27, 162, 266, primary, !cancel);
        uiButton(27, 194, 266, page == OFFER ? data.replies[1] : "Cancel", cancel);
    } else uiButton(27, 194, 266, "Close", true);
    uiPresent();
}
