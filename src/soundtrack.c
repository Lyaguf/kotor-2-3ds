#include "soundtrack.h"
#include "media.h"
#ifdef BUNDLED_MEDIA
#include <opus/opus.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __3DS__
#include <3ds.h>
#endif

#ifndef SOUNDTRACK_ROOT
#define SOUNDTRACK_ROOT SD_ROOT "audio"
#endif

// SD voice packs use DWA2 (IMA ADPCM). The private DWA3 bank keeps effects
// in that format but stores voices and music as fixed-size Opus packets.
#ifdef BUNDLED_MEDIA
#define MUSIC_RATE 48000
#define ENGLISH_MAGIC "DWA3"
#else
#define MUSIC_RATE 32000
#define ENGLISH_MAGIC "DWA2"
#endif
enum { VOICE, EFFECT, MUSIC, KINDS, SHARD_BYTES = 512 << 20 };
enum { SCORE, LINE, FX1, SLOTS = FX1 + 4, FIRST_CHANNEL = 4, BUFFERS = 3, FRAMES = 4096 };
typedef struct { char magic[4]; uint32_t count[KINDS], areas, tracks, races, emotions, cues, sounds; } Header;
typedef struct { char ref[20]; uint32_t part, offset, frames; } Clip;
typedef struct { char module[12]; uint32_t day, night, battle, delay, first, count; } Area;
typedef struct { char ref[20]; uint32_t first, count, next; } Cue;
typedef struct { char ref[20]; } Sample;
typedef struct { char ref[20], stinger[20]; } Track;
typedef struct { char prefix[16]; } Alien;
typedef struct {
    Header h;
    Clip *clips[KINDS];
    Area *areas;
    Track *tracks;
    Alien *aliens;
    Cue *cues;
    Sample *sounds;
    char language[3];
} Bank;
typedef struct {
    FILE *file;
    Clip clip;
    uint32_t left, silence, delay;
    unsigned rate, channels;
    int16_t predictor[2];
    uint8_t step[2], low[2];
    bool loop, startedEffect;
#ifdef BUNDLED_MEDIA
    OpusDecoder *decoder;
    unsigned packetBytes, position;
    int16_t decoded[2 * (MUSIC_RATE / 50)];
#endif
#ifdef __3DS__
    ndspWaveBuf wave[BUFFERS];
    unsigned head;
#endif
} Stream;

static Bank english, alternate;
static Stream streams[SLOTS];
static const Area *currentArea;
static const Track *currentTrack;
static unsigned nextEffect;
static float volume;
static uint32_t delayMs;
#ifdef __3DS__
static int16_t *samples;
#endif

static void release(Bank *bank) {
    free(bank->clips[0]);
    *bank = (Bank){0};
}

static const char *audioRoot(const Bank *bank) {
#ifdef BUNDLED_MEDIA
    if (bank == &english) return MEDIA_ROOT "audio";
#else
    (void)bank;
#endif
    return SOUNDTRACK_ROOT;
}

static uint64_t clipBytes(const Bank *bank, unsigned kind, uint32_t frames) {
#ifdef BUNDLED_MEDIA
    if (bank == &english && kind != EFFECT) {
        unsigned rate = kind == MUSIC ? MUSIC_RATE : 24000;
        unsigned packet = rate / 50, skip = rate * 13 / 2000;
        return ((uint64_t)frames + skip + packet - 1) / packet * (kind == MUSIC ? 200 : 60);
    }
#else
    (void)bank;
#endif
    return (2ULL + frames / 2) * (kind == MUSIC ? 2 : 1);
}

static bool load(Bank *bank, const char *code, bool voicesOnly) {
    char path[sizeof(SOUNDTRACK_ROOT MEDIA_ROOT "audio/en.idx")];
    snprintf(path, sizeof(path), "%s/%s.idx", audioRoot(bank), code);
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    Header *h = &bank->h;
    bool ok = false;
    if (!fread(h, sizeof(*h), 1, file) || memcmp(h->magic, voicesOnly ? "DWA2" : ENGLISH_MAGIC, 4) ||
        !h->count[VOICE] || h->count[VOICE] > 65536 || h->count[EFFECT] > 65536 ||
        h->count[MUSIC] > 65536 || h->areas > 4096 || h->tracks > 4096 ||
        h->races > 256 || h->emotions > 256 || h->cues > 16384 || h->sounds > 65536 ||
        (voicesOnly && (h->count[EFFECT] || h->count[MUSIC] || h->areas || h->tracks ||
                        h->races || h->emotions || h->cues || h->sounds))) goto done;
    size_t count = h->count[VOICE] + h->count[EFFECT] + h->count[MUSIC];
    size_t bytes = count*sizeof(Clip) + h->areas*sizeof(Area) + h->tracks*sizeof(Track)
                   + h->races*h->emotions*sizeof(Alien) + h->cues*sizeof(Cue) + h->sounds*sizeof(Sample);
    Clip *clips = bank->clips[0] = malloc(bytes);
    if (!clips || !fread(clips, bytes, 1, file)) goto done;
    for (unsigned kind = 0; kind < KINDS; ++kind) {
        bank->clips[kind] = clips;
        for (uint32_t i = 0; i < h->count[kind]; ++i) {
            Clip *c = clips + i;
            if (!c->ref[0] || c->ref[19] || (i && strcmp(c[-1].ref, c->ref) >= 0) ||
                !c->frames || c->offset > SHARD_BYTES || c->part > 999 ||
                clipBytes(bank, kind, c->frames) > SHARD_BYTES - c->offset) goto done;
        }
        clips += h->count[kind];
    }
    bank->areas = (Area *)clips;
    bank->tracks = (Track *)(bank->areas + h->areas);
    bank->aliens = (Alien *)(bank->tracks + h->tracks);
    bank->cues = (Cue *)(bank->aliens + h->races*h->emotions);
    bank->sounds = (Sample *)(bank->cues + h->cues);
    for (uint32_t i = 0; i < h->sounds; ++i)
        if (bank->sounds[i].ref[19]) goto done;
    for (uint32_t i = 0; i < h->cues; ++i) {
        Cue *c = bank->cues + i;
        if (c->ref[19] || !c->count || c->first > h->sounds || c->count > h->sounds - c->first ||
            (c->next != UINT32_MAX && c->next >= c->count)) goto done;
    }
    for (uint32_t i = 0; i < h->races*h->emotions; ++i)
        if (bank->aliens[i].prefix[15]) goto done;
    for (uint32_t i = 0; i < h->areas; ++i) {
        Area *a = bank->areas + i;
        if (!a->module[0] || a->module[11] || (i && strcmp(a[-1].module, a->module) >= 0) ||
            a->first > h->cues || a->count > h->cues - a->first) goto done;
    }
    for (uint32_t i = 0; i < h->tracks; ++i)
        if (bank->tracks[i].ref[19] || bank->tracks[i].stinger[19]) goto done;
    memcpy(bank->language, code, 3);
    ok = true;
done:
    fclose(file);
    if (!ok) release(bank);
    return ok;
}

// Clip, Cue and Area start with their exact lower-case key.
static int compare(const void *key, const void *record) {
    return strcmp(key, record);
}

static void *lookup(const char *ref, const void *table, size_t count, size_t stride) {
    if (!count || !ref || !*ref) return NULL;
    char key[20];
    for (size_t i = 0; ; ++i) {
        if (i == sizeof(key)) return NULL;
        char c = ref[i];
        key[i] = c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
        if (!c) break;
    }
    return bsearch(key, table, count, stride, compare);
}

static const Clip *find(const Bank *bank, unsigned kind, const char *ref) {
    return lookup(ref, bank->clips[kind], bank->h.count[kind], sizeof(Clip));
}

static void closeFile(Stream *s) {
    if (s->file) fclose(s->file);
#ifdef BUNDLED_MEDIA
    if (s->decoder) opus_decoder_destroy(s->decoder);
    s->decoder = NULL;
#endif
    s->file = NULL;
}

static void stop(unsigned slot) {
    Stream *s = &streams[slot];
#ifdef __3DS__
    if (samples && s->rate) ndspChnWaveBufClear(FIRST_CHANNEL + slot);
#endif
    closeFile(s);
    *s = (Stream){0};
}

void soundtrackStop(unsigned mask) {
    if (mask & SOUND_MUSIC) {
        currentTrack = NULL;
        stop(SCORE);
    }
    if (mask & SOUND_VOICE) stop(LINE);
    if (mask & SOUND_EFFECTS) {
        for (unsigned i = FX1; i < SLOTS; ++i) stop(i);
        nextEffect = FX1;
    }
}

bool soundtrackInit(void) {
    if (english.clips[0]) return true;
    if (!load(&english, "en", false)) return false;
#ifdef __3DS__
    if (R_FAILED(ndspInit())) {
        release(&english);
        return false;
    }
    samples = linearAlloc(SLOTS * BUFFERS * FRAMES * 2 * sizeof(*samples));
    if (!samples) {
        ndspExit();
        release(&english);
        return false;
    }
    for (unsigned i = 0; i < SLOTS; ++i) ndspChnReset(FIRST_CHANNEL + i);
#endif
    nextEffect = FX1;
    volume = 1.f;
    return true;
}

void soundtrackShutdown(void) {
    soundtrackStop(SOUND_ALL);
    currentArea = NULL;
    delayMs = 0;
    release(&alternate);
    release(&english);
#ifdef __3DS__
    if (samples) {
        linearFree(samples);
        samples = NULL;
        ndspExit();
    }
#endif
}

bool soundtrackLanguage(const char *code) {
    if (!english.clips[0]) return false;
    if (code && !strcmp(code, alternate.language) && alternate.clips[0]) return true;
    release(&alternate);
    if (!code || !strcmp(code, "en")) return true;
    return code[0] >= 'a' && code[0] <= 'z' && code[1] >= 'a' && code[1] <= 'z' &&
           !code[2] && load(&alternate, code, true);
}

static inline int16_t expand(Stream *s, unsigned ch, unsigned code) {
    static const uint16_t steps[] = {
        7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,
        50,55,60,66,73,80,88,97,107,118,130,143,157,173,190,209,230,253,279,
        307,337,371,408,449,494,544,598,658,724,796,876,963,1060,1166,1282,
        1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,
        4871,5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,15289,
        16818,18500,20350,22385,24623,27086,29794,32767
    };
    static const int8_t adjust[] = {-1,-1,-1,-1,2,4,6,8};
    int index = s->step[ch], step = steps[index];
    int delta = (step >> 3) + ((code & 4) ? step : 0) +
                ((code & 2) ? step >> 1 : 0) + ((code & 1) ? step >> 2 : 0);
    int sample = s->predictor[ch] + ((code & 8) ? -delta : delta);
    index += adjust[code & 7];
    s->step[ch] = index < 0 ? 0 : index > 88 ? 88 : index;
    return s->predictor[ch] = sample < -32768 ? -32768 : sample > 32767 ? 32767 : sample;
}

#ifdef BUNDLED_MEDIA
static unsigned decodeOpus(Stream *s, int16_t *pcm, unsigned frames) {
    unsigned packet = s->rate / 50, done = 0;
    while (done < frames) {
        if (s->position == packet) {
            uint8_t bytes[200];
            if (!fread(bytes, s->packetBytes, 1, s->file) ||
                opus_decode(s->decoder, bytes, s->packetBytes, s->decoded, packet, 0) != (int)packet)
                break;
            // Each clip starts a fresh encoder. Drop its lookahead only once.
            s->position = !done && s->left == s->clip.frames ? s->rate * 13 / 2000 : 0;
        }
        unsigned n = packet - s->position;
        if (n > frames - done) n = frames - done;
        memcpy(pcm + done * s->channels, s->decoded + s->position * s->channels,
               n * s->channels * sizeof(*pcm));
        done += n;
        s->position += n;
    }
    return done;
}
#endif

static unsigned decode(Stream *s, int16_t *pcm, unsigned frames) {
#ifdef BUNDLED_MEDIA
    if (s->decoder) return decodeOpus(s, pcm, frames);
#endif
    // All channels are pumped serially on the main thread.
    static uint8_t input[FRAMES];
    unsigned ch = s->channels, done = 0;
    if (s->left == s->clip.frames) {
        if (fread(s->predictor, 2, ch, s->file) != ch) return 0;
        for (unsigned c = 0; c < ch; ++c) {
            s->step[c] = 0;
            *pcm++ = s->predictor[c];
        }
        ++done;
    } else if (!((s->clip.frames - s->left) & 1)) {
        for (unsigned c = 0; c < ch; ++c) *pcm++ = expand(s, c, s->low[c]);
        ++done;
    }
    unsigned pairs = (frames - done + 1) / 2;
    if (pairs && fread(input, ch, pairs, s->file) != pairs) return done;
    for (unsigned i = 0; i < pairs; ++i) {
        const uint8_t *p = input + i * ch;
        for (unsigned c = 0; c < ch; ++c) *pcm++ = expand(s, c, p[c] >> 4);
        if (++done == frames) {
            for (unsigned c = 0; c < ch; ++c) s->low[c] = p[c] & 15;
            break;
        }
        for (unsigned c = 0; c < ch; ++c) *pcm++ = expand(s, c, p[c] & 15);
        ++done;
    }
    return done;
}

static uint32_t readFrames(Stream *s, int16_t *pcm, uint32_t frames) {
    uint32_t total = 0;
    size_t width = s->channels * sizeof(*pcm);
    while (s->file && total < frames) {
        uint32_t n = frames - total;
        if (s->silence) {
            if (n > s->silence) n = s->silence;
            memset(pcm, 0, n * width);
            s->silence -= n;
        } else {
            if (n > s->left) n = s->left;
            if (n > FRAMES) n = FRAMES;
            unsigned got = decode(s, pcm, n);
            if (got != n) {
                closeFile(s);
                return total + got;
            }
            s->left -= n;
            if (!s->left) {
                if (!s->loop || fseek(s->file, s->clip.offset, SEEK_SET)) closeFile(s);
                else {
                    s->left = s->clip.frames;
                    s->silence = s->delay;
#ifdef BUNDLED_MEDIA
                    if (s->decoder) {
                        opus_decoder_ctl(s->decoder, OPUS_RESET_STATE);
                        s->position = s->rate / 50;
                    }
#endif
                }
            }
        }
        pcm += n * s->channels;
        total += n;
    }
    return total;
}

#ifdef __3DS__
void soundtrackPause(bool paused) {
    for (unsigned slot = 0; slot < SLOTS; ++slot)
        if (streams[slot].rate) ndspChnSetPaused(FIRST_CHANNEL + slot, paused);
}

static void mix(unsigned slot) {
    float gain = slot == SCORE ? .55f * volume : slot == LINE ? 1.f : .75f;
    if (slot >= FX1 && !strncmp(streams[slot].clip.ref, "cb_", 3)) gain = .5f;
    float levels[12] = {gain, gain};
    ndspChnSetMix(FIRST_CHANNEL + slot, levels);
}

static void pump(unsigned slot) {
    Stream *s = &streams[slot];
    for (unsigned i = 0; s->file && i < BUFFERS; ++i) {
        ndspWaveBuf *buf = s->wave + s->head;
        if (buf->status != NDSP_WBUF_FREE && buf->status != NDSP_WBUF_DONE) break;
        int16_t *pcm = samples + (slot * BUFFERS + s->head) * FRAMES * 2;
        unsigned frames = FRAMES;
#ifdef BUNDLED_MEDIA
        if (s->decoder) frames = s->rate / 25;
#endif
        uint32_t n = readFrames(s, pcm, frames);
        if (!n) break;
        *buf = (ndspWaveBuf){.data_pcm16 = pcm, .nsamples = n};
        DSP_FlushDataCache(pcm, n * s->channels * sizeof(*pcm));
        ndspChnWaveBufAdd(FIRST_CHANNEL + slot, buf);
        s->head = (s->head + 1) % BUFFERS;
    }
}
#else
uint32_t soundtrackRead(unsigned channel, int16_t *pcm, uint32_t frames,
                        unsigned *rate, unsigned *channels) {
    unsigned slot = channel - FIRST_CHANNEL;
    if (slot >= SLOTS) return 0;
    Stream *s = &streams[slot];
    *rate = s->rate;
    *channels = s->channels;
    uint32_t n = readFrames(s, pcm, frames);
    if (slot == SCORE && volume != 1.f)
        for (uint32_t i = 0; i < n * s->channels; ++i) pcm[i] = (int16_t)(pcm[i] * volume);
    return n;
}
#endif

static bool busy(unsigned slot) {
    Stream *s = &streams[slot];
    if (s->file) return true;
#ifdef __3DS__
    for (unsigned i = 0; i < BUFFERS; ++i)
        if (s->wave[i].status == NDSP_WBUF_PLAYING || s->wave[i].status == NDSP_WBUF_QUEUED) return true;
#endif
    return false;
}

void soundtrackUpdate(void) {
    for (unsigned slot = 0; slot < SLOTS; ++slot) {
        if (!streams[slot].rate) continue;
        streams[slot].startedEffect = false;
#ifdef __3DS__
        pump(slot);
#endif
        if (!busy(slot)) stop(slot);
    }
}

void soundtrackVolume(float value) {
    volume = value < 0.f ? 0.f : value > 1.f ? 1.f : value;
#ifdef __3DS__
    if (samples) mix(SCORE);
#endif
}

static uint32_t musicFrames(uint32_t ms) {
    return ms > UINT32_MAX / (MUSIC_RATE / 1000) ? UINT32_MAX : ms * (MUSIC_RATE / 1000);
}

void soundtrackDelay(uint32_t ms) {
    delayMs = ms;
    if (currentTrack && !currentTrack->stinger[0]) streams[SCORE].delay = musicFrames(ms);
}

static uint32_t start(unsigned slot, const Bank *bank, unsigned kind, const Clip *clip,
                      uint32_t delay, uint32_t intro) {
    if (!clip) return 0;
    char path[sizeof(SOUNDTRACK_ROOT MEDIA_ROOT "audio/en.000")];
    snprintf(path, sizeof(path), "%s/%s.%03u", audioRoot(bank), bank->language, (unsigned)clip->part);
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    unsigned channels = kind == MUSIC ? 2 : 1;
    uint32_t end = clip->offset + clipBytes(bank, kind, clip->frames);
    if (fseek(file, 0, SEEK_END) || ftell(file) < (long)end || fseek(file, clip->offset, SEEK_SET)) {
        fclose(file);
        return 0;
    }
    stop(slot);
    Stream *s = &streams[slot];
    s->file = file;
    s->clip = *clip;
    s->left = clip->frames;
    s->rate = kind == MUSIC ? MUSIC_RATE : 22050;
    s->channels = channels;
#ifdef BUNDLED_MEDIA
    if (bank == &english && kind != EFFECT) {
        s->rate = kind == MUSIC ? MUSIC_RATE : 24000;
        s->packetBytes = kind == MUSIC ? 200 : 60;
        s->position = s->rate / 50;
        s->decoder = opus_decoder_create(s->rate, channels, NULL);
        if (!s->decoder) {
            stop(slot);
            return 0;
        }
    }
#endif
    s->loop = slot == SCORE;
    s->delay = musicFrames(delay);
    s->silence = musicFrames(intro);
#ifdef __3DS__
    unsigned channel = FIRST_CHANNEL + slot;
    ndspChnSetFormat(channel, channels == 2 ? NDSP_FORMAT_STEREO_PCM16 : NDSP_FORMAT_MONO_PCM16);
    ndspChnSetRate(channel, s->rate);
    mix(slot);
    pump(slot);
#endif
    return ((uint64_t)clip->frames * 1000 + s->rate - 1) / s->rate;
}

static uint32_t play(unsigned slot, unsigned kind, const char *ref) {
    if (kind == VOICE) {
        uint32_t ms = start(slot, &alternate, kind, find(&alternate, kind, ref), 0, 0);
        if (ms) return ms;
    }
    return start(slot, &english, kind, find(&english, kind, ref), 0, 0);
}

uint32_t soundtrackVoice(const char *ref) {
    uint32_t ms = play(LINE, VOICE, ref);
    if (!ms) ms = play(LINE, EFFECT, ref);
    if (!ms) stop(LINE);
    return ms;
}

uint32_t soundtrackAlien(int race, int emotion, unsigned variant) {
    if ((unsigned)race >= english.h.races || (unsigned)emotion >= english.h.emotions) return 0;
    const char *prefix = english.aliens[race * english.h.emotions + emotion].prefix;
    if (!prefix[0]) return 0;
    char ref[17];
    size_t n = strlen(prefix);
    memcpy(ref, prefix, n);
    ref[n] = '1' + variant % 3;
    ref[n + 1] = 0;
    return soundtrackVoice(ref);
}

static uint32_t effect(const char *ref, bool stinger) {
    if (!english.clips[0]) return 0;
    const Clip *clip = stinger ? NULL : find(&english, EFFECT, ref);
    // Identical shots fired on the same tick add in phase and clip the mix.
    if (clip) for (unsigned i = FX1; i < SLOTS; ++i) {
        const Stream *s = &streams[i];
        if (s->startedEffect && !strcmp(clip->ref, s->clip.ref) && busy(i))
            return ((uint64_t)clip->frames * 1000 + s->rate - 1) / s->rate;
    }
    unsigned slot = nextEffect;
    while (busy(slot)) {
        if (++slot == SLOTS) slot = FX1;
        if (slot == nextEffect) break;
    }
    uint32_t ms = start(slot, &english, EFFECT, clip, 0, 0);
    if (ms) streams[slot].startedEffect = true;
    if (!ms) ms = play(slot, MUSIC, ref);
    if (!ms) ms = play(slot, VOICE, ref);
    if (ms) nextEffect = slot + 1 == SLOTS ? FX1 : slot + 1;
    return ms;
}

uint32_t soundtrackPlay(const char *ref) {
    uint32_t ms = effect(ref, false);
    if (ms || !currentArea) return ms;
    Cue *cue = lookup(ref, english.cues + currentArea->first, currentArea->count, sizeof(Cue));
    if (!cue) return 0;
    uint32_t index = cue->next;
    if (index == UINT32_MAX) index = (unsigned)rand() % cue->count;
    else cue->next = (index + 1) % cue->count;
    return effect(english.sounds[cue->first + index].ref, false);
}

static void music(const char *ref, uint32_t delay, uint32_t intro) {
    const Clip *clip = find(&english, MUSIC, ref);
    Stream *s = &streams[SCORE];
    if (clip && s->file && !strcmp(clip->ref, s->clip.ref)) {
        s->delay = musicFrames(delay);
        return;
    }
    if (!start(SCORE, &english, MUSIC, clip, delay, intro)) stop(SCORE);
}

void soundtrackMusic(const char *ref) {
    currentTrack = NULL;
    music(ref, 0, 0);
}

void soundtrackTrack(int row) {
    const Track *track = (unsigned)row < english.h.tracks ? english.tracks + row : NULL;
    bool battle = track && track->stinger[0];
    uint32_t intro = 0;
    if (!battle && currentTrack && currentTrack->stinger[0] && streams[SCORE].file)
        intro = effect(currentTrack->stinger, true);
    currentTrack = track;
    music(track ? track->ref : NULL, battle ? 0 : delayMs, intro);
}

static const Area *areaFor(const char *module) {
    return lookup(module, english.areas, english.h.areas, sizeof(Area));
}

static int areaTrack(const Area *a, bool battle, bool night) {
    if (!a) return -1;
    uint32_t row = battle ? a->battle : night ? a->night : a->day;
    return row < english.h.tracks ? (int)row : -1;
}

int soundtrackAreaTrack(const char *module, bool battle, bool night) {
    return areaTrack(areaFor(module), battle, night);
}

void soundtrackArea(const char *module, bool battle, bool night) {
    const Area *a = areaFor(module);
    if (a != currentArea) {
        currentArea = a;
        currentTrack = NULL;
        delayMs = a ? a->delay : 0;
    }
    soundtrackTrack(areaTrack(a, battle, night));
}
