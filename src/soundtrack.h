#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { SOUND_MUSIC = 1, SOUND_VOICE = 2, SOUND_EFFECTS = 4, SOUND_ALL = 7 };

// Owns one ndspInit reference on 3DS. Update once per frame, even in conversations.
bool soundtrackInit(void);
void soundtrackShutdown(void);
void soundtrackUpdate(void);
void soundtrackStop(unsigned mask);
#ifdef __3DS__
void soundtrackPause(bool paused);
#endif

// Select a two-letter voice pack. Missing packs and lines use English.
bool soundtrackLanguage(const char *code);
// Voice replaces the current line. Effects overlap voice and music. Returns ms or 0.
uint32_t soundtrackVoice(const char *ref);
// AlienRaceNode (or AlienRaceOwner), Emotion, zero-based variant.
uint32_t soundtrackAlien(int race, int emotion, unsigned variant);
uint32_t soundtrackPlay(const char *ref);

void soundtrackMusic(const char *ref);
void soundtrackTrack(int row); // ambientmusic.2da; -1 for silence
int soundtrackAreaTrack(const char *module, bool battle, bool night);
void soundtrackArea(const char *module, bool battle, bool night);
void soundtrackVolume(float volume);
void soundtrackDelay(uint32_t ms); // between background repeats, reset on module change

#ifndef __3DS__
// Host audio backends pull PCM from the same streams instead of the NDSP queue.
// Channels 4..9 (music, voice, four effects), signed interleaved samples, at most two samples per frame.
uint32_t soundtrackRead(unsigned channel, int16_t *pcm, uint32_t frames,
                        unsigned *rate, unsigned *channels);
#endif
