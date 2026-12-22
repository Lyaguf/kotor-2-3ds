#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef struct Talk Talk;
typedef enum { TALK_READY, TALK_PLAYING, TALK_CHOICES, TALK_DONE, TALK_ABORTED, TALK_ERROR } TalkState;

typedef struct {
    const char *participant, *model;
} TalkStunt;

typedef struct {
    const char *participant;
    int32_t animation;
} TalkAnimation;

typedef struct {
    uint32_t entry_count, reply_count, start_count;
    const char *end_script, *abort_script, *camera_model, *vo_id, *ambient_track;
    uint32_t delay_entry, delay_reply, conversation_type, computer_type;
    int32_t post_process, alien_race;
    bool skippable, animated_cut, unequip_items, unequip_hands, old_hit_check, record_no_vo;
    uint32_t stunt_count;
    const TalkStunt *stunts;
} TalkInfo;

typedef struct {
    // Index is relative to EntryList or ReplyList, not the editor's node_id.
    uint32_t index, strref;
    int32_t node_id;
    bool reply, unskippable;
    const char *text, *speaker, *listener, *voice, *sound;
    const char *quest;
    int32_t quest_stage, plot_index;
    float plot_xp_percentage;
    // Delay in seconds (UINT32_MAX = automatic); duration includes any default delay.
    uint32_t delay, duration_ms, wait_flags;
    int32_t camera_id, camera_angle, camera_anim, camera_effect;
    float camera_height, target_height, camera_fov;
    int32_t fade_type;
    float fade_length, fade_delay, fade_color[3];
    int32_t emotion, facial_anim, post_process, alien_race;
    bool sound_exists, record_vo, record_no_vo_override;
    uint32_t animation_count;
    const TalkAnimation *animations;
} TalkNode;

typedef struct {
    // A condition's return value is tested before negation. Action results are ignored.
    bool (*script)(void *ctx, const char *ref, const int32_t params[5], const char *str, bool condition);
    // Fires once per entered node, including silent transition replies. Do not reenter
    // the navigator from a hook; queue changes of scene or conversation until return.
    void (*node)(void *ctx, const TalkNode *node);
    void (*journal)(void *ctx, const char *quest, int32_t stage);
    // For nonzero WaitFlags: return true while the associated scene action is pending.
    bool (*waiting)(void *ctx, const TalkNode *node);
    // Alternative entries can be selected solely by who is on stage.
    bool (*present)(void *ctx, const char *speaker);
} TalkHooks;

// Reads one complete graph from the current file position. No file ownership taken.
Talk *talk_open(FILE *file, uint32_t length, TalkHooks hooks, void *ctx);
void talk_close(Talk *talk);
const TalkInfo *talk_info(const Talk *talk);
TalkState talk_state(const Talk *talk);
TalkState talk_begin(Talk *talk);
TalkState talk_tick(Talk *talk, uint32_t elapsed_ms, bool skip);
TalkState talk_choose(Talk *talk, uint32_t choice);
TalkState talk_abort(Talk *talk);

// Current/choice views last until navigation; strings and animations until close.
const TalkNode *talk_current(const Talk *talk);
uint32_t talk_count(const Talk *talk);
const TalkNode *talk_choice(const Talk *talk, uint32_t choice);
uint32_t talk_elapsed_ms(const Talk *talk);
// Supply actual clip length for an automatic line, e.g. from the node hook.
void talk_voice_ms(Talk *talk, uint32_t duration_ms);
// Inspect any source node, even an unreachable one, without executing its scripts.
bool talk_node(const Talk *talk, bool reply, uint32_t index, TalkNode *out);
