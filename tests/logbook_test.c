#undef NDEBUG
#include <assert.h>
#include <ctype.h>
#include "../src/logbook.c"

// A real binary payload crossing several stream boundaries, independent of
// world.c's internal version. Nothing here opens the installation's saves.
World world;
static WorldObject actors[64];
static Quest quests[256];
static int questCount, restores;
static enum { NORMAL, INTERRUPTED, SHORT } writing;

const Quest *worldQuests(int *count) {
    *count = questCount;
    return quests;
}

bool worldSave(FILE *file) {
    if (!fwrite(&world.credits, 4, 1, file)) return false;
    if (writing != NORMAL) return writing == SHORT;
    return fwrite(actors, sizeof(actors), 1, file) == 1;
}

bool worldRestore(FILE *file) {
    ++restores;
    return fread(&world.credits, 4, 1, file) && fread(actors, sizeof(actors), 1, file) && fgetc(file) == EOF;
}

static int key(uint32_t down) { return logbookInput(down, (touchPosition){0}); }
static int tap(int x, int y) { return logbookInput(KEY_TOUCH, (touchPosition){x, y}); }

static void match(FILE *file, const char *text) {
    do { assert(fgetc(file) == (unsigned char)*text); } while (*text++);
}

static void readAll(const Stage *s) {
    const char *next = pool+s->text;
    int pages = book.pages;
    assert(pages > 0);
    for (int p = 0; p < pages; ++p) {
        assert(book.textPage == p);
        for (int i = 0; i < LINES; ++i) {
            for (const char *ch = book.lines[i]; *ch; ++ch) {
                if (isspace((unsigned char)*ch)) continue;
                while (isspace((unsigned char)*next)) ++next;
                assert(*next++ == *ch);
            }
        }
        assert(key(KEY_A) == BOOK_STAY);
    }
    while (isspace((unsigned char)*next)) ++next;
    assert(!*next && !book.textPage);
}

static void journalChecks(FILE *file) {
    uint32_t length, profile, total;
    assert(fread(&length, 4, 1, file) && fread(&profile, 4, 1, file) && fread(&total, 4, 1, file));
    long offset = ftell(file);
    assert(!logbookLoad(file, length-1) && !logbookProfile());
    assert(!fseek(file, offset, SEEK_SET) && !logbookLoad(file, length+1));
    assert(!fseek(file, offset, SEEK_SET));
    unsigned char *blob = malloc(length);
    assert(blob && fread(blob, length, 1, file));
    // Truncation, CRC damage and a well-checksummed out-of-pool tag offset.
    FILE *bad = tmpfile();
    assert(bad && fwrite(blob, length-1, 1, bad));
    rewind(bad);
    assert(!logbookLoad(bad, length));
    rewind(bad);
    blob[sizeof(JournalHeader)] ^= 1;
    assert(fwrite(blob, length, 1, bad));
    rewind(bad);
    assert(!logbookLoad(bad, length));
    JournalHeader *h = (JournalHeader *)blob;
    ((Category *)(h+1))->tag = h->bytes;
    h->crc = checksum(checksum(0, h, offsetof(JournalHeader, crc)), h+1, length-sizeof(*h));
    rewind(bad);
    assert(fwrite(blob, length, 1, bad));
    rewind(bad);
    assert(!logbookLoad(bad, length));
    free(blob);
    fclose(bad);
    assert(!fseek(file, offset, SEEK_SET) && logbookLoad(file, length));
    assert(ftell(file) == offset+(long)length && profile == logbookProfile());
    assert(total == journal.quests && total <= MAX_QUESTS);
    uint32_t seen = 0;
    Quest sample[MAX_QUESTS];
    int active = 0, done = 0;
    for (uint32_t i = 0; i < total; ++i) {
        uint32_t info[5];
        assert(fread(quests[0].tag, 64, 1, file) && fread(info, sizeof(info), 1, file));
        const Category *q = findCategory(quests[0].tag);
        assert(q && q->planet == info[0] && q->plot == info[1] && q->base == info[2] &&
               q->priority == info[3] && q->count == info[4]);
        match(file, pool+q->title);
        match(file, pool+q->location);
        assert(!logbookXP(quests[0].tag, -1));
        for (uint32_t j = 0; j < info[4]; ++j) {
            uint32_t id, end, xp;
            float fraction;
            assert(fread(&id, 4, 1, file) && fread(&end, 4, 1, file) && fread(&xp, 4, 1, file) && fread(&fraction, 4, 1, file));
            const Stage *s = findStage(q, id);
            assert(s && s->end == end && s->fraction == fraction && logbookXP(quests[0].tag, id) == (int)xp);
            match(file, pool+s->text);
            questCount = 1;
            quests[0].stage = id;
            logbookOpen(5);
            assert(book.count == 1 && book.completed == end && book.entries[0].stage == s);
            readAll(s);
            if (j == (i%2 ? info[4]-1 : 0)) {
                sample[i] = quests[0];
                if (end) ++done;
                else ++active;
            }
            ++seen;
        }
    }
    assert(seen == journal.stages && fgetc(file) == EOF && !logbookXP("missing", 10));
    memcpy(quests, sample, total*sizeof(Quest));
    questCount = total;
    logbookOpen(5);
    assert(book.count == active && !book.completed);
    key(KEY_DUP);
    assert(book.row == active-1);
    tap(258, 200);
    assert(!book.row);
    tap(52, 200);
    assert(book.row == (active-1)/ROWS*ROWS);
    key(KEY_R);
    assert(book.completed && book.count == done && !book.row);
    tap(100, 25);
    assert(!book.completed && book.count == active);
    assert(tap(120, 209) == BOOK_CLOSE);
    quests[0]=(Quest){.tag="tutorial_garage",.stage=10};
    quests[1]=(Quest){.tag="tutorial_heal_pc",.stage=90};
    quests[2]=(Quest){.tag="tutorial_fix_ebo",.stage=20};
    questCount=3;
    logbookOpenObjective("tutorial_fix_ebo");
    assert(book.count==2 && !book.completed && book.row==1);
    readAll(findStage(findCategory("tutorial_fix_ebo"),20));
    logbookOpen(5);
    assert(book.row==0 && book.entries[0].quest==findCategory("tutorial_garage"));
    questCount = 0;
    logbookOpen(5);
    key(KEY_DDOWN);
    assert(!book.count && key(KEY_B) == BOOK_CLOSE);
    printf("Checked %u quests and %u stage objectives\n", total, seen);
}

static void flip(int slot, int copy, long at) {
    Path path;
    savePath(path, slot, copy);
    FILE *f = fopen(path, "r+b");
    assert(f && !fseek(f, at, SEEK_SET));
    int c = fgetc(f);
    assert(c != EOF && !fseek(f, at, SEEK_SET) && fputc(c^1, f) != EOF && !fclose(f));
}

static void replaceHeader(int slot, int copy, Record r) {
    Path path;
    savePath(path, slot, copy);
    FILE *f = fopen(path, "r+b");
    r.crc = checksum(0, &r, offsetof(Record, crc));
    assert(f && fwrite(&r, sizeof(r), 1, f) && !fclose(f));
}

static void erase(int slot, int copy) {
    Path path;
    savePath(path, slot, copy);
    assert(!remove(path));
}

static void autoChecks(void) {
    assert(!logbookHasSave() && !logbookContinue());
    logbookOpen(8);
    assert(key(KEY_A) == BOOK_STAY && book.page == MESSAGE);
    assert(key(KEY_B) == BOOK_STAY && key(KEY_B) == BOOK_CLOSE);
    world.credits = 1;
    actors[63].hp = 111;
    assert(logbookAutosave() && logbookHasSave());
    const Record r = slots[AUTO_SLOT].copies[0].record;
    assert(r.credits == 1 && r.level == 4 && r.xp == 2411 && r.timestamp && !strcmp(r.leader, "T3-M4") &&
           !strcmp(r.area, "Ebon Hawk") && !strcmp(r.module, "001ebo"));
    world.credits = 2;
    actors[63].hp = 222;
    assert(logbookAutosave());
    flip(AUTO_SLOT, 1, sizeof(Record)+32770);
    assert(logbookContinue() && world.credits == 1 && actors[63].hp == 111);
    // An interrupted third write must not overwrite the sole valid backup.
    writing = INTERRUPTED;
    assert(!logbookAutosave());
    writing = SHORT;
    assert(!logbookAutosave());
    writing = NORMAL;
    world.credits = 9;
    assert(logbookContinue() && world.credits == 1);
    int prior = restores;
    flip(AUTO_SLOT, 0, offsetof(Record, area));
    assert(!logbookContinue() && restores == prior);
    replaceHeader(AUTO_SLOT, 0, r);
    Record foreign = r;
    foreign.profile ^= 1;
    replaceHeader(AUTO_SLOT, 0, foreign);
    assert(!logbookContinue() && !logbookAutosave());
    foreign = r;
    foreign.slot = 3;
    replaceHeader(AUTO_SLOT, 0, foreign);
    assert(!logbookContinue() && !logbookAutosave() && restores == prior);
    Record wrap = r;
    wrap.generation = UINT32_MAX;
    wrap.timestamp = UINT32_MAX;
    replaceHeader(AUTO_SLOT, 0, wrap);
    world.credits = 3;
    assert(logbookAutosave() && logbookContinue() && world.credits == 3);
    assert(slots[AUTO_SLOT].copies[1].record.generation == 0);
    Path path;
    savePath(path, AUTO_SLOT, 1);
    FILE *f = fopen(path, "ab");
    assert(f && fputc(77, f) != EOF && !fclose(f));
    assert(logbookContinue() && world.credits == 1);
    erase(AUTO_SLOT, 1);
    erase(AUTO_SLOT, 0);
    assert(!logbookContinue());
}

static void manualChecks(void) {
    logbookOpen(7);
    assert(tap(100, 85) == BOOK_SOUND && tap(100, 115) == BOOK_LANGUAGE);
    assert(tap(100, 143) == BOOK_STAY && key(KEY_A) == BOOK_STAY && book.page == MENU);
    tap(100, 143);
    key(KEY_DLEFT);
    assert(key(KEY_A) == BOOK_TITLE);
    logbookOpen(7);
    tap(100, 177);
    assert(tap(100, 203) == BOOK_QUIT);
    for (int i = 0; i < MANUAL; ++i) {
        world.credits = 20+i;
        logbookOpen(7);
        key(KEY_A);
        assert(selectedSlot == i);
        key(KEY_A);
        assert(book.page == CONFIRM && !book.cancel);
        key(KEY_A);
        assert(book.page == MESSAGE && logbookHasSave() && logbookContinue() && world.credits == 20+i);
    }
    logbookOpen(7);
    key(KEY_A);
    key(KEY_DDOWN);
    assert(selectedSlot == 0);
    key(KEY_A);
    assert(book.page == CONFIRM && book.cancel);
    key(KEY_A);
    assert(book.page == SLOTS);
    key(KEY_A);
    // The slot changed after confirmation was offered. The replacement is
    // never silently overwritten by the user's stale menu selection.
    Record changed = slots[0].copies[0].record;
    changed.generation += 17;
    replaceHeader(0, 0, changed);
    key(KEY_DRIGHT);
    key(KEY_A);
    assert(book.page == MESSAGE && logbookContinue() && world.credits == 20);
    world.credits = 80;
    assert(logbookAutosave());
    world.credits = 90;
    logbookOpen(7);
    key(KEY_A);
    tap(150, 25);
    tap(100, 208);
    assert(logbookContinue() && world.credits == 90);
    flip(0, 1, sizeof(Record)+3);
    // Continue picks the newer autosave, not slot 1's older valid backup.
    assert(logbookContinue() && world.credits == 80);
    logbookOpen(8);
    assert(tap(100, 26) == BOOK_LOAD && logbookRestore() && world.credits == 20);
    flip(0, 0, sizeof(Record)+3);
    int prior = restores;
    logbookOpen(7);
    tap(100, 56);
    tap(100, 26);
    assert(tap(90, 205) == BOOK_STAY && book.page == MESSAGE && restores == prior);
    assert(key(KEY_B) == BOOK_STAY && book.page == SLOTS && status(selectedSlot) == DAMAGED);
    assert(key(KEY_A) == BOOK_STAY && book.page == MESSAGE && restores == prior);
    flip(0, 0, sizeof(Record)+3);
    logbookOpen(7);
    key(KEY_DDOWN);
    key(KEY_A);
    tap(110, SLOT_Y+2*PITCH+6);
    assert(book.cancel && key(KEY_A) == BOOK_STAY && book.page == SLOTS);
    key(KEY_A);
    key(KEY_DLEFT);
    assert(key(KEY_A) == BOOK_LOAD && logbookRestore() && world.credits == 22);
    logbookOpen(8);
    assert(tap(100, SLOT_Y+5*PITCH+6) == BOOK_LOAD && logbookRestore() && world.credits == 80);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    FILE *file = fopen(argv[1], "rb");
    assert(file);
    journalChecks(file);
    assert(!fclose(file));
    world = (World){.objects=actors, .count=64, .leader=W_NPC, .module="001ebo"};
    actors[W_NPC] = (WorldObject){.type=W_CREATURE, .name="T3-M4", .level=4, .xp=2411};
    actors[W_AREA] = (WorldObject){.type=0x20000, .name="Ebon Hawk"};
    autoChecks();
    manualChecks();
    logbookExit();
    assert(!logbookHasSave() && !logbookAutosave() && !logbookContinue());
    puts("Campaign save pair, recovery, preview and menu checks passed");
    return 0;
}
