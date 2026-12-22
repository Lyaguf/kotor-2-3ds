// Host: cc tests/movies.c -O2 -ljpeg -o check-movies
// Run in a scratch directory with the converted *.dwm paths as arguments.
#undef NDEBUG
#include "../src/movies.c"
#include <assert.h>

static uint16_t screen[WIDTH][HEIGHT];

static void copyColumns(int x, int y, int w, int h, const uint16_t *pixels) {
    assert(!y && h == HEIGHT && x >= 0 && w <= WIDTH-x);
    memcpy(screen[x],pixels,w*h*sizeof(uint16_t));
}

static uint64_t verify(const char *path) {
    MovieHeader h;
    FILE *file = fopen(path,"rb");
    assert(file && readHeader(file,&h));
    Packet packet = {.jpeg=malloc(h.largest),.pcm=malloc(pcmStride(&h))};
    assert(packet.jpeg && (packet.pcm || !h.rate));
    Decoder decoder = {0};
    const char *base = strrchr(path,'/');
    base = base ? base+1 : path;
    char *name = malloc(strlen(base)+5);
    assert(name);
    sprintf(name,"%s.565",base);
    FILE *samples = fopen(name,"wb");
    assert(samples);
    uint64_t audio = 0;
    const uint32_t hz = 268123480;
    for (uint32_t i = 0; i < h.count; ++i) {
        assert(readPacket(file,&h,i,&packet));
        audio += packet.samples;
        assert(packet.samples*4 <= pcmStride(&h));
        uint64_t tick = ((uint64_t)(i+1)*h.den*hz+h.num-1)/h.num;
        assert(frameAt(&h,tick-1,hz) == i);
        assert(frameAt(&h,tick,hz) == i+1);
        assert(decodePicture(&decoder,&packet,copyColumns));
        if (!i || i == h.count/2 || i == h.count-1)
            assert(fwrite(screen,sizeof(screen),1,samples));
    }
    assert(audio == boundary(&h,h.count));
    assert(fgetc(file) == EOF && feof(file));
    assert(!readPacket(file,&h,0,&packet));
    jpeg_destroy_decompress(&decoder.jpeg);
    fclose(file);
    assert(!fclose(samples));
    free(name);
    free(packet.pcm);
    free(packet.jpeg);
    return h.count;
}

int main(int argc, char **argv) {
    assert(argc > 1);
    uint64_t count = 0;
    for (int i = 1; i < argc; ++i) count += verify(argv[i]);
    printf("Checked %d movie timelines and decoded %llu frames\n",argc-1,(unsigned long long)count);
    return 0;
}
