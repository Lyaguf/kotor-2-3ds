#pragma once
#include <string.h>

static inline float soundtrackMusicGain(float volume) {
    return .4f * volume;
}

static inline float soundtrackEffectGain(const char *ref) {
    return !strncmp(ref, "cb_", 3) ? .36f : .45f;
}

// NDSP sums the channels before the console volume slider. Bound even
// coincident full-scale peaks, with a little room for interpolation.
static inline float soundtrackScale(float previous, float total) {
    float target = total > .92f ? .92f / total : 1.f;
    // Attack before queuing new audio. Recover over several frames rather
    // than abruptly boosting the score when an effect ends.
    return target > previous + .025f ? previous + .025f : target;
}
