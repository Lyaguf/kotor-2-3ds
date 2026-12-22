#include "logbook.h"
#include "plot.h"
#include <errno.h>
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#ifdef __3DS__
#include "language.h"
#include "ui.h"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#define SAVE_DIR "sdmc:/3ds/Deckwalk"
#else
// Host replay runs in its own save directory.
#define SAVE_DIR "."
enum {
    KEY_A = 1, KEY_B = 2, KEY_START = 8, KEY_DRIGHT = 16, KEY_DLEFT = 32,
    KEY_DUP = 64, KEY_DDOWN = 128, KEY_R = 256, KEY_L = 512,
    KEY_X = 1024, KEY_Y = 2048, KEY_TOUCH = 1 << 20
};
#endif

enum { MAX_QUESTS = 256, MANUAL = 5, AUTO_SLOT = MANUAL, SLOT_COUNT = MANUAL+1 };
typedef struct { char magic[4]; uint32_t profile, quests, stages, bytes, crc; } JournalHeader;
typedef struct { uint32_t tag, title, planet, location, plot, base, priority, first, count; } Category;
typedef struct { uint32_t id, text, end; float fraction; uint32_t xp; } Stage;
static JournalHeader journal;
static Category *categories;
static Stage *stages;
static const char *pool;
static bool listed, hasSave;
static FILE *pendingLoad;

// Reflected CRC-32, also used by the desktop packer. Keep the SD pass linear
// and bounded even for campaigns with many previously visited areas.
static uint32_t checksum(uint32_t crc, const void *data, size_t length) {
    static uint32_t table[256];
    if (!table[1]) {
        for (unsigned i = 0; i < 256; ++i) {
            uint32_t v = i;
            for (int bit = 0; bit < 8; ++bit) v = (v >> 1) ^ ((v & 1) ? 0xedb88320u : 0);
            table[i] = v;
        }
    }
    const uint8_t *p = data;
    crc = ~crc;
    while (length--) crc = table[(crc ^ *p++) & 255] ^ (crc >> 8);
    return ~crc;
}

static void closePending(void) {
    if (pendingLoad) fclose(pendingLoad);
    pendingLoad = NULL;
}

void logbookExit(void) {
    closePending();
    free(categories);
    categories = NULL;
    stages = NULL;
    pool = NULL;
    journal = (JournalHeader){0};
    listed = false;
}

static bool stringAt(uint32_t offset) {
    return offset < journal.bytes && (!offset || !pool[offset-1]);
}

bool logbookLoad(FILE *borrowed, uint32_t length) {
    logbookExit();
    JournalHeader h;
    if (length < sizeof(h) || !fread(&h, sizeof(h), 1, borrowed) || memcmp(h.magic, "JRL1", 4) ||
        !h.quests || h.quests > MAX_QUESTS || !h.stages || h.stages > 8192 || !h.bytes ||
        h.bytes > 2*1024*1024 || length != sizeof(h)+h.quests*sizeof(Category)+h.stages*sizeof(Stage)+h.bytes)
        return false;
    size_t body = length-sizeof(h);
    categories = malloc(body);
    if (!categories || !fread(categories, body, 1, borrowed) ||
        checksum(checksum(0, &h, offsetof(JournalHeader, crc)), categories, body) != h.crc) goto bad;
    journal = h;
    stages = (Stage *)(categories+h.quests);
    pool = (const char *)(stages+h.stages);
    if (*pool || pool[h.bytes-1]) goto bad;
    uint32_t first = 0;
    for (uint32_t i = 0; i < h.quests; ++i) {
        const Category *q = categories+i;
        if (!stringAt(q->tag) || !pool[q->tag] || strlen(pool+q->tag) >= sizeof(((Quest *)0)->tag) ||
            !stringAt(q->title) || !stringAt(q->location) || !q->count || q->first != first ||
            q->count > h.stages-first || (i && strcasecmp(pool+q[-1].tag, pool+q->tag) >= 0)) goto bad;
        for (uint32_t j = 0; j < q->count; ++j) {
            const Stage *s = stages+first+j;
            if (!stringAt(s->text) || s->end > 1 || s->id > INT32_MAX || s->xp > INT32_MAX ||
                !isfinite(s->fraction) || s->fraction < 0 || (j && s[-1].id >= s->id)) goto bad;
        }
        first += q->count;
    }
    if (first == h.stages) return true;
bad:
    logbookExit();
    return false;
}

uint32_t logbookProfile(void) { return journal.profile; }

static const Category *findCategory(const char *tag) {
    uint32_t lo = 0, hi = journal.quests;
    while (lo < hi) {
        uint32_t mid = (lo+hi)/2;
        int cmp = strcasecmp(tag, pool+categories[mid].tag);
        if (!cmp) return categories+mid;
        if (cmp < 0) hi = mid;
        else lo = mid+1;
    }
    return NULL;
}

static const Stage *findStage(const Category *q, uint32_t id) {
    if (!q) return NULL;
    uint32_t lo = q->first, hi = lo+q->count;
    while (lo < hi) {
        uint32_t mid = (lo+hi)/2;
        if (stages[mid].id == id) return stages+mid;
        if (id < stages[mid].id) hi = mid;
        else lo = mid+1;
    }
    return NULL;
}

int logbookXP(const char *tag, int stage) {
    const Stage *s = findStage(findCategory(tag), stage);
    return s ? (int)s->xp : 0;
}

// The commit header is written last. Its separate CRC permits listing all six
// slots without streaming up to twelve entire campaigns from the SD card.
typedef struct {
    char magic[4];
    uint32_t profile, slot, generation, timestamp, bytes, payloadCRC;
    char module[12], area[96], leader[96];
    int32_t level, xp, credits;
    uint32_t crc;
} Record;
_Static_assert(sizeof(Record) == 248, "Campaign save header changed");
enum Status { EMPTY, DAMAGED, UNREADABLE, READY };
typedef struct { Record record; enum Status status; } Copy;
typedef struct { Copy copies[2]; } Pair;
static Pair slots[SLOT_COUNT];
static int selectedSlot;
typedef char Path[sizeof(SAVE_DIR "/00000000-a.tsl")];

static void savePath(Path path, int slot, int copy) {
    snprintf(path, sizeof(Path), SAVE_DIR "/%08lx-%c.tsl", (unsigned long)journal.profile, 'a'+2*slot+copy);
}

static bool payloadSize(long size) { return size >= 32 && size <= 64*1024*1024; }

static enum Status header(FILE *file, int slot, Record *r) {
    if (!fread(r, sizeof(*r), 1, file)) return ferror(file) ? UNREADABLE : DAMAGED;
    if (memcmp(r->magic, "TSL1", 4) || r->crc != checksum(0, r, offsetof(Record, crc)) ||
        !payloadSize(r->bytes) || r->module[11] || r->area[95] || r->leader[95]) return DAMAGED;
    // Never use a misplaced save as a write target, even on autosave.
    if (r->profile != journal.profile || r->slot != (uint32_t)slot) return UNREADABLE;
    if (fseek(file, 0, SEEK_END)) return UNREADABLE;
    long end = ftell(file);
    if (end < 0) return UNREADABLE;
    return end == (long)(sizeof(*r)+r->bytes) ? READY : DAMAGED;
}

static void scan(void) {
    for (int slot = 0; slot < SLOT_COUNT; ++slot) {
        for (int i = 0; i < 2; ++i) {
            Copy *copy = &slots[slot].copies[i];
            Path path;
            savePath(path, slot, i);
            FILE *f = fopen(path, "rb");
            if (!f) copy->status = errno == ENOENT ? EMPTY : UNREADABLE;
            else {
                copy->status = header(f, slot, &copy->record);
                if (fclose(f)) copy->status = UNREADABLE;
            }
        }
    }
    listed = false;
}

// Generations are shared across manual and automatic slots and wrap modulo
// 2^32. System time is preview metadata, not a way to order saves.
static bool newer(const Copy *a, const Copy *b) {
    return (int32_t)(a->record.generation-b->record.generation) > 0;
}

static int preferred(int slot) {
    const Copy *c = slots[slot].copies;
    if (c[1].status == READY && (c[0].status != READY || newer(c+1, c))) return 1;
    return c[0].status == READY ? 0 : -1;
}

static enum Status status(int slot) {
    const Copy *c = slots[slot].copies;
    return c[0].status > c[1].status ? c[0].status : c[1].status;
}

static int newest(void) {
    int slot = -1;
    const Copy *latest = NULL;
    for (int i = 0; i < SLOT_COUNT; ++i) {
        int index = preferred(i);
        if (index < 0) continue;
        const Copy *c = slots[i].copies+index;
        if (!latest || newer(c, latest)) { latest = c; slot = i; }
    }
    return slot;
}

static bool payloadCRC(FILE *file, uint32_t size, uint32_t *crc) {
    static uint8_t buffer[32*1024];
    if (fseek(file, sizeof(Record), SEEK_SET)) return false;
    *crc = 0;
    while (size) {
        size_t n = size < sizeof(buffer) ? size : sizeof(buffer);
        if (!fread(buffer, n, 1, file)) return false;
        *crc = checksum(*crc, buffer, n);
        size -= n;
    }
    return true;
}

// Verify before handing a single byte to worldRestore. Leave the same stream
// open so replacing the file after the check cannot redirect the restore.
static FILE *verified(int slot, int index) {
    Copy *copy = &slots[slot].copies[index];
    Path path;
    savePath(path, slot, index);
    FILE *f = fopen(path, "rb");
    Record r;
    uint32_t crc;
    if (!f || header(f, slot, &r) != READY || memcmp(&r, &copy->record, sizeof(r)) ||
        !payloadCRC(f, r.bytes, &crc) || fseek(f, sizeof(r), SEEK_SET)) copy->status = UNREADABLE;
    else if (crc != r.payloadCRC) copy->status = DAMAGED;
    else return f;
    if (f) fclose(f);
    return NULL;
}

static FILE *openSave(int slot) {
    // A bad newest copy can leave a different slot newer than its backup.
    for (;;) {
        int s = slot < 0 ? newest() : slot;
        if (s < 0) return NULL;
        int index = preferred(s);
        if (index < 0) return NULL;
        FILE *f = verified(s, index);
        if (f) return f;
    }
}

bool logbookHasSave(void) {
    if (!categories) return false;
    if (!listed) {
        scan();
        FILE *f = openSave(-1);
        hasSave = f != NULL;
        if (f) fclose(f);
        listed = true;
    }
    return hasSave;
}

static bool restore(FILE *f) {
    if (!f) return false;
    bool ok = worldRestore(f);
    fclose(f);
    return ok;
}

bool logbookContinue(void) {
    if (!categories) return false;
    closePending();
    scan();
    return restore(openSave(-1));
}

bool logbookRestore(void) {
    if (!categories) return false;
    FILE *f = pendingLoad;
    pendingLoad = NULL;
    return restore(f ? f : openSave(selectedSlot));
}

static void preview(Record *r) {
    const WorldObject *pc = worldGet(worldPC()), *area = worldGet(W_AREA);
    snprintf(r->module, sizeof(r->module), "%s", world.module);
    if (area) snprintf(r->area, sizeof(r->area), "%s", area->name);
    if (pc) {
        snprintf(r->leader, sizeof(r->leader), "%s", pc->name);
        r->level = pc->level;
        r->xp = pc->xp;
    }
    r->credits = world.credits;
}

static FILE *createSave(const char *path) {
#ifdef __3DS__
    if (mkdir("sdmc:/3ds", 0777) && errno != EEXIST) return NULL;
    if (mkdir(SAVE_DIR, 0777) && errno != EEXIST) return NULL;
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC | O_SYNC, 0666);
    if (fd < 0) return NULL;
    FILE *f = fdopen(fd, "w+b");
    if (!f) close(fd);
    // libctru turns O_SYNC into FS_WRITE_FLUSH. Batch small world records.
    static char buffer[32*1024];
    if (f) setvbuf(f, buffer, _IOFBF, sizeof(buffer));
    return f;
#else
    return fopen(path, "w+b");
#endif
}

static bool commitSave(FILE *f, int slot, uint32_t generation) {
    Record r = {0};
    if (!fwrite(&r, sizeof(r), 1, f) || !worldSave(f) || fflush(f) || ferror(f)) return false;
    long end = ftell(f);
    if (end < (long)sizeof(r) || !payloadSize(end-(long)sizeof(r))) return false;
    r.bytes = end-sizeof(r);
    if (!payloadCRC(f, r.bytes, &r.payloadCRC)) return false;
    memcpy(r.magic, "TSL1", 4);
    r.profile = journal.profile;
    r.slot = slot;
    r.generation = generation;
    time_t now = time(NULL);
    r.timestamp = now == (time_t)-1 ? 0 : (uint32_t)now;
    preview(&r);
    r.crc = checksum(0, &r, offsetof(Record, crc));
    return !fseek(f, 0, SEEK_SET) && fwrite(&r, sizeof(r), 1, f) && !fflush(f) && !ferror(f);
}

static bool writeSlot(int slot) {
    // The SD card may have changed since the confirmation prompt.
    Pair shown = slots[slot];
    scan();
    Copy *c = slots[slot].copies;
    for (int i = 0; i < 2; ++i) {
        if (c[i].status == UNREADABLE) return false;
        if (slot != AUTO_SLOT && (shown.copies[i].status != c[i].status ||
            (c[i].status == READY && memcmp(&shown.copies[i].record, &c[i].record, sizeof(Record))))) return false;
    }
    int last = newest();
    uint32_t generation = last < 0 ? 1 : slots[last].copies[preferred(last)].record.generation+1;
    int latest = preferred(slot);
    int target = latest == 0 ? 1 : 0;
    if (latest >= 0 && c[target].status == READY) {
        // Never truncate the lone good copy, even if the damaged one's
        // header says it is newer. I/O errors are not evidence of damage.
        FILE *f = verified(slot, latest);
        if (f) { if (fclose(f)) return false; }
        else if (c[latest].status == DAMAGED) target = latest;
        else return false;
    }
    Path path;
    savePath(path, slot, target);
    FILE *f = createSave(path);
    if (!f) return false;
    bool ok = commitSave(f, slot, generation);
    return !fclose(f) && ok;
}

bool logbookAutosave(void) { return categories && writeSlot(AUTO_SLOT); }

// The campaign stores the latest stage of each known quest, newest first.
// Keep that ordering within each tab; sparse IDs are never array indices.
typedef struct { const Category *quest; const Stage *stage; } Entry;
enum { ROWS = 5, LINES = 10, GLYPHS = 40, ROW_Y = 45, SLOT_Y = 22, PITCH = 29, FOOT = 194 };
enum Page { READING, MENU, SLOTS, CONFIRM, MESSAGE };
enum Option { SAVE, LOAD, SOUND, LANGUAGE, TITLE, QUIT, OPTIONS };
static struct {
    enum Page page;
    int option, row, count, textPage, pages;
    bool completed, fromTitle, cancel;
    const char *message;
    Entry entries[MAX_QUESTS];
    char lines[LINES][4*GLYPHS+1];
} book;

// uiParagraph clips after six lines. For the long JRL entries wrap complete
// UTF-8 glyphs at a width guaranteed to fit uiLabel even with 14px glyphs.
static const char *line(const char *text, char *out) {
    while (*text == ' ') ++text;
    const char *start = text, *space = NULL;
    int n = 0;
    while (*text && *text != '\r' && *text != '\n' && n < GLYPHS) {
        if (*text == ' ') space = text;
        unsigned char c = *text++;
        int extra = c < 0xc0 ? 0 : c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        while (extra-- && (*text & 0xc0) == 0x80) ++text;
        ++n;
    }
    if (*text && *text != ' ' && *text != '\r' && *text != '\n' && space) text = space;
    if (out) {
        memcpy(out, start, text-start);
        out[text-start] = 0;
    }
    while (*text == ' ') ++text;
    if (*text == '\r') ++text;
    if (*text == '\n') ++text;
    return text;
}

#ifdef __3DS__
// Expand only after lookup so the original TLK template remains the key.
// The caller draws or paginates the result before requesting another string.
static const char *questText(uint32_t offset) {
    const char *text = languageText(pool+offset);
    if (!strchr(text, '<')) return text;
    static char expanded[8192];
    worldFormat(expanded, sizeof(expanded), text);
    return expanded;
}
#endif

static void paginate(int page) {
    book.textPage = page;
    book.pages = 0;
    if (!book.count) return;
    uint32_t offset = book.entries[book.row].stage->text;
#ifdef __3DS__
    const char *text = questText(offset);
#else
    const char *text = pool+offset;
#endif
    do {
        for (int i = 0; i < LINES; ++i) text = line(text, book.pages == page ? book.lines[i] : NULL);
        ++book.pages;
    } while (*text);
}

static void showQuests(bool completed, const char *focus) {
    book.completed = completed;
    book.count = book.row = 0;
    int count;
    const Quest *current = worldQuests(&count);
    for (int i = 0; i < count; ++i) {
        const Category *q = findCategory(current[i].tag);
        const Stage *s = findStage(q, current[i].stage);
        if (!s || s->end != completed) continue;
        if (focus && !strcasecmp(current[i].tag, focus)) book.row = book.count;
        book.entries[book.count++] = (Entry){q, s};
    }
    paginate(0);
}

static void openSlots(void) {
    scan();
    book.page = SLOTS;
    selectedSlot = newest();
    if (selectedSlot < 0) selectedSlot = 0;
    if (book.option == SAVE) {
        if (selectedSlot == AUTO_SLOT) selectedSlot = 0;
        for (int i = 0; i < MANUAL; ++i)
            if (status(i) == EMPTY) { selectedSlot = i; break; }
    }
}

void logbookOpenObjective(const char *tag) {
    closePending();
    book.fromTitle = false;
    book.page = READING;
    showQuests(false, tag);
    if (!book.count) showQuests(true, tag);
    if (!book.count) book.completed = false;
}

void logbookOpen(int tab) {
    if (tab == 5) { logbookOpenObjective(NULL); return; }
    closePending();
    book.fromTitle = tab == 8;
    book.option = book.fromTitle ? LOAD : SAVE;
    if (book.fromTitle) openSlots();
    else book.page = MENU;
}

static int hit(int y, int top, int count) {
    int dy = y-top;
    return dy >= 0 && dy < PITCH*count && dy%PITCH < 27 ? dy/PITCH : -1;
}

static int readInput(uint32_t down, int x, int y, bool footer) {
    if (down & (KEY_B | KEY_X)) return BOOK_CLOSE;
    if (down & KEY_START) { logbookOpen(7); return BOOK_STAY; }
    if (down & (KEY_L | KEY_R)) showQuests(!book.completed, NULL);
    else if (y >= 15 && y < 42) showQuests(x >= 160, NULL);
    else if (footer && x >= 84 && x < 166) return BOOK_CLOSE;
    else if (book.count) {
        int row = book.row, first = row/ROWS*ROWS;
        int tapped = hit(y, ROW_Y, ROWS);
        if (footer && x < 84) row = first ? first-ROWS : (book.count-1)/ROWS*ROWS;
        else if (footer && x >= 236) row = first+ROWS < book.count ? first+ROWS : 0;
        else if (footer) down |= KEY_A;
        else if (tapped >= 0 && first+tapped < book.count) {
            row = first+tapped;
            if (row == book.row) down |= KEY_A;
        } else if (down & KEY_DUP) row = (row+book.count-1)%book.count;
        else if (down & KEY_DDOWN) row = (row+1)%book.count;
        if (row != book.row) { book.row = row; paginate(0); }
        else if (book.pages > 1 && (down & (KEY_DLEFT | KEY_DRIGHT | KEY_A))) {
            int step = down & KEY_DLEFT ? -1 : 1;
            paginate((book.textPage+book.pages+step)%book.pages);
        }
    }
    return BOOK_STAY;
}

// Do not ask the controller to tear down a running game until a complete,
// checksum-valid replacement is open and ready for worldRestore.
static int prepareLoad(void) {
    closePending();
    pendingLoad = openSave(selectedSlot);
    if (pendingLoad) return BOOK_LOAD;
    book.message = "Cannot load this slot.";
    book.page = MESSAGE;
    return BOOK_STAY;
}

int logbookInput(uint32_t down, touchPosition touch) {
    if (!down) return BOOK_STAY;
    int x = touch.px;
    int y = (down & KEY_TOUCH) && x >= 27 && x < 293 ? touch.py : -1;
    bool footer = y >= FOOT && y < FOOT+27;
    if (book.page == READING) return readInput(down, x, y, footer);
    if (book.page == MENU || book.page == SLOTS) {
        bool menu = book.page == MENU;
        if (footer || (down & KEY_B) || (menu && (down & KEY_START))) {
            if (menu || book.fromTitle) return BOOK_CLOSE;
            book.page = MENU;
            return BOOK_STAY;
        }
        if (menu && (down & KEY_Y)) return BOOK_SOUND;
        int count = menu ? OPTIONS : book.option == SAVE ? MANUAL : SLOT_COUNT;
        int *selected = menu ? &book.option : &selectedSlot;
        int tap = hit(y, SLOT_Y, count);
        if (tap >= 0) { *selected = tap; down |= KEY_A; }
        else if (down & KEY_DUP) *selected = (*selected+count-1)%count;
        else if (down & KEY_DDOWN) *selected = (*selected+1)%count;
        if (!(down & KEY_A)) return BOOK_STAY;
        book.cancel = true;
        if (menu) {
            switch (book.option) {
                case SAVE: case LOAD: openSlots(); break;
                case SOUND: return BOOK_SOUND;
                case LANGUAGE: return BOOK_LANGUAGE;
                case TITLE: case QUIT: book.page = CONFIRM; break;
            }
        } else {
            enum Status s = status(selectedSlot);
            if (s == UNREADABLE || (book.option == LOAD && s != READY)) {
                book.message = s == UNREADABLE ? "Cannot read SD card" : "Cannot load this slot.";
                book.page = MESSAGE;
            } else if (book.fromTitle) return prepareLoad();
            else {
                book.cancel = s != EMPTY;
                book.page = CONFIRM;
            }
        }
    } else if (book.page == CONFIRM) {
        if (down & (KEY_DLEFT | KEY_DRIGHT)) book.cancel = !book.cancel;
        if (footer) { book.cancel = x >= 160; down |= KEY_A; }
        if ((down & KEY_B) || (book.cancel && (down & KEY_A)))
            book.page = book.option <= LOAD ? SLOTS : MENU;
        else if (down & KEY_A) {
            if (book.option == LOAD) return prepareLoad();
            if (book.option == TITLE) return BOOK_TITLE;
            if (book.option == QUIT) return BOOK_QUIT;
            book.message = writeSlot(selectedSlot) ? "Game saved." : "Save failed. Check free space and SD card access.";
            book.page = MESSAGE;
        }
    } else if (footer || (down & (KEY_A | KEY_B))) {
        // Keep payload failures visible in the list. A fresh header-only scan
        // would immediately present a damaged slot as loadable again.
        book.page = book.option == SAVE ? MENU : SLOTS;
    }
    return BOOK_STAY;
}

#ifdef __3DS__
static const char *const options[] = {"Save", "Load", "Sound", "Language", "Main Menu", "Quit"};

static void questTop(void) {
    uiCenter(200, 15, "Journal", GOLD);
    if (!book.count) { uiCenter(200, 105, book.completed ? "No completed quests" : "No active quests", DIM); return; }
    const Entry *entry = book.entries+book.row;
    const Category *q = entry->quest;
    const Stage *s = entry->stage;
    char value[64];
    snprintf(value, sizeof(value), "%d / %d", book.row+1, book.count);
    uiLabel(18, 15, 80, value, MINT);
    uiLabel(291, 15, 90, s->end ? "Completed" : "Active", s->end ? GOLD : MINT);
    uiLabel(18, 36, 364, questText(q->title), PALE);
    uiRect(18, 55, 364, 1, 0x236c);
    for (int i = 0; i < LINES; ++i) uiLabel(18, 62+i*14, 364, book.lines[i], PALE);
    uiRect(18, 205, 364, 1, 0x236c);
    uiLabel(18, 211, 150, pool+q->location, MINT);
    if (s->xp) {
        snprintf(value, sizeof(value), "%lu %s", (unsigned long)s->xp, languageText("XP"));
        uiLabel(176, 211, 90, value, GOLD);
    }
    if (book.pages > 1) {
        snprintf(value, sizeof(value), "<  %d / %d  >", book.textPage+1, book.pages);
        uiLabel(286, 211, 96, value, GOLD);
    }
}

static const char *slotLabel(int slot) {
    static const char *const labels[] = {"1", "2", "3", "4", "5", "Auto"};
    return labels[slot];
}

static const char *slotState(int slot) {
    enum Status s = status(slot);
    return s == EMPTY ? "Empty." : s == DAMAGED ? "Damaged save" : "Cannot read SD card";
}

static void dateLabel(char date[24], uint32_t timestamp) {
    time_t stamp = timestamp;
    struct tm *tm = timestamp ? localtime(&stamp) : NULL;
    if (!tm || !strftime(date, 24, "%Y-%m-%d %H:%M", tm)) strcpy(date, "--");
}

void logbookTop(void) {
    if (book.page == READING) { questTop(); return; }
    bool picking = book.page == SLOTS || (book.page == CONFIRM && book.option <= LOAD) ||
                   (book.page == MESSAGE && book.option == LOAD);
    uiCenter(200, 18, picking ? options[book.option] : "Menu", GOLD);
    uiRect(18, 40, 364, 1, 0x236c);
    char label[128];
    snprintf(label, sizeof(label), "%s  %08lX", languageText("Profile"), (unsigned long)journal.profile);
    uiLabel(18, 208, 180, label, DIM);
    Record current = {0};
    const Record *r = &current;
    if (picking) {
        snprintf(label, sizeof(label), "%s  %s", languageText("Slot"), languageText(slotLabel(selectedSlot)));
        uiLabel(19, 53, 120, label, MINT);
        int index = preferred(selectedSlot);
        if (index < 0) { uiCenter(200, 116, slotState(selectedSlot), DIM); return; }
        r = &slots[selectedSlot].copies[index].record;
        dateLabel(label, r->timestamp);
        uiLabel(230, 53, 152, label, PALE);
    } else {
        if (book.fromTitle) return;
        preview(&current);
    }
    uiLabel(19, 84, 362, r->leader, GOLD);
    snprintf(label, sizeof(label), "%s  %ld     %s  %ld     %ld %s", languageText("Level"),
             (long)r->level, languageText("XP"), (long)r->xp, (long)r->credits, languageText("credits"));
    uiLabel(19, 108, 362, label, PALE);
    uiRect(18, 140, 364, 1, 0x236c);
    uiLabel(19, 158, 362, r->area, MINT);
    uiLabel(272, 208, 110, r->module, DIM);
}

static void questBottom(void) {
    uiButton(27, 15, 129, "Active", !book.completed);
    uiButton(164, 15, 129, "Completed", book.completed);
    int first = book.row/ROWS*ROWS;
    for (int i = first; i < first+ROWS && i < book.count; ++i)
        uiButton(27, ROW_Y+(i-first)*PITCH, 266, questText(book.entries[i].quest->title), i == book.row);
    uiButton(27, FOOT, 52, "<", false);
    uiButton(84, FOOT, 77, "Close", false);
    uiButton(166, FOOT, 65, "Read", book.pages > 1);
    uiButton(236, FOOT, 57, ">", false);
}

static void slotBottom(void) {
    int count = book.option == SAVE ? MANUAL : SLOT_COUNT;
    for (int i = 0; i < count; ++i) {
        int y = SLOT_Y+PITCH*i, index = preferred(i);
        bool selected = i == selectedSlot;
        uiButton(27, y, 44, slotLabel(i), selected);
        if (index < 0) uiLabel(78, y+6, 215, slotState(i), selected ? GOLD : DIM);
        else {
            const Record *r = &slots[i].copies[index].record;
            char date[24];
            dateLabel(date, r->timestamp);
            uiLabel(78, y, 100, r->leader, selected ? GOLD : MINT);
            uiLabel(181, y, 112, date, PALE);
            uiLabel(78, y+14, 215, *r->area ? r->area : r->module, selected ? PALE : DIM);
        }
    }
    uiButton(27, FOOT, 266, "Back", false);
}

static const char *prompt(void) {
    if (book.option == LOAD) return "Load this save? Unsaved progress will be lost.";
    if (book.option == TITLE) return "Return to the main menu? Unsaved progress will be lost.";
    if (book.option == QUIT) return "Quit the game? Unsaved progress will be lost.";
    return status(selectedSlot) == EMPTY ? "Save your current progress to the SD card?" :
                                          "Overwrite this save with your current progress?";
}

void logbookBottom(void) {
    uiBegin(true);
    switch (book.page) {
        case READING: questBottom(); break;
        case MENU:
            for (int i = 0; i < OPTIONS; ++i) uiButton(27, SLOT_Y+i*PITCH, 266, options[i], i == book.option);
            uiButton(27, FOOT, 266, "Resume", false);
            break;
        case SLOTS: slotBottom(); break;
        case CONFIRM:
            uiParagraph(28, 72, 264, prompt(), PALE);
            uiButton(27, FOOT, 129, options[book.option], !book.cancel);
            uiButton(164, FOOT, 129, "Cancel", book.cancel);
            break;
        case MESSAGE:
            uiParagraph(28, 72, 264, book.message, PALE);
            uiButton(27, FOOT, 266, "Back", true);
            break;
    }
    uiPresent();
}
#endif
