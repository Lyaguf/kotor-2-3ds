#include "movies.h"
#include "media.h"
#include <ctype.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <jpeglib.h>

#ifdef __3DS__
#include "title.h"
#include "ui.h"
#endif

enum { WIDTH = 400, HEIGHT = 240, STRIP = 16, RATE = 32000 };

// DWM1: little-endian header, then one length, stereo PCM chunk and JPEG
// per frame. Bink time bases are rational; a frame is den/num seconds.
typedef struct {
    char magic[4];
    uint32_t width, height, count, num, den, rate, largest;
} MovieHeader;
_Static_assert(sizeof(MovieHeader) == 32, "movie header layout");

typedef struct {
    uint32_t bytes, samples;
    uint8_t *jpeg;
    int16_t *pcm;
} Packet;

typedef struct {
    struct jpeg_error_mgr errors;
    jmp_buf badImage;
    struct jpeg_decompress_struct jpeg;
    uint16_t columns[STRIP][HEIGHT];
} Decoder;

static bool readHeader(FILE *file, MovieHeader *h) {
    return fread(h,sizeof(*h),1,file) && !memcmp(h->magic,"DWM1",4) &&
        h->width == WIDTH && h->height == HEIGHT && h->count && h->den &&
        h->num >= h->den && h->num <= (uint64_t)h->den*RATE &&
        (!h->rate || h->rate == RATE) &&
        (uint64_t)h->count*h->den <= (UINT64_MAX-h->num/2)/RATE &&
        h->largest >= 4 && h->largest <= WIDTH*HEIGHT*6+2048;
}

static uint64_t boundary(const MovieHeader *h, uint32_t index) {
    return ((uint64_t)index*h->den*h->rate + h->num/2) / h->num;
}

static uint32_t pcmStride(const MovieHeader *h) {
    uint32_t samples = ((uint64_t)h->den*h->rate+h->num-1)/h->num;
    return (samples*4+63) & ~63u;
}

static bool readPacket(FILE *file, const MovieHeader *h, uint32_t index, Packet *p) {
    p->samples = boundary(h,index+1)-boundary(h,index);
    return fread(&p->bytes,4,1,file) && p->bytes >= 4 && p->bytes <= h->largest &&
        (!p->samples || fread(p->pcm,4,p->samples,file) == p->samples) &&
        fread(p->jpeg,1,p->bytes,file) == p->bytes;
}

// Split whole seconds from ticks so long movies cannot overflow tick*fps.
static uint64_t frameAt(const MovieHeader *h, uint64_t ticks, uint32_t hz) {
    return ((ticks/hz)*h->num + (ticks%hz)*h->num/hz) / h->den;
}

static void jpegError(j_common_ptr jpeg) {
    Decoder *decoder = (Decoder *)jpeg->err;
    longjmp(decoder->badImage,1);
}

typedef void (*Blit)(int,int,int,int,const uint16_t *);

static bool decodePicture(Decoder *d, const Packet *p, Blit blit) {
    if (setjmp(d->badImage)) return false;
    struct jpeg_decompress_struct *j = &d->jpeg;
    if (!j->err) {
        j->err = jpeg_std_error(&d->errors);
        d->errors.error_exit = jpegError;
        jpeg_create_decompress(j);
    }
    jpeg_mem_src(j,p->jpeg,p->bytes);
    if (jpeg_read_header(j,TRUE) != JPEG_HEADER_OK || j->image_width != HEIGHT ||
        j->image_height != WIDTH || j->num_components != 3 || j->progressive_mode) return false;
    j->out_color_space = JCS_RGB565;
    j->dither_mode = JDITHER_NONE;
    j->dct_method = JDCT_IFAST;
    j->do_fancy_upsampling = FALSE;
    if (!jpeg_start_decompress(j)) return false;
    JSAMPROW rows[STRIP];
    for (int i = 0; i < STRIP; ++i) rows[i] = (JSAMPROW)d->columns[i];
    for (int x = 0; x < WIDTH; x += STRIP) {
        for (int filled = 0; filled < STRIP;) {
            int n = jpeg_read_scanlines(j,rows+filled,STRIP-filled);
            if (!n) return false;
            filled += n;
        }
        blit(x,0,STRIP,HEIGHT,d->columns[0]);
    }
    return jpeg_finish_decompress(j) && !d->errors.num_warnings;
}

#ifdef __3DS__
// One in-flight audio buffer per picture. DSP completion, not a rounded
// refresh count or nominal CPU clock, advances video when sound is enabled.
enum { CHANNEL = 3, QUEUE = 6 };
static struct {
    FILE *file;
    MovieHeader h;
    Decoder decoder;
    C3D_Tex texture;
    Packet packets[QUEUE];
    ndspWaveBuf waves[QUEUE];
    uint8_t *images, *audio;
    uint32_t index, loaded, slots, clockFrame;
    uint64_t started;
    bool first, sound;
} player;

static FILE *openMovie(const char *name) {
    static const char root[] = MEDIA_ROOT "movies/";
    if (!name) return NULL;
    size_t length = strcspn(name,".");
    if (!length || (name[length] && strcasecmp(name+length,".bik"))) return NULL;
    char *path = malloc(sizeof(root)+length+4);
    if (!path) return NULL;
    memcpy(path,root,sizeof(root)-1);
    for (size_t i = 0; i < length; ++i) {
        unsigned char c = name[i];
        if (!isalnum(c) && c != '_' && c != '-' && c != ' ') {
            free(path);
            return NULL;
        }
        path[sizeof(root)-1+i] = tolower(c);
    }
    memcpy(path+sizeof(root)-1+length,".dwm",5);
    FILE *file = fopen(path,"rb");
    free(path);
    return file;
}

bool movieActive(void) { return player.file != NULL; }

void movieStop(void) {
    if (!movieActive()) return;
    if (player.sound) ndspChnWaveBufClear(CHANNEL);
    if (player.audio) linearFree(player.audio);
    free(player.images);
    if (player.decoder.jpeg.err) jpeg_destroy_decompress(&player.decoder.jpeg);
    if (player.texture.data) C3D_TexDelete(&player.texture);
    fclose(player.file);
    memset(&player,0,sizeof(player));
}

static bool loadPacket(unsigned slot) {
    Packet *p = &player.packets[slot];
    if (!readPacket(player.file,&player.h,player.loaded,p)) return false;
    ++player.loaded;
    if (player.sound) {
        DSP_FlushDataCache(p->pcm,p->samples*4);
        player.waves[slot] = (ndspWaveBuf){.data_pcm16=p->pcm,.nsamples=p->samples};
    }
    return true;
}

bool movieStart(const char *resref, bool sound) {
    movieStop();
    player.file = openMovie(resref);
    if (!player.file) return false;
    setvbuf(player.file,NULL,_IOFBF,64*1024);
    MovieHeader *h = &player.h;
    if (!readHeader(player.file,h) || !C3D_TexInit(&player.texture,512,256,GPU_RGB565)) goto fail;
    C3D_TexSetFilter(&player.texture,GPU_NEAREST,GPU_NEAREST);
    C3D_TexSetWrap(&player.texture,GPU_CLAMP_TO_EDGE,GPU_CLAMP_TO_EDGE);
    player.sound = sound && h->rate;
    unsigned slots = player.sound ? QUEUE : 1;
    if (slots > h->count) slots = h->count;
    player.slots = slots;
    player.images = malloc(h->largest*slots);
    uint32_t stride = pcmStride(h);
    if (stride) player.audio = linearAlloc(stride*slots);
    if (!player.images || (stride && !player.audio)) goto fail;
    for (unsigned i = 0; i < slots; ++i) {
        player.packets[i].jpeg = player.images+i*h->largest;
        if (stride) player.packets[i].pcm = (int16_t *)(player.audio+i*stride);
        if (!loadPacket(i)) goto fail;
    }
    player.first = true;
    return true;
fail:
    movieStop();
    return false;
}

static void startAudio(void) {
    ndspChnReset(CHANNEL);
    ndspChnSetFormat(CHANNEL,NDSP_FORMAT_STEREO_PCM16);
    ndspChnSetRate(CHANNEL,RATE);
    float mix[12] = {.85f,.85f};
    ndspChnSetMix(CHANNEL,mix);
    for (unsigned i = 0; i < player.loaded; ++i)
        ndspChnWaveBufAdd(CHANNEL,&player.waves[i]);
}

static bool advance(void) {
    MovieHeader *h = &player.h;
    uint64_t now = svcGetSystemTick();
    if (player.sound) {
        while (player.waves[player.index%QUEUE].status == NDSP_WBUF_DONE) {
            unsigned slot = player.index%QUEUE;
            if (++player.index >= h->count) return false;
            player.started = now;
            if (player.loaded < h->count) {
                if (!loadPacket(slot)) return false;
                ndspChnWaveBufAdd(CHANNEL,&player.waves[slot]);
            }
        }
        // Some emulators initialize NDSP but never consume a wave buffer.
        // Preserve the prefetched pictures and resume from this exact frame.
        if (now-player.started < 2*SYSCLOCK_ARM11) return true;
        ndspChnWaveBufClear(CHANNEL);
        player.sound = false;
        player.clockFrame = player.index;
        player.started = now;
    }
    uint64_t target = player.clockFrame + frameAt(h,now-player.started,SYSCLOCK_ARM11);
    if (target >= h->count) return false;
    while (player.loaded <= target)
        if (!loadPacket(player.loaded%player.slots)) return false;
    player.index = target;
    return true;
}

bool movieStep(int transform, bool skip) {
    if (!movieActive()) return false;
    uint32_t previous = player.index;
    if (skip || (!player.first && !advance())) goto done;
    if (player.first || previous != player.index) {
        unsigned slot = player.index%player.slots;
        uiTopBegin();
        if (!decodePicture(&player.decoder,&player.packets[slot],uiBlit)) goto done;
        uiTopUpload(&player.texture);
    }
    if (player.first) {
        uiBlank();
        if (player.sound) startAudio();
        player.started = svcGetSystemTick();
        player.first = false;
    }
    panelTexture(transform,&player.texture);
    return true;
done:
    movieStop();
    return false;
}
#endif
