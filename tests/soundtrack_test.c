#undef NDEBUG
#include "soundtrack.h"
#include "soundtrack_mix.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int16_t pcm[8192];
static unsigned rate, channels;

static uint32_t pull(unsigned channel, unsigned frames) {
    return soundtrackRead(channel, pcm, frames, &rate, &channels);
}

static void exercise(void) {
    // A peak on music, speech and four shots must fit into signed PCM even
    // on the first frame. When the burst ends, avoid a one-frame gain jump.
    float total = soundtrackMusicGain(1) + .8f + 3*soundtrackEffectGain("cb_sh_blast1")
                + soundtrackEffectGain("v_drdexpld_01");
    float scale = soundtrackScale(1, total);
    assert(total * scale < 1.f && total * scale > .8f);
    float release = soundtrackScale(scale, .4f);
    assert(release > scale && release < 1.f);
    for (int i = 0; i < 60; ++i) release = soundtrackScale(release, .4f);
    assert(release == 1.f);
    assert(soundtrackAreaTrack("DeCk", false, false) == 0);
    assert(soundtrackAreaTrack("deck", false, true) == 1);
    assert(soundtrackAreaTrack("deck", true, false) == 2);
    assert(soundtrackAreaTrack("unknown", false, true) == -1);
    soundtrackArea("deck", false, false);
    assert(pull(4, 1) == 1 && channels == 2 && rate == 32000 && pcm[0] == 10 && pcm[1] == -10);
    soundtrackArea("DECK", false, false); // Must not restart the music every game tick.
    assert(pull(4, 2) == 2 && pcm[0] == 20 && pcm[2] == 30);
    assert(pull(4, 33) == 33);
    for (int i = 0; i < 64; ++i) assert(!pcm[i]);
    assert(pcm[64] == 10 && pcm[65] == -10);
    soundtrackDelay(0);
    assert(pull(4, 3) == 3 && pcm[0] == 20 && pcm[4] == 10);
    soundtrackArea("deck", false, true);
    assert(pull(4, 1) == 1 && pcm[0] == 40);
    soundtrackArea("deck", true, false);
    assert(pull(4, 4) == 4 && pcm[0] == 50 && pcm[6] == 50);
    soundtrackArea("deck", false, false);
    assert(pull(6, 32) == 32 && pcm[0] == 80 && pcm[63] == -80);
    assert(pull(4, 33) == 33 && !pcm[0] && pcm[64] == 10);
    soundtrackVolume(.5f);
    assert(pull(4, 1) == 1 && pcm[0] == 10 && pcm[1] == -10);
    soundtrackTrack(-1);
    assert(!pull(4, 1));

    assert(soundtrackVoice("LiNe") == 227);
    assert(pull(5, 4096) == 4096 && rate == 22050 && channels == 1 && pcm[4095] == 4095);
    assert(pull(5, 4096) == 904 && pcm[0] == 4096 && pcm[903] == 4999);
    assert(!pull(5, 1));
    assert(soundtrackAlien(1, 0, 1) == 1 && pull(5, 1) == 1 && pcm[0] == 77);
    assert(!soundtrackAlien(-1, 0, 0) && !soundtrackAlien(1, 1, 0));
    assert(!soundtrackAlien(0, 0, 0));
    assert(soundtrackLanguage("fr"));
    assert(soundtrackVoice("line") == 1);
    assert(pull(5, 1) == 1 && pcm[0] == -75);
    assert(soundtrackVoice("theme") == 1 && pull(5, 1) == 1 && pcm[0] == 125);
    assert(!soundtrackLanguage("de"));
    assert(soundtrackVoice("line") == 227);
    assert(!soundtrackVoice("no-recording") && !pull(5, 1));
    assert(soundtrackLanguage("es")); // Index exists but the recording was truncated.
    assert(soundtrackVoice("line") == 227 && pull(5, 2) == 2 && pcm[1] == 1);
    assert(soundtrackLanguage("en"));

    soundtrackStop(SOUND_EFFECTS);
    assert(soundtrackPlay("Hit") == 1);
    assert(soundtrackPlay("hit") == 1); // Same tick: no double-amplitude copy.
    assert(pull(6, 1) == 1 && pcm[0] == 90 && !pull(7, 1));
    assert(soundtrackPlay("alarm") == 1);
    soundtrackUpdate();
    assert(soundtrackPlay("hit") == 1); // A later shot overlaps the earlier tail.
    assert(soundtrackPlay("theme") == 1);
    assert(pull(6, 1) == 1 && pcm[0] == 91);
    assert(pull(7, 1) == 1 && pcm[0] == 60);
    assert(pull(8, 1) == 1 && pcm[0] == 90);
    assert(pull(9, 1) == 1 && channels == 2 && pcm[0] == 10);
    assert(!soundtrackPlay("not-there"));
    soundtrackStop(SOUND_EFFECTS);
    for (unsigned i = 6; i <= 9; ++i) assert(!pull(i, 1));
    assert(soundtrackPlay("Machine") == 1 && pull(6, 1) == 1 && pcm[0] == 60);
    assert(soundtrackPlay("machine") == 1 && pull(7, 1) == 1 && pcm[0] == 90);
    soundtrackArea("elsewhere", false, false);
    assert(!soundtrackPlay("machine"));
    assert(pull(5, 1) == 1 && pcm[0] == 2);
    soundtrackStop(SOUND_EFFECTS);
    assert(soundtrackPlay("burst") && pull(6, 4096) == 4096 && pcm[4095] == 4095);
    soundtrackUpdate();
    assert(soundtrackPlay("burst") && pull(7, 3) == 3 && pcm[2] == 2);
    // Rotate other effects through the voice fallback without cutting off
    // either shot, including one paused between high and low ADPCM nibbles.
    for (int i = 0; i < 16; ++i) {
        char name[16];
        snprintf(name, sizeof(name), "impact%d", i);
        assert(soundtrackVoice(name) && pull(5, 1) == 1 && pcm[0] == i+10);
    }
    assert(pull(6, 4096) == 903 && pcm[0] == 4096 && pcm[902] == 4998);
    assert(pull(7, 4096) == 4096 && pcm[0] == 3 && pcm[4095] == 4098);
    assert(pull(7, 4096) == 900 && pcm[899] == 4998);
    soundtrackStop(SOUND_ALL);
    assert(!pull(5, 1));
}

// Match every streamed clip with an independently decoded PCM checksum.
static uint32_t checksum(uint32_t sum, const uint8_t *p, size_t count) {
    uint32_t a=sum&65535, b=sum>>16;
    while (count) {
        size_t n=count>4096 ? 4096 : count;
        count-=n;
        while (n--) { a+=*p++; b+=a; }
        a%=65521; b%=65521;
    }
    return a | (b<<16);
}
static void campaign(void) {
    unsigned kind, expected, frames, clips = 0, calls = 0;
    unsigned long long bytes = 0;
    char ref[20];
    while (scanf("%u%*u%u%u%19s", &kind, &expected, &frames, ref) == 4) {
        if (kind == 3) {
            char module[12];
            assert(scanf("%11s", module) == 1);
            soundtrackArea(module, false, false);
            assert(soundtrackPlay(ref));
            ++calls;
            continue;
        }
        uint32_t sum=1;
        unsigned hz = kind == 2 ? 32000 : 22050;
        unsigned width = kind == 2 ? 2 : 1;
        unsigned ms = ((uint64_t)frames * 1000 + hz - 1) / hz;
        unsigned channel = 4;
        if (!kind) {
            assert(soundtrackVoice(ref) == ms);
            channel = 5;
        } else if (kind == 1) {
            assert(soundtrackPlay(ref) == ms);
            channel = 6;
        } else soundtrackMusic(ref);
        unsigned left = frames;
        while (left) {
            unsigned n = left < 4096 ? left : 4096;
            unsigned got = pull(channel, n);
            while (!got && channel >= 6 && channel < 9) got = pull(++channel, n);
            assert(got == n && channels == width && rate == hz);
            sum=checksum(sum,(const uint8_t *)pcm,n*width*sizeof(*pcm));
            left -= n;
        }
        if (sum!=expected) fprintf(stderr,"ADPCM mismatch: %s\n",ref);
        assert(sum==expected);
        if (kind != 2) assert(!pull(channel, 1));
        soundtrackUpdate();
        bytes += frames * width * sizeof(*pcm);
        ++clips;
    }
    assert(feof(stdin) && clips);
    printf("Checked %u clips, %llu bytes of streamed PCM, %u PlaySound calls\n", clips, bytes, calls);
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "invalid")) {
        assert(!soundtrackInit());
        assert(!soundtrackVoice("line") && !soundtrackPlay("alarm"));
    } else {
        assert(soundtrackInit());
        if (argc == 2) campaign();
        else exercise();
    }
    soundtrackShutdown();
    return 0;
}
