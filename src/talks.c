#include "talks.h"
#include <stdlib.h>
#include <string.h>

// The archive is little-endian. All wire tables use four-byte fields; references
// are table indices or byte offsets into this dialogue's NUL-terminated pool.
typedef struct {
    char magic[4];
    uint32_t entries, replies, starts, links, calls, animations, stunts, bytes;
    uint32_t end, abort, camera, vo_id, ambient;
    uint32_t delay_entry, delay_reply, type, computer, post, race, flags;
} Header;

typedef struct {
    uint32_t text, strref, speaker, listener, voice, sound, quest;
    int32_t stage, plot;
    float xp;
    int32_t id;
    uint32_t delay, voice_ms, wait;
    int32_t camera, angle, animation, effect;
    float height, target, fov;
    int32_t fade;
    float length, pause, color[3];
    int32_t emotion, facial, post, race;
    uint32_t flags, actions[2], first, count, anim_first, anim_count;
} Node;

typedef struct { uint32_t target, tests[2], flags; } Link;
typedef struct { uint32_t ref, arg; int32_t params[5]; } Call;
typedef struct { uint32_t participant, value; } Pair;
_Static_assert(sizeof(Header) == 84 && sizeof(Node) == 152 && sizeof(Link) == 16 &&
               sizeof(Call) == 28 && sizeof(Pair) == 8, "DLG wire layout");

struct Talk {
    TalkHooks hooks;
    void *ctx;
    TalkInfo info;
    Node *nodes;
    const Link *links;
    const Call *calls;
    const char *pool;
    TalkAnimation *animations;
    TalkStunt *stunts;
    TalkState state;
    TalkNode current, *choices;
    uint32_t choice_count, elapsed;
};

void talk_close(Talk *t) {
    if (!t) return;
    free(t->choices);
    free(t->animations);
    free(t->stunts);
    free(t->nodes);
    free(t);
}

static bool valid_links(const Talk *t, uint32_t first, uint32_t count, uint32_t limit) {
    for (uint32_t i = 0; i < count; ++i)
        if (t->links[first+i].target >= limit) return false;
    return true;
}

// Validate references once, including dormant and circular branches. Only one
// graph, plus the widest visible reply list, is kept; traversals never allocate.
static bool load(Talk *t, FILE *file, const Header *h, uint32_t length) {
    uint64_t count = (uint64_t)h->entries + h->replies;
    uint64_t bytes = count * sizeof(Node) + (uint64_t)h->links * sizeof(Link) +
                     (uint64_t)h->calls * sizeof(Call) + ((uint64_t)h->animations + h->stunts) * sizeof(Pair) + h->bytes;
    if (length != bytes || !h->bytes || !h->calls || h->starts > h->links) return false;
    t->nodes = malloc(length);
    if (!t->nodes || fread(t->nodes, 1, length, file) != length) return false;
    t->links = (const Link *)(t->nodes + count);
    t->calls = (const Call *)(t->links + h->links);
    const Pair *anims = (const Pair *)(t->calls + h->calls);
    const Pair *stunts = anims + h->animations;
    const char *pool = t->pool = (const char *)(stunts + h->stunts);
    if (pool[0] || pool[h->bytes-1] || h->end >= h->bytes || h->abort >= h->bytes ||
        h->camera >= h->bytes || h->vo_id >= h->bytes || h->ambient >= h->bytes) return false;
    for (uint32_t i = 0; i < h->calls; ++i)
        if (t->calls[i].ref >= h->bytes || t->calls[i].arg >= h->bytes) return false;
    for (uint32_t i = 0; i < h->links; ++i)
        if (t->links[i].tests[0] >= h->calls || t->links[i].tests[1] >= h->calls) return false;
    if (!valid_links(t, 0, h->starts, h->entries)) return false;
    uint32_t width = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const Node *n = &t->nodes[i];
        if (n->text >= h->bytes || n->speaker >= h->bytes || n->listener >= h->bytes ||
            n->voice >= h->bytes || n->sound >= h->bytes || n->quest >= h->bytes ||
            n->actions[0] >= h->calls || n->actions[1] >= h->calls ||
            n->first > h->links || n->count > h->links - n->first ||
            n->anim_first > h->animations || n->anim_count > h->animations - n->anim_first ||
            !valid_links(t, n->first, n->count, i < h->entries ? h->replies : h->entries)) return false;
        if (i < h->entries && width < n->count) width = n->count;
    }
    if (width && !(t->choices = calloc(width, sizeof(*t->choices)))) return false;
    if (h->animations && !(t->animations = calloc(h->animations, sizeof(*t->animations)))) return false;
    if (h->stunts && !(t->stunts = calloc(h->stunts, sizeof(*t->stunts)))) return false;
    for (uint32_t i = 0; i < h->animations; ++i) {
        if (anims[i].participant >= h->bytes) return false;
        t->animations[i] = (TalkAnimation){pool + anims[i].participant, (int32_t)anims[i].value};
    }
    for (uint32_t i = 0; i < h->stunts; ++i) {
        if (stunts[i].participant >= h->bytes || stunts[i].value >= h->bytes) return false;
        t->stunts[i] = (TalkStunt){pool + stunts[i].participant, pool + stunts[i].value};
    }
    t->info = (TalkInfo){
        .entry_count = h->entries, .reply_count = h->replies, .start_count = h->starts,
        .end_script = pool + h->end, .abort_script = pool + h->abort,
        .camera_model = pool + h->camera, .vo_id = pool + h->vo_id, .ambient_track = pool + h->ambient,
        .delay_entry = h->delay_entry, .delay_reply = h->delay_reply,
        .conversation_type = h->type, .computer_type = h->computer,
        .post_process = (int32_t)h->post, .alien_race = (int32_t)h->race,
        .skippable = h->flags & 1, .animated_cut = h->flags & 2, .unequip_items = h->flags & 4,
        .unequip_hands = h->flags & 8, .old_hit_check = h->flags & 16, .record_no_vo = h->flags & 32,
        .stunt_count = h->stunts, .stunts = t->stunts
    };
    return true;
}

Talk *talk_open(FILE *file, uint32_t length, TalkHooks hooks, void *ctx) {
    Header h;
    if (!file || length < sizeof(h) || fread(&h, 1, sizeof(h), file) != sizeof(h) ||
        memcmp(h.magic, "DLG1", 4)) return NULL;
    Talk *t = calloc(1, sizeof(*t));
    if (!t) return NULL;
    if (!load(t, file, &h, length - sizeof(h))) {
        talk_close(t);
        return NULL;
    }
    t->hooks = hooks;
    t->ctx = ctx;
    return t;
}

const TalkInfo *talk_info(const Talk *t) { return &t->info; }
TalkState talk_state(const Talk *t) { return t->state; }
uint32_t talk_count(const Talk *t) { return t->choice_count; }
uint32_t talk_elapsed_ms(const Talk *t) { return t->elapsed; }

const TalkNode *talk_current(const Talk *t) {
    return t->state == TALK_PLAYING || t->state == TALK_CHOICES ? &t->current : NULL;
}

const TalkNode *talk_choice(const Talk *t, uint32_t choice) {
    return choice < t->choice_count ? &t->choices[choice] : NULL;
}

static uint32_t millis(uint64_t ms) { return ms > UINT32_MAX ? UINT32_MAX : (uint32_t)ms; }

static uint32_t duration(const Talk *t, const TalkNode *n, uint32_t voice_ms) {
    if (n->delay != UINT32_MAX) return millis((uint64_t)n->delay * 1000);
    uint64_t ms = voice_ms;
    // Untimed subtitles without a clip still need reading time; selected player
    // choices have already been read, unlike voiced or explicitly delayed replies.
    if (!ms && *n->text && (!n->reply || *n->voice || *n->sound))
        ms = 800 + (uint64_t)strlen(n->text) * 60;
    if (!ms && (*n->voice || *n->sound)) ms = 2000;
    return millis(ms + (uint64_t)(n->reply ? t->info.delay_reply : t->info.delay_entry) * 1000);
}

void talk_voice_ms(Talk *t, uint32_t duration_ms) {
    if (t->state == TALK_PLAYING && duration_ms)
        t->current.duration_ms = duration(t, &t->current, duration_ms);
}

static const Node *source(const Talk *t, bool reply, uint32_t index) {
    return &t->nodes[(reply ? t->info.entry_count : 0) + index];
}

bool talk_node(const Talk *t, bool reply, uint32_t index, TalkNode *out) {
    if (index >= (reply ? t->info.reply_count : t->info.entry_count)) return false;
    const Node *n = source(t, reply, index);
    *out = (TalkNode){
        .index = index, .reply = reply, .strref = n->strref, .node_id = n->id,
        .text = t->pool + n->text, .speaker = t->pool + n->speaker, .listener = t->pool + n->listener,
        .voice = t->pool + n->voice, .sound = t->pool + n->sound, .quest = t->pool + n->quest,
        .quest_stage = n->stage, .plot_index = n->plot, .plot_xp_percentage = n->xp,
        .delay = n->delay, .wait_flags = n->wait, .unskippable = n->flags & 1,
        .camera_id = n->camera, .camera_angle = n->angle, .camera_anim = n->animation,
        .camera_effect = n->effect, .camera_height = n->height, .target_height = n->target,
        .camera_fov = n->fov, .fade_type = n->fade, .fade_length = n->length, .fade_delay = n->pause,
        .fade_color = {n->color[0], n->color[1], n->color[2]}, .emotion = n->emotion,
        .facial_anim = n->facial, .post_process = n->post, .alien_race = n->race,
        .sound_exists = n->flags & 2, .record_vo = n->flags & 4, .record_no_vo_override = n->flags & 24,
        .animation_count = n->anim_count, .animations = n->anim_count ? t->animations + n->anim_first : NULL
    };
    out->duration_ms = duration(t, out, n->voice_ms);
    return true;
}

static bool script(Talk *t, uint32_t id, bool condition) {
    const Call *c = &t->calls[id];
    return t->hooks.script(t->ctx, t->pool + c->ref, c->params, t->pool + c->arg, condition);
}

static bool enabled(Talk *t, const Link *link) {
    const bool either = link->flags & 4;
    bool result = true;
    for (unsigned i = 0; i < 2; ++i) {
        if (!link->tests[i]) continue;
        if (!t->hooks.script) {
            t->state = TALK_ERROR;
            return false;
        }
        result = script(t, link->tests[i], true) != !!(link->flags & (1u << i));
        if (result == either) break; // true OR ..., false AND ...
    }
    return result;
}

static TalkState finish(Talk *t, bool aborting) {
    t->state = aborting ? TALK_ABORTED : TALK_DONE;
    t->choice_count = 0;
    const char *ref = aborting ? t->info.abort_script : t->info.end_script;
    if (*ref) {
        if (!t->hooks.script) return t->state = TALK_ERROR;
        t->hooks.script(t->ctx, ref, (const int32_t[5]){0}, "", false);
    }
    return t->state;
}

TalkState talk_abort(Talk *t) {
    return talk_current(t) ? finish(t, true) : t->state;
}

static TalkState enter(Talk *t, bool reply, uint32_t index) {
    const Node *n = source(t, reply, index);
    if ((n->actions[0] || n->actions[1]) && !t->hooks.script) return t->state = TALK_ERROR;
    t->state = TALK_PLAYING;
    t->choice_count = t->elapsed = 0;
    talk_node(t, reply, index, &t->current);
    if (t->hooks.node) t->hooks.node(t->ctx, &t->current);
    if (*t->current.quest && t->hooks.journal)
        t->hooks.journal(t->ctx, t->current.quest, t->current.quest_stage);
    for (unsigned i = 0; i < 2; ++i)
        if (n->actions[i]) script(t, n->actions[i], false);
    return t->state;
}

// StartingList and a reply's EntriesList both select the first passing link.
static TalkState next_entry(Talk *t, uint32_t first, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) {
        const Link *link = &t->links[first+i];
        if (count > 1 && t->hooks.present) {
            const char *speaker = t->pool + t->nodes[link->target].speaker;
            if (*speaker && !t->hooks.present(t->ctx, speaker)) continue;
        }
        if (enabled(t, link)) return enter(t, false, link->target);
        if (t->state == TALK_ERROR) return TALK_ERROR;
    }
    // No passing start means there was never a conversation to end.
    if (t->state == TALK_READY) return t->state = TALK_DONE;
    return finish(t, false);
}

TalkState talk_begin(Talk *t) {
    return t->state == TALK_READY ? next_entry(t, 0, t->info.start_count) : t->state;
}

static bool pending(Talk *t) {
    // The lower screen replaces the line with the reply list. Keep it until
    // Continue, even on the last line or when the voice ends. Scripted camera
    // sequences and silent transitions must still run on the authored clock.
    const TalkNode *n = &t->current;
    if (!n->reply && *n->text && t->info.skippable && !n->unskippable &&
        !t->info.animated_cut && !*t->info.camera_model) return true;
    return t->elapsed < t->current.duration_ms ||
           (t->current.wait_flags && t->hooks.waiting && t->hooks.waiting(t->ctx, &t->current));
}

static TalkState leave_reply(Talk *t) {
    const Node *n = source(t, true, t->current.index);
    return next_entry(t, n->first, n->count);
}

TalkState talk_choose(Talk *t, uint32_t choice) {
    if (t->state != TALK_CHOICES || choice >= t->choice_count) return t->state;
    enter(t, true, t->choices[choice].index);
    return t->state == TALK_PLAYING && !pending(t) ? leave_reply(t) : t->state;
}

TalkState talk_tick(Talk *t, uint32_t elapsed_ms, bool skip) {
    if (t->state != TALK_PLAYING) return t->state;
    t->elapsed = millis((uint64_t)t->elapsed + elapsed_ms);
    if (!(skip && t->info.skippable && !t->current.unskippable) && pending(t)) return t->state;
    if (t->current.reply) return leave_reply(t);

    const Node *n = source(t, false, t->current.index);
    uint32_t count = 0;
    for (uint32_t i = 0; i < n->count; ++i) {
        const Link *link = &t->links[n->first+i];
        if (enabled(t, link)) talk_node(t, true, link->target, &t->choices[count++]);
        if (t->state == TALK_ERROR) return TALK_ERROR;
    }
    if (!count) return finish(t, false);
    t->choice_count = count;
    t->state = TALK_CHOICES;
    // Only a sole silent reply is implicit. Preserve all options of mixed lists.
    // Even zero-delay cycles yield after one transition to the next entry.
    if (count == 1 && !*t->choices[0].text) return talk_choose(t, 0);
    return t->state;
}
