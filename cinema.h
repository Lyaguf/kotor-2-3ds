#pragma once
#include "world.h"
#include "talks.h"

typedef struct {
    // When active, look from pos to focus with this up vector. FOV is vertical;
    // yaw, pitch (elevation), roll and FOV are in degrees.
    bool active;
    WorldPos pos, focus;
    WorldPoint up;
    float pitch, roll, fov;
    // Effects remain live outside dialogue. Use the PC colour transform OR
    // tint (a single-pass overlay approximation), then the fade. RGBA in [0,1].
    float modulation[3], saturation, tint[4], fade[4];
    int effect, post, scan, clairvoyance, forceSight, full, fury;
} CinemaFrame;

// CIN1 begins at the current position. File is borrowed until cinemaClose.
bool cinemaOpen(FILE *file, uint32_t length);
void cinemaClose(void);
void cinemaSight(bool (*sight)(WorldPos from, WorldPos to));
void cinemaReset(void);  // new game
void cinemaLoad(void);   // new area, before its scripts
void cinemaBegin(const TalkInfo *info);
void cinemaSeed(const char *dlgRef);
// Resolved participants, including OWNER and PC. Returns seconds remaining on
// the current animated shot; this is NOT an unconditional minimum line time.
float cinemaNode(const TalkNode *node, uint32_t speaker, uint32_t listener);
void cinemaChoices(const TalkNode *firstReply);
bool cinemaWaiting(void); // current node's camera/fade wait flags only
void cinemaEnd(void);
void cinemaCamera(int id);
void cinemaVideo(int effect); // -1 clears a script effect
void cinemaFade(bool out, float delay, float length, float r, float g, float b);
void cinemaHold(bool untilScript);
const CinemaFrame *cinemaTick(float dt); // seconds, also tick during choices
