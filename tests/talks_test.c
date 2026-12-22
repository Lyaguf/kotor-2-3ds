#include "talks.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

#define IS(a, b) (strcmp((a), (b)) == 0)

typedef struct {
    bool xbox, dancer, waiting, male, local[64];
    unsigned spikes, door, terminal, actions, entries, replies, journal;
    int32_t stage;
    const char *quest, *last_action, *last_arg;
} World;

// Model the small set of plot predicates used by the paths below. The script
// hooks receive PC parameter slots, not precomputed choices from the exporter.
static bool script(void *ctx, const char *name, const int32_t p[5], const char *arg, bool condition) {
    World *w = ctx;
    if (condition) {
        if (IS(name, "c_isxbox")) return w->xbox;
        if (IS(name, "c_ismale")) return w->male;
        if (IS(name, "c_local_set")) {
            assert(p[0] >= 0 && p[0] < 64);
            return w->local[p[0]];
        }
        if (IS(name, "c_global_set")) {
            assert(IS(arg, "303NAR_Dancer"));
            return w->dancer;
        }
        if (IS(name, "c_is_equipped")) return false;
        if (IS(name, "c_token_setup")) return p[0] == 1 && p[1] == 1 && p[3] == 30;
        if (IS(name, "c_parts_spikes")) return p[0] == 1 && w->spikes >= (unsigned)p[1];
        fprintf(stderr, "Unexpected condition: %s\n", name);
        abort();
    }
    ++w->actions;
    w->last_action = name;
    w->last_arg = arg;
    if (IS(name, "a_local_set")) {
        assert(p[0] >= 0 && p[0] < 64);
        w->local[p[0]] = true;
    } else if (IS(name, "a_parts_spikes")) {
        assert(p[0] == 1 && p[1] == 1 && w->spikes > 0);
        --w->spikes;
    } else if (IS(name, "a_door001ebo")) {
        assert(w->local[41]);
        ++w->door;
    } else if (IS(name, "a_waypoints")) {
        assert(!*arg && !p[0] && !p[1] && !p[2] && !p[3] && !p[4]);
        ++w->terminal;
    }
    return false; // Action return values must not suppress the next action.
}

static void node(void *ctx, const TalkNode *n) {
    World *w = ctx;
    if (n->reply) ++w->replies;
    else ++w->entries;
}

static void journal(void *ctx, const char *quest, int32_t stage) {
    World *w = ctx;
    ++w->journal;
    w->quest = quest;
    w->stage = stage;
}

static bool waiting(void *ctx, const TalkNode *n) {
    assert(n->wait_flags);
    return ((World *)ctx)->waiting;
}

static const TalkHooks hooks = {script, node, journal, waiting, NULL};

static const TalkNode *entry(Talk *t, uint32_t index) {
    const TalkNode *n = talk_current(t);
    assert(n && !n->reply && n->index == index);
    return n;
}

static void console(Talk *t, World *w, unsigned variant) {
    w->xbox = variant != 1;
    w->spikes = w->xbox;
    if (variant == 2) w->local[40] = w->local[41] = true;
    assert(talk_begin(t) == TALK_PLAYING);
    if (variant == 2) {
        entry(t, 1);
        assert(talk_tick(t, 30000, false) == TALK_PLAYING);
        assert(talk_tick(t, 0, true) == TALK_CHOICES);
        assert(talk_count(t) == 1 && talk_choice(t, 0)->index == 1);
        assert(talk_choose(t, 0) == TALK_DONE && !w->door);
        return;
    }
    entry(t, w->xbox ? 3 : 2);
    assert(talk_tick(t, 0, true) == TALK_PLAYING);
    entry(t, w->xbox ? 5 : 4);
    assert(w->replies == 1 && w->entries == 2);
    assert(talk_tick(t, 16, false) == TALK_PLAYING);
    assert(talk_tick(t, 0, true) == TALK_CHOICES && talk_count(t) == 2);
    assert(talk_choice(t, 0)->index == 2 && talk_choice(t, 1)->index == 1);
    assert(!talk_choice(t, 2) && talk_choose(t, 2) == TALK_CHOICES);
    assert(talk_choose(t, 0) == TALK_PLAYING);
    entry(t, w->xbox ? 7 : 6);
    assert(!w->spikes && w->local[40] == w->xbox);
    assert(talk_tick(t, 30000, false) == TALK_PLAYING);
    assert(talk_tick(t, 0, true) == TALK_CHOICES);
    if (w->xbox) {
        assert(talk_count(t) == 2 && talk_choice(t, 0)->index == 3);
        assert(talk_choose(t, 0) == TALK_PLAYING);
        assert(entry(t, 8)->camera_id == 1 && w->door == 1 && w->local[50]);
        assert(talk_tick(t, 20000, false) == TALK_PLAYING);
        assert(entry(t, 8)->text[0] && w->door == 1);
        assert(talk_tick(t, 0, true) == TALK_CHOICES);
    }
    assert(talk_count(t) == 1 && talk_choice(t, 0)->index == 1);
    assert(talk_choose(t, 0) == TALK_DONE && !talk_current(t));
}

static void intro(Talk *t, World *w, unsigned variant) {
    w->male = variant == 1;
    w->waiting = true;
    assert(IS(talk_info(t)->camera_model, "001ebocam"));
    assert(talk_begin(t) == TALK_PLAYING);
    assert(entry(t, 3)->wait_flags == 1 && w->local[40] && IS(w->last_arg, "tr_journal"));
    talk_tick(t, 1000, false);
    entry(t, 3);
    w->waiting = false;
    talk_tick(t, 0, false);
    const TalkNode *n = entry(t, 10);
    assert(n->camera_id == 6 && n->fade_type == 4 && n->duration_ms == 4000);
    talk_tick(t, 3999, true);
    assert(entry(t, 10)->unskippable && talk_elapsed_ms(t) == 3999);
    talk_tick(t, 1, false);
    assert(IS(entry(t, 11)->voice, "001intro010"));
    talk_voice_ms(t, 2400);
    talk_tick(t, 2399, false);
    assert(entry(t, 11)->duration_ms == 2400);
    talk_tick(t, 1, false);
    entry(t, 12);
    talk_tick(t, UINT32_MAX, false);
    entry(t, w->male ? 22 : 13);
    const uint32_t path[] = {14, 15, 16, 21};
    for (unsigned i = 0; i < 4; ++i) {
        talk_tick(t, UINT32_MAX, false);
        entry(t, path[i]);
    }
    assert(talk_tick(t, UINT32_MAX, false) == TALK_CHOICES);
    assert(talk_count(t) == 2 && talk_choice(t, 0)->index == 22 && talk_choice(t, 1)->index == 21);
    assert(talk_choose(t, variant) == TALK_DONE);
    assert(IS(w->last_action, variant ? "a_stop_sound" : "a_controls"));
    if (variant) assert(IS(w->last_arg, "T3sounds"));
    assert(w->entries == 9 && w->replies == 9);
}

static void exercise(const char *key, Talk *t, World *w, unsigned variant) {
    if (IS(key, "001ebo/comcon")) console(t, w, variant);
    if (IS(key, "001ebo/intro")) intro(t, w, variant);
    if (IS(key, "001ebo/sens_drd")) {
        w->xbox = true;
        assert(talk_begin(t) == TALK_PLAYING);
        entry(t, 2);
        if (variant) assert(talk_abort(t) == TALK_ABORTED && !w->replies);
        else {
            assert(talk_tick(t, UINT32_MAX, false) == TALK_PLAYING);
            assert(entry(t, 2)->text[0] && !w->replies && !w->terminal);
            assert(talk_tick(t, 0, true) == TALK_DONE && w->replies == 1);
        }
        talk_abort(t);
        talk_tick(t, UINT32_MAX, true);
        assert(w->terminal == 1 && IS(w->last_action, "a_waypoints"));
    }
    if (IS(key, "103per/103atton")) {
        assert(talk_begin(t) == TALK_PLAYING && talk_abort(t) == TALK_ABORTED);
        assert(w->actions == 0); // EndConversation must not run on abort.
    }
    if (IS(key, "303nar/voggathg")) {
        w->dancer = variant == 1;
        w->local[31] = variant == 2;
        assert(talk_begin(t) == TALK_PLAYING);
        entry(t, variant ? 9 : 0);
    }
    if (IS(key, "103per/102exit")) {
        assert(talk_begin(t) == TALK_PLAYING && IS(entry(t, 0)->listener, "InvisExit"));
        assert(w->journal == 1 && IS(w->quest, "RecoverEbonHawk") && w->stage == 10);
        assert(IS(w->last_action, "a_102exitrun"));
    }
    if (IS(key, "001ebo/3cfd_int")) {
        w->xbox = true;
        assert(talk_begin(t) == TALK_PLAYING);
        const TalkNode *n = entry(t, 1);
        assert(n->animation_count && IS(n->animations[0].participant, "OWNER"));
        assert(n->animations[0].animation == 10137);
        talk_voice_ms(t, 2400);
        assert(talk_tick(t, 30000, false) == TALK_PLAYING);
        assert(entry(t, 1)->duration_ms == 2400 && !w->replies);
    }
}

typedef struct { char key[40]; uint32_t length, entries, replies, starts, hash; } Frame;

static void inspect(Talk *t, const Frame *f) {
    const TalkInfo *info = talk_info(t);
    assert(info->entry_count == f->entries && info->reply_count == f->replies && info->start_count == f->starts);
    uint32_t hash = 0;
    for (unsigned r = 0; r < 2; ++r) {
        uint32_t count = r ? f->replies : f->entries;
        TalkNode n;
        for (uint32_t j = 0; j < count; ++j) {
            assert(talk_node(t, r, j, &n) && n.reply == (bool)r && n.index == j);
            hash = hash * 31 + n.strref;
            hash = hash * 31 + (uint32_t)strlen(n.text);
            hash = hash * 31 + (uint32_t)n.camera_id;
            hash = hash * 31 + n.animation_count;
        }
        assert(!talk_node(t, r, count, &n));
    }
    assert(hash == f->hash);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    FILE *file = fopen(argv[1], "rb");
    assert(file);
    unsigned graphs = 0, nodes = 0, scenarios = 0;
    Frame f;
    while (fread(&f, sizeof(f), 1, file) == 1) {
        long start = ftell(file);
        const char *keys[] = {"001ebo/comcon", "001ebo/intro", "001ebo/sens_drd", "303nar/voggathg",
                              "103per/102exit", "001ebo/3cfd_int", "103per/103atton"};
        const unsigned variants[] = {3, 2, 2, 3, 1, 1, 1};
        unsigned cases = 1;
        for (unsigned i = 0; i < sizeof(keys)/sizeof(*keys); ++i) {
            if (IS(f.key, keys[i])) {
                cases = variants[i];
                scenarios += cases;
            }
        }
        for (unsigned i = 0; i < cases; ++i) {
            if (i) assert(!fseek(file, start, SEEK_SET));
            World w = {0};
            Talk *t = talk_open(file, f.length, hooks, &w);
            assert(t && ftell(file) == start + (long)f.length);
            if (!i) inspect(t, &f);
            exercise(f.key, t, &w, i);
            talk_close(t);
        }
        ++graphs;
        nodes += f.entries + f.replies;
    }
    assert(feof(file) && !ferror(file) && scenarios == 13);
    rewind(file);
    assert(fread(&f, sizeof(f), 1, file) == 1);
    assert(!talk_open(file, f.length-1, hooks, NULL));
    fclose(file);
    printf("%u dialogues, %u nodes, %u branch scenarios passed\n", graphs, nodes, scenarios);
    return 0;
}
