#include "language.h"
#include "ui.h"
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define ROOT "sdmc:/3ds/Deckwalk"
#define SETTING ROOT "/language.cfg"

// A pack is a sorted table of exact English keys and UTF-8 replacements.
// Keys are strings, not hashes: ambiguous matches must never replace unrelated UI.
typedef struct { char magic[4]; u32 profile, count, size; } HeaderLang;
typedef struct { u32 key, value; } Pair;
typedef struct { u32 index; char *record; } Cached;
typedef struct {
    Pair *pairs;
    char *pool;
    u32 count;
    FILE *stream;
    Cached cache[32];
    unsigned next;
} Table;
static Table russian, imported, bundled;
static u32 profile;

static const struct { const char *code, *name; } languages[] = {
    {"en", "English"}, {"ru", "Русский"}, {"fr", "Français"}, {"de", "Deutsch"},
    {"es", "Español"}, {"it", "Italiano"}, {"pl", "Polski"}, {"pt", "Português"},
    {"cs", "Čeština"}, {"uk", "Українська"}, {"tr", "Türkçe"}
};
enum { ENGLISH, RUSSIAN, COUNT = sizeof(languages)/sizeof(languages[0]), ROWS = 4 };
static int choices[COUNT], total, active, selected;
static bool russianSD, dirty;
static const char *warning;

static void release(Table *table) {
    if (table->stream) {
        fclose(table->stream);
        for (unsigned i=0; i<32; ++i) free(table->cache[i].record);
    }
    free(table->pairs);
    *table = (Table){0};
}

static bool header(FILE *file, HeaderLang *h) {
    if (!fread(h, sizeof(*h), 1, file) || !h->count || !h->size) return false;
    if (!memcmp(h->magic, "DWL1", 4)) return h->count <= 16384 && h->size <= 4*1024*1024;
    return !memcmp(h->magic, "DWL2", 4) && h->count <= 131072 && h->size <= 32*1024*1024;
}

static bool readTable(FILE *file, const HeaderLang *h, Table *table) {
    size_t bytes = h->count * sizeof(Pair);
    Pair *pairs = malloc(bytes + h->size);
    if (!pairs) return false;
    char *pool = (char *)pairs + bytes;
    if (!fread(pairs, bytes + h->size, 1, file)) goto invalid;
    u32 start = 0;
    for (u32 i = 0; i < h->count; ++i) {
        u32 value = pairs[i].value, end = i+1 < h->count ? pairs[i+1].key : h->size;
        if (pairs[i].key != start || value <= start || value >= end || end > h->size ||
            pool[value-1] || pool[end-1] || !pool[start] || !pool[value] ||
            (i && strcmp(pool+pairs[i-1].key, pool+start) >= 0)) goto invalid;
        start = end;
    }
    *table = (Table){.pairs=pairs, .pool=pool, .count=h->count};
    return true;
invalid:
    free(pairs);
    return false;
}

// DWL2 pairs store a hash and relative record offset. Keep only the index
// and recently displayed pages resident. The final offset bounds the last read.
static bool openTable(FILE *file, const HeaderLang *h, Table *table) {
    if (!memcmp(h->magic, "DWL1", 4)) {
        bool ok = readTable(file, h, table);
        fclose(file);
        return ok;
    }
    Pair *pairs = malloc((h->count+1)*sizeof(Pair));
    if (!pairs || fread(pairs, sizeof(Pair), h->count, file) != h->count || pairs[0].value ||
        fseek(file, 0, SEEK_END) || ftell(file) != (long)(sizeof(*h)+h->count*sizeof(Pair)+h->size)) goto invalid;
    pairs[h->count].value = h->size;
    for (u32 i=0; i<h->count; ++i) {
        u32 start = pairs[i].value, end = pairs[i+1].value;
        if (end <= start || end-start < 4 || end-start > 16384 ||
            (i && pairs[i-1].key > pairs[i].key)) goto invalid;
    }
    *table = (Table){.pairs=pairs, .count=h->count, .stream=file};
    return true;
invalid:
    free(pairs);
    fclose(file);
    return false;
}

static const char *streamLookup(Table *table, const char *key) {
    u32 hash = 2166136261u;
    for (const unsigned char *p=(const unsigned char *)key; *p; ++p) hash = (hash ^ *p)*16777619u;
    u32 low=0, high=table->count;
    while (low < high) {
        u32 mid = (low+high)/2;
        if (table->pairs[mid].key < hash) low = mid+1;
        else high = mid;
    }
    for (u32 i=low; i<table->count && table->pairs[i].key==hash; ++i) {
        char *data = NULL;
        for (unsigned j=0; j<32; ++j) {
            if (table->cache[j].index == i+1) { data=table->cache[j].record; break; }
        }
        if (!data) {
            u32 start=table->pairs[i].value, bytes=table->pairs[i+1].value-start;
            long offset=sizeof(HeaderLang)+table->count*sizeof(Pair)+start;
            data=malloc(bytes);
            if (!data || fseek(table->stream,offset,SEEK_SET) || !fread(data,bytes,1,table->stream) ||
                !*data || data[bytes-1] || !memchr(data,0,bytes-2)) {
                free(data);
                return NULL;
            }
            Cached *slot=&table->cache[table->next++%32];
            free(slot->record);
            *slot=(Cached){i+1,data};
        }
        if (!strcmp(data,key)) return data+strlen(key)+1;
    }
    return NULL;
}

static const char *lookup(Table *table, const char *key) {
    if (table->stream) return streamLookup(table,key);
    u32 low = 0, high = table->count;
    while (low < high) {
        u32 mid = (low+high)/2;
        const Pair *p = table->pairs + mid;
        int cmp = strcmp(key, table->pool + p->key);
        if (!cmp) return table->pool + p->value;
        if (cmp < 0) high = mid;
        else low = mid+1;
    }
    return NULL;
}

const char *languageCode(void) { return languages[choices[active]].code; }

const char *languageText(const char *text) {
    if (active == ENGLISH) return text;
    const char *translation = lookup(&imported, text);
    if (!translation && choices[active] == RUSSIAN) {
        translation = lookup(&russian, text);
        if (!translation) translation = lookup(&bundled, text);
    }
    return translation ? translation : text;
}

static FILE *openPack(int id, HeaderLang *h) {
    char path[sizeof(ROOT "/languages/ru.dwl")];
    snprintf(path, sizeof(path), ROOT "/languages/%s.dwl", languages[id].code);
    FILE *file = fopen(path, "rb");
    if (file && (!header(file, h) || h->profile != profile)) {
        fclose(file);
        return NULL;
    }
    return file;
}

static bool use(int index) {
    int id = choices[index];
    Table next = {0};
    if (id > RUSSIAN || (id == RUSSIAN && russianSD)) {
        HeaderLang h;
        FILE *file = openPack(id, &h);
        if (!file || !openTable(file, &h, &next)) return false;
    }
    release(&imported);
    imported = next;
    active = index;
    return true;
}

bool languageLoad(FILE *file) {
    HeaderLang h;
    if (!uiLoadAlphabet(file) || !header(file, &h) || memcmp(h.magic,"DWL1",4) || !readTable(file, &h, &russian)) return false;
    profile = h.profile;
    // The final string-reference index is used only by the desktop converter.
    u32 bytes;
    if (!fread(&bytes, sizeof(bytes), 1, file) || bytes > 16*1024*1024 ||
        fseek(file, bytes, SEEK_CUR) || !fread(&h, sizeof(h), 1, file) ||
        memcmp(h.magic, "IDX1", 4) || h.profile != profile || h.size != bytes) {
        languageExit();
        return false;
    }
#ifdef BUNDLED_MEDIA
    FILE *campaign = fopen("romfs:/languages/ru.dwl", "rb");
    if (campaign) {
        if (!header(campaign, &h) || h.profile != profile) fclose(campaign);
        else openTable(campaign, &h, &bundled);
    }
#endif
    choices[0] = ENGLISH;
    total = 1;
    for (int id = RUSSIAN; id < COUNT; ++id) {
        FILE *pack = openPack(id, &h);
        if (id == RUSSIAN) russianSD = pack != NULL;
        if (pack || id == RUSSIAN) choices[total++] = id;
        if (pack) fclose(pack);
    }
    FILE *saved = fopen(SETTING, "rb");
    if (saved) {
        char code[2];
        if (fread(code, sizeof(code), 1, saved)) {
            for (int i = 1; i < total; ++i)
                if (!memcmp(code, languages[choices[i]].code, 2)) use(i);
        }
        fclose(saved);
    }
    return true;
}

void languageExit(void) {
    release(&imported);
    release(&russian);
    release(&bundled);
    active = ENGLISH;
}

static bool persist(void) {
    mkdir("sdmc:/3ds", 0777);
    mkdir(ROOT, 0777);
    FILE *file = fopen(SETTING, "wb");
    if (!file) return false;
    bool ok = fwrite(languages[choices[active]].code, 2, 1, file) == 1;
    return fclose(file) == 0 && ok;
}

void languageOpen(void) {
    selected = active;
    warning = NULL;
    dirty = true;
}

bool languageInput(u32 down, touchPosition touch) {
    if (down & KEY_B) return true;
    if (!down) return false;
    dirty = true;
    warning = NULL;
    if (down & KEY_TOUCH) {
        if (touch.px < 27 || touch.px >= 293) return false;
        if (touch.py >= 194 && touch.py < 221) {
            if (total <= ROWS || (touch.px >= 118 && touch.px < 202)) return true;
            if (touch.px < 112) down |= KEY_LEFT;
            if (touch.px >= 208) down |= KEY_RIGHT;
        } else if (touch.py >= 49 && touch.py < 49+ROWS*31) {
            int row = touch.py-49;
            int index = selected/ROWS*ROWS + row/31;
            if (row%31 >= 27 || index >= total) return false;
            selected = index;
            down |= KEY_A;
        }
    }
    if (down & KEY_A) {
        if (selected != active && !use(selected)) warning = "Cannot read text pack.";
        else if (!persist()) warning = "Changed for this session only.";
        else return true;
    } else if (down & KEY_UP) selected = (selected+total-1)%total;
    else if (down & KEY_DOWN) selected = (selected+1)%total;
    else if (down & (KEY_LEFT | KEY_L)) selected = selected < ROWS ? total-1 : selected-ROWS;
    else if (down & (KEY_RIGHT | KEY_R)) selected = ((selected/ROWS+1)*ROWS < total) ? (selected/ROWS+1)*ROWS : 0;
    return false;
}

void languageHud(void) {
    if (!dirty) return;
    dirty = false;
    uiBegin(true);
    uiCenter(160, 22, "Text language", MINT);
    int first = selected/ROWS*ROWS;
    for (int i = first; i < first+ROWS && i < total; ++i)
        uiButton(27, 49+(i-first)*31, 266, languages[choices[i]].name, selected == i);
    int id = choices[selected];
    const char *detail = id == ENGLISH ? "Original text and interface" : id != RUSSIAN ? "SD text / English interface" :
                         russianSD ? "SD text / Russian interface" :
                         bundled.count ? "Campaign text / Russian interface" : "Interface and prologue only";
    uiCenter(160, 174, warning ? warning : detail, warning ? GOLD : PALE);
    if (total > ROWS) {
        uiButton(27, 194, 85, "<", false);
        uiButton(118, 194, 84, "Back", false);
        uiButton(208, 194, 85, ">", false);
    } else uiButton(27, 194, 266, "Back", false);
    uiPresent();
}
