#include "gallery.h"
#include "media.h"
#include "logbook.h"
#include "language.h"
#include "movies.h"
#include "story.h"
#include "ui.h"
#include "world.h"
#include <string.h>
#include <strings.h>

enum { PAGE = 5, LIMIT = 256 };
typedef struct { char ref[32]; u32 title, unlocked; } Film;
static Film films[LIMIT];
static char history[64];
static int order[LIMIT], count, visible, selected;
static bool reveal, skip, dirty, failed;

static Film *lookup(const char *ref) {
    size_t n = strcspn(ref,".");
    if (n >= sizeof(films[0].ref)) return NULL;
    for (int i = 0; i < count; ++i)
        if (!films[i].ref[n] && !strncasecmp(films[i].ref,ref,n)) return films+i;
    return NULL;
}

static void load(void) {
    if (count) return;
    FILE *f = fopen(MEDIA_ROOT "movies/gallery.idx","rb");
    if (!f) return;
    struct { char magic[4]; u32 count; } header;
    bool ok = fread(&header,sizeof(header),1,f) && !memcmp(header.magic,"DWG1",4) &&
              header.count && header.count <= LIMIT && fread(films,sizeof(Film),header.count,f) == header.count;
    fclose(f);
    if (!ok) return;
    for (u32 i = 0; i < header.count; ++i)
        if (!*films[i].ref || films[i].ref[sizeof(films[i].ref)-1]) return;
    count = header.count;
    // Store names, not row numbers: TSLRCM inserts rows into movies.2da.
    snprintf(history,sizeof(history),SD_ROOT "%08lx.seen",(unsigned long)logbookProfile());
    f = fopen(history,"rb");
    if (!f) return;
    char name[sizeof(films[0].ref)];
    while (fread(name,sizeof(name),1,f)) {
        if (name[sizeof(name)-1]) continue;
        Film *film = lookup(name);
        if (film) film->unlocked = 1;
    }
    fclose(f);
}

void galleryUnlock(const char *movie) {
    load();
    Film *film = lookup(movie);
    if (!film || film->unlocked) return;
    film->unlocked = 1;
    FILE *f = fopen(history,"ab");
    if (f) {
        fwrite(film->ref,sizeof(film->ref),1,f);
        fclose(f);
    }
}

static void filter(bool all) {
    reveal = all;
    selected = visible = 0;
    for (int i = 0; i < count; ++i)
        if (all || films[i].unlocked) order[visible++] = i;
    dirty = true;
}

void galleryOpen(void) {
    load();
    filter(false);
    failed = skip = false;
}

bool galleryInput(u32 down, touchPosition t) {
    if (movieActive()) {
        skip = down & (KEY_A|KEY_B|KEY_START|KEY_TOUCH);
        return false;
    }
    bool touch = down & KEY_TOUCH;
    dirty = true;
    if (failed || !count) {
        if (!(down & (KEY_A|KEY_B|KEY_TOUCH))) return false;
        failed = false;
        return !count;
    }
    bool footer = touch && t.py >= 200 && t.py < 227;
    if ((down & KEY_B) || (footer && t.px >= 225)) return true;
    if ((down & KEY_X) || (footer && t.px < 225)) {
        filter(!reveal);
        return false;
    }
    if (!visible) return false;
    if (down & (KEY_DUP|KEY_DDOWN)) selected = (selected + visible + (down & KEY_DUP ? -1 : 1)) % visible;
    int pages = (visible+PAGE-1)/PAGE;
    bool header = touch && t.py < 37;
    int step = (down & (KEY_L|KEY_DLEFT)) || (header && t.px < 80) ? -1 :
               (down & (KEY_R|KEY_DRIGHT)) || (header && t.px >= 240) ? 1 : 0;
    if (step) selected = (selected/PAGE+pages+step)%pages*PAGE;
    if (touch && t.px >= 15 && t.px < 305 && t.py >= 40 && t.py < 40+31*PAGE) {
        int row = (t.py-40)/31 + selected/PAGE*PAGE;
        if (row < visible && (t.py-40)%31 < 27) {
            selected = row;
            down |= KEY_A;
        }
    }
    if (down & KEY_A) {
        skip = false;
        failed = !movieStart(films[order[selected]].ref,storySound());
    }
    return false;
}

static const char *label(const Film *film) {
    if (film->title) {
        const char *text = worldText(film->title);
        if (*text) return text;
    }
    static const struct { const char *ref, *name; } extras[] = {
        {"leclogo","LucasArts"}, {"legal","Legal notices"}, {"obsidianent","Obsidian Entertainment"},
        {"aspyr","Aspyr"}, {"permov08","The Harbinger approaches"}, {"permov09","Docking at Peragus"},
        {"khomov06","Khoonda - alternate footage"}
    };
    for (unsigned i = 0; i < sizeof(extras)/sizeof(*extras); ++i)
        if (!strcmp(film->ref,extras[i].ref)) return extras[i].name;
    return film->ref;
}

bool galleryDraw(int transform) {
    if (movieActive()) {
        if (movieStep(transform,skip)) return true;
        dirty = true;
    }
    if (!dirty) return false;
    dirty = false;
    uiBegin(true);
    if (!count || failed) {
        uiCenter(160,28,"Movies",GOLD);
#ifdef BUNDLED_MEDIA
        uiParagraph(25,85,270,"Cannot read the installed movies. Reinstall the full CIA.",PALE);
#else
        uiParagraph(25,85,270,failed ? "Cannot play this movie. Check the movie files on the SD card." :
                    "Copy movies/gallery.idx to the Deckwalk movies folder on the SD card.",PALE);
#endif
        uiButton(28,200,264,"Back",true);
    } else {
        char page[40];
        snprintf(page,sizeof(page),"%s   %d / %d",languageText("Movies"),visible ? 1+selected/PAGE : 0,(visible+PAGE-1)/PAGE);
        uiCenter(160,15,page,GOLD);
        uiButton(15,9,55,"<",false);
        uiButton(250,9,55,">",false);
        int start = selected/PAGE*PAGE;
        for (int i = 0; i < PAGE && start+i < visible; ++i)
            uiButton(15,40+31*i,290,label(films+order[start+i]),start+i == selected);
        if (!visible) uiCenter(160,100,"No movies unlocked yet",DIM);
        uiButton(15,200,205,reveal ? "X: Hide spoilers" : "X: Show all (spoilers)",false);
        uiButton(225,200,80,"Back",false);
    }
    uiPresent();
    return false;
}
