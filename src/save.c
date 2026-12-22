#include "save.h"
#include "journal.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define SAVE_DIR "sdmc:/3ds/Deckwalk"

typedef struct {
    char magic[4];
    u32 profile, generation;
    Progress progress;
    u32 slot, timestamp, crc;
} Record;

// DWS1 ended after MedicalState: its CRC occupies the new decision field.
enum { LEGACY_CRC = offsetof(Record, progress.decision), V2_TAIL = offsetof(Record, progress.squad) };
_Static_assert(LEGACY_CRC == 64 && V2_TAIL == 92 && sizeof(Record) == 144, "Update save format version");

static u32 checksum(const Record *record, size_t length) {
    const u8 *bytes = (const u8 *)record;
    u32 crc = ~0u;
    for (size_t i = 0; i < length; ++i) {
        crc ^= bytes[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
    }
    return ~crc;
}

static bool validProgress(const Progress *p) {
    return p->room < ROOM_COUNT && p->firstPerson <= 1 && p->phase <= INSIDE &&
        (p->phase == INSIDE) == (p->medical.stage != 0) && p->decision <= 2 &&
        isfinite(p->pos.x) && isfinite(p->pos.y) && isfinite(p->pos.z) &&
        isfinite(p->yaw) && isfinite(p->pitch) && isfinite(p->facing) &&
        medicalValid(&p->medical) && partyValid(&p->hero) && squadValid(&p->squad,p->hero.human);
}

typedef char Path[sizeof(SAVE_DIR "/00000000-a.sav")];

static void savePath(Path path, u32 profile, int slot, int copy) {
    // Slot 1 keeps the original a/b pair, slot 2 uses c/d, and so on.
    snprintf(path, sizeof(Path), SAVE_DIR "/%08lx-%c.sav", (unsigned long)profile, 'a'+2*slot+copy);
}

static bool decode(Record *r, ssize_t size, u32 profile, int slot, const char *path) {
    if (size == LEGACY_CRC + 4 && !slot && !memcmp(r->magic, "DWS1", 4)) {
        if (r->profile != profile || r->progress.decision != checksum(r, LEGACY_CRC)) return false;
        r->progress.decision = 0;
        r->progress.hero = (Hero){.level = 3, .alignment = 50};
        u64 timestamp;
        r->timestamp = archive_getmtime(path, &timestamp) == 0 ? (u32)timestamp : 0;
        squadInit(&r->progress.squad,false);
    } else if (size == V2_TAIL+12 && !memcmp(r->magic, "DWS2", 4)) {
        // Old slot, timestamp and CRC now occupy the first 12 bytes of Squad.
        u32 tail[3];
        memcpy(tail, &r->progress.squad, sizeof(tail));
        if (r->profile != profile || tail[0] != (u32)slot || tail[2] != checksum(r,V2_TAIL+8)) return false;
        r->timestamp = tail[1];
        squadInit(&r->progress.squad,r->progress.hero.human);
    } else if (size != (ssize_t)sizeof(Record) || memcmp(r->magic, "DWS3", 4) ||
               r->profile != profile || r->slot != (u32)slot ||
               r->crc != checksum(r, offsetof(Record, crc))) return false;
    if (!validProgress(&r->progress)) return false;
    // The test roster had no recruitment events. Preserve the leader and
    // gear, but don't show the prefilled party in previews or after loading.
    r->progress.squad.count=1;
    return true;
}

// Generation numbers are shared across slots. Continue doesn't depend on the
// clock being correct, or even advancing between writes. Allow u32 wraparound.
static bool newer(u32 generation, u32 previous) {
    return (s32)(generation - previous) > 0;
}

// Recover from either copy. Return the safe write target, or -1 if an I/O
// failure on either side could have hidden a newer save.
static int readPair(u32 profile, int slot, SaveSlot *out) {
    bool readable = true;
    int latest = -1;
    out->state = SLOT_EMPTY;
    for (int copy = 0; copy < 2; ++copy) {
        Path path;
        savePath(path, profile, slot, copy);
        int fd = open(path, O_RDONLY);
        if (fd < 0) {
            if (errno != ENOENT) readable = false;
            continue;
        }
        // Read past the expected end to reject oversized files in one call.
        struct { Record record; u32 extra; } data;
        ssize_t size = read(fd, &data, sizeof(data));
        if (close(fd) || size < 0) {
            readable = false;
            continue;
        }
        Record *r = &data.record;
        if (!decode(r, size, profile, slot, path)) {
            if (latest < 0) out->state = SLOT_DAMAGED;
            continue;
        }
        if (latest < 0 || newer(r->generation, out->generation)) {
            latest = copy;
            out->state = SLOT_READY;
            out->generation = r->generation;
            out->timestamp = r->timestamp;
            out->progress = r->progress;
        }
    }
    if (!readable && latest < 0) out->state = SLOT_UNREADABLE;
    return !readable ? -1 : latest == 0 ? 1 : 0;
}

void saveList(u32 profile, SaveList *list) {
    list->profile = profile;
    list->latest = -1;
    for (int i = 0; i < SAVE_SLOTS; ++i) {
        SaveSlot *slot = &list->slots[i];
        readPair(profile, i, slot);
        if (slot->state == SLOT_READY &&
            (list->latest < 0 || newer(slot->generation, list->slots[list->latest].generation)))
            list->latest = i;
    }
}

bool saveWrite(const SaveList *list, int slot, const Progress *progress) {
    if ((unsigned)slot >= SAVE_SLOTS || !validProgress(progress)) return false;
    if (mkdir("sdmc:/3ds", 0777) && errno != EEXIST) return false;
    if (mkdir(SAVE_DIR, 0777) && errno != EEXIST) return false;

    // Don't overwrite a save that wasn't shown when the player confirmed.
    SaveSlot current;
    int copy = readPair(list->profile, slot, &current);
    const SaveSlot *shown = &list->slots[slot];
    if (copy < 0 || current.state != shown->state ||
        (current.state == SLOT_READY && current.generation != shown->generation)) return false;

    u32 generation = list->latest < 0 ? 1 : list->slots[list->latest].generation + 1;
    Record record = {.magic = {'D','W','S','3'}, .profile = list->profile, .generation = generation,
                     .progress = *progress, .slot = slot, .timestamp = (u32)time(NULL)};
    record.crc = checksum(&record, offsetof(Record, crc));

    // Only truncate the older copy. libctru maps O_SYNC to FS_WRITE_FLUSH.
    Path path;
    savePath(path, list->profile, slot, copy);
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_SYNC, 0666);
    if (fd < 0) return false;
    ssize_t size = write(fd, &record, sizeof(record));
    return close(fd) == 0 && size == (ssize_t)sizeof(record);
}
