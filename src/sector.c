#include "sector.h"
#include "actors.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Keep the visible set independent of how much geometry fits in linear RAM.
#define PAGE_SIZE (128u * 1024)
#define CACHE_SLOTS 24
#define RESIDENT_LIMIT (8u * 1024 * 1024)
#define LINEAR_RESERVE (8u * 1024 * 1024) // Actor meshes, textures, movies and minigames.
#define TEXTURE_LIMIT (3u * 1024 * 1024)
#define UNLIT 0xffff

typedef struct {
    char magic[4];
    u32 bytes, rooms, cells, pages, images;
    Point spawn;
    float yaw;
} SectorHeader;

typedef struct { u32 end, visible[4]; } AreaRoom;
typedef struct { Point low, high; } Bounds;
typedef struct {
    Bounds bounds;
    u32 room, sky, offset, batches, vertices, indices;
} Page;
typedef struct {
    Bounds bounds;
    u16 count, diffuse, light, additive;
} Group;
typedef struct {
    const Page *page;
    u8 *data;
    u32 last;
} Slot;
typedef struct { const Page *page; Slot *slot; float score; } Choice;

_Static_assert(sizeof(SectorHeader) == 40 && sizeof(AreaRoom) == 20 && sizeof(Cell) == 48 &&
               sizeof(Page) == 48 && sizeof(Group) == 32 && sizeof(Vertex) == 28, "SEC1 layout");

Sector sector;
static struct {
    FILE *file;
    AreaRoom *rooms;
    Page *pages;
    C3D_Tex *images;
    u32 loaded, count, slots, frame;
    u8 *pool;
    bool resident;
    Slot cache[CACHE_SLOTS];
} stream;

void sectorClose(void) {
    if (stream.file) fclose(stream.file);
    if (stream.pool) linearFree(stream.pool);
    for (u32 i = 0; i < stream.loaded; ++i) C3D_TexDelete(&stream.images[i]);
    free(stream.images);
    free(stream.pages);
    free(stream.rooms);
    free(sector.cells);
    memset(&stream, 0, sizeof(stream));
    sector = (Sector){0};
}

static u32 pageSize(const Page *p) {
    return p->batches*sizeof(Group) + p->vertices*sizeof(Vertex) + p->indices*sizeof(u16);
}

static bool preparePages(u32 available);

bool sectorOpen(u32 offset) {
    sectorClose();
    FILE *f = stream.file = fopen(SCENE_PATH, "rb");
    SectorHeader h;
    bool shared = actorsSharedOffset(0, 1) != 0;
    if (!f || offset > INT32_MAX || fseek(f, offset, SEEK_SET) || !fread(&h, sizeof(h), 1, f) ||
        memcmp(h.magic, shared ? "SEC2" : "SEC1", 4) || h.bytes >= 256u*1024*1024 || h.bytes > INT32_MAX-offset ||
        !h.rooms || h.rooms > 128 || !h.cells || h.cells > 65536 || !h.pages || h.pages > 4096 ||
        !h.images || h.images > 1024) goto fail;
    stream.rooms = malloc(h.rooms*sizeof(AreaRoom));
    stream.pages = malloc(h.pages*sizeof(Page));
    stream.images = calloc(h.images, sizeof(C3D_Tex));
    sector.cells = malloc(h.cells*sizeof(Cell));
    if (!stream.rooms || !stream.pages || !stream.images || !sector.cells ||
        fread(stream.rooms, sizeof(AreaRoom), h.rooms, f) != h.rooms) goto fail;
    u32 refs[1024];
    if (shared) {
        u32 floor;
        if (!fread(&floor, 4, 1, f) || fread(stream.pages, sizeof(Page), h.pages, f) != h.pages ||
            fread(refs, 4, h.images, f) != h.images || ftell(f) != (long)(offset+h.bytes)) goto fail;
        u32 pos = actorsSharedOffset(floor, h.cells*sizeof(Cell));
        if (!pos || fseek(f, pos, SEEK_SET) || fread(sector.cells, sizeof(Cell), h.cells, f) != h.cells)
            goto fail;
    } else if (fread(sector.cells, sizeof(Cell), h.cells, f) != h.cells ||
               fread(stream.pages, sizeof(Page), h.pages, f) != h.pages) goto fail;
    if (stream.rooms[h.rooms-1].end != h.cells) goto fail;
    for (u32 i = 0; i < h.cells; ++i) {
        for (int j = 0; j < 3; ++j) {
            int neighbor = sector.cells[i].next[j];
            if (neighbor < -1 || neighbor >= (int)h.cells) goto fail;
        }
    }
    if (!actorsTextures(f, stream.images, &stream.loaded, h.images, shared ? refs : NULL,
                        128, TEXTURE_LIMIT)) goto fail;
    long start = ftell(f);
    if (start < 0 || (u32)start > offset+h.bytes) goto fail;
    u32 size = 0;
    for (u32 i = 0; i < h.pages; ++i) {
        Page *p = &stream.pages[i];
        if (p->room >= h.rooms || !p->batches || p->batches > PAGE_SIZE/sizeof(Group) ||
            !p->vertices || p->vertices > PAGE_SIZE/sizeof(Vertex) || !p->indices || p->indices > PAGE_SIZE/2 ||
            pageSize(p) > PAGE_SIZE) goto fail;
        if (shared) {
            p->offset = actorsSharedOffset(p->offset, pageSize(p));
            if (!p->offset) goto fail;
        } else {
            if (p->offset != size) goto fail;
            p->offset += start;
            size += pageSize(p);
        }
    }
    if (!shared && size != offset+h.bytes-start) goto fail;
    stream.count = h.pages;
    stream.slots = h.pages < CACHE_SLOTS ? h.pages : CACHE_SLOTS;
    if (!preparePages(linearSpaceFree())) goto fail;
    if (stream.resident) {
        fclose(stream.file);
        stream.file = NULL;
    }
    sector.spawn = h.spawn;
    sector.yaw = h.yaw;
    sector.count = h.cells;
    return true;
fail:
    sectorClose();
    return false;
}

static bool inView(const Bounds *box, const C3D_FVec planes[4]) {
    for (int i = 0; i < 4; ++i) {
        C3D_FVec p = planes[i];
        if (p.x*(p.x > 0 ? box->high.x : box->low.x) + p.y*(p.y > 0 ? box->high.y : box->low.y) +
            p.z*(p.z > 0 ? box->high.z : box->low.z) + p.w < 0) return false;
    }
    return true;
}

static float distance2(const Bounds *box, Point p) {
    float x = p.x < box->low.x ? box->low.x-p.x : p.x > box->high.x ? p.x-box->high.x : 0;
    float y = p.y < box->low.y ? box->low.y-p.y : p.y > box->high.y ? p.y-box->high.y : 0;
    float z = p.z < box->low.z ? box->low.z-p.z : p.z > box->high.z ? p.z-box->high.z : 0;
    return x*x + y*y + z*z;
}

static bool readPage(const Page *p, u8 *data, u32 previousEnd) {
    u32 bytes = pageSize(p);
    if ((p->offset != previousEnd && fseek(stream.file, p->offset, SEEK_SET)) ||
        !fread(data, bytes, 1, stream.file)) return false;
    const Group *groups = (const Group *)data;
    u32 n = 0;
    for (u32 i = 0; i < p->batches; ++i) {
        const Group *g = &groups[i];
        if (!g->count || g->count%3 || g->diffuse >= stream.loaded ||
            (g->light != UNLIT && g->light >= stream.loaded)) return false;
        n += g->count;
    }
    if (n != p->indices) return false;
    const u16 *indices = (const u16 *)(data + bytes) - n;
    for (u32 i = 0; i < n; ++i)
        if (indices[i] >= p->vertices) return false;
    return true;
}

static u32 pageStride(const Page *p) {
    return (pageSize(p) + 127u) & ~127u;
}

static bool preparePages(u32 available) {
    // Pack pages at their actual sizes during the area transition. If memory
    // is tight or fragmented, retain the original fixed-size streaming cache.
    u32 total = 0;
    for (u32 i = 0; i < stream.count; ++i) total += pageStride(&stream.pages[i]);
    if (total <= RESIDENT_LIMIT && available >= total + LINEAR_RESERVE)
        stream.pool = linearAlloc(total);
    if (!stream.pool) {
        stream.pool = linearAlloc(PAGE_SIZE * stream.slots);
        if (!stream.pool) return false;
        for (u32 i = 0; i < stream.slots; ++i)
            stream.cache[i].data = stream.pool + i * PAGE_SIZE;
        return true;
    }
    u32 offset = 0, previousEnd = 0;
    for (u32 i = 0; i < stream.count; ++i) {
        Page *p = &stream.pages[i];
        if (!readPage(p, stream.pool + offset, previousEnd)) return false;
        previousEnd = p->offset + pageSize(p);
        p->offset = offset;
        offset += pageStride(p);
    }
    GSPGPU_FlushDataCache(stream.pool, total);
    stream.resident = true;
    return true;
}

static Slot *loadPage(const Page *p) {
    Slot *slot = stream.cache;
    for (u32 i = 1; i < stream.slots; ++i)
        if (stream.cache[i].last < slot->last) slot = &stream.cache[i];
    if (stream.resident) {
        slot->data = stream.pool + p->offset;
    } else {
        slot->page = NULL;
        if (!readPage(p, slot->data, 0)) return NULL;
        GSPGPU_FlushDataCache(slot->data, pageSize(p));
    }
    slot->page = p;
    slot->last = stream.frame;
    return slot;
}

static int selectPages(Choice selected[], const C3D_FVec planes[4], Point eye, Point focus) {
    int cell = navLocate(focus).cell;
    const AreaRoom *home = stream.rooms;
    while (cell >= (int)home->end) ++home;
    int count = 0;
    for (u32 i = 0; i < stream.count; ++i) {
        const Page *p = &stream.pages[i];
        if (!p->sky && cell >= 0 && !(home->visible[p->room/32] & BIT(p->room%32))) continue;
        if (!inView(&p->bounds, planes)) continue;
        float d = distance2(&p->bounds, eye);
        if (!p->sky && d > 300*300) continue;
        Slot *hit = NULL;
        for (u32 j = 0; j < stream.slots; ++j) {
            if (stream.cache[j].page == p) {
                hit = &stream.cache[j];
                break;
            }
        }
        // Hysteresis keeps marginal pages resident while the camera sways.
        float score = p->sky ? -1 : (d + distance2(&p->bounds, focus)) * (hit ? .85f : 1);
        int at = count;
        while (at && score < selected[at-1].score) --at;
        if (at == CACHE_SLOTS) continue;
        if (count < CACHE_SLOTS) ++count;
        for (int j = count-1; j > at; --j) selected[j] = selected[j-1];
        selected[at] = (Choice){p, hit, score};
    }
    // Pin all winners before any eviction. Even if more than a cacheful of
    // pages are visible, a stationary view performs no further disk reads.
    ++stream.frame;
    for (int i = 0; i < count; ++i)
        if (selected[i].slot) selected[i].slot->last = stream.frame;
    for (int i = 0; i < count; ++i)
        if (!selected[i].slot) selected[i].slot = loadPage(selected[i].page);
    return count;
}

static void drawPage(const Slot *slot, const C3D_FVec planes[4], C3D_Tex *shading, bool additive) {
    const Page *p = slot->page;
    const Group *groups = (const Group *)slot->data;
    const Vertex *vertices = (const Vertex *)(groups + p->batches);
    const u16 *indices = (const u16 *)(vertices + p->vertices);
    bool bound = false;
    for (u32 i = 0; i < p->batches; ++i) {
        const Group *g = &groups[i];
        const u16 *first = indices;
        indices += g->count;
        if (g->additive != additive || !inView(&g->bounds, planes)) continue;
        if (!bound) {
            C3D_BufInfo *buf = C3D_GetBufInfo();
            BufInfo_Init(buf);
            BufInfo_Add(buf, vertices, sizeof(Vertex), 3, 0x210);
            bound = true;
        }
        while (i+1 < p->batches && groups[i+1].diffuse == g->diffuse && groups[i+1].light == g->light &&
               inView(&groups[i+1].bounds, planes)) indices += groups[++i].count;
        C3D_TexBind(0, &stream.images[g->diffuse]);
        C3D_TexBind(1, g->light == UNLIT ? shading : &stream.images[g->light]);
        C3D_DrawElements(GPU_TRIANGLES, indices-first, C3D_UNSIGNED_SHORT, first);
    }
}

static void drawPages(const Choice *selected, int count, const C3D_FVec planes[4],
                      C3D_Tex *shading, bool sky) {
    for (int pass = 0; pass < 2; ++pass) {
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, pass ? GPU_ONE : GPU_ZERO, GPU_ONE, GPU_ZERO);
        C3D_DepthTest(true, GPU_GEQUAL, sky || pass ? GPU_WRITE_COLOR : GPU_WRITE_ALL);
        for (int i = 0; i < count; ++i) {
            if (C3D_GetCmdBufUsage() > .55f) return;  // Reserve space for actors and effects.
            if (selected[i].slot) drawPage(selected[i].slot, planes, shading, pass);
        }
    }
}

void sectorDraw(const C3D_Mtx *vp, Point eye, Point focus, C3D_Tex *shading, int transform) {
    if (!stream.pool) return;
    C3D_FVec planes[4] = {FVec4_Add(vp->r[3], vp->r[0]), FVec4_Subtract(vp->r[3], vp->r[0]),
                          FVec4_Add(vp->r[3], vp->r[1]), FVec4_Subtract(vp->r[3], vp->r[1])};
    Choice selected[CACHE_SLOTS];
    int count = selectPages(selected, planes, eye, focus);
    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, GPU_TEXTURE1, 0);
    C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);
    C3D_AlphaTest(true, GPU_GREATER, 127);
    C3D_CullFace(GPU_CULL_BACK_CCW);
    int first = 0;
    if (count && selected[0].page->sky) {
        // Shrink the distant shell about the eye, preserving its angular size
        // and all seams without sacrificing depth precision in playable rooms.
        C3D_Mtx sky = *vp;
        Mtx_Translate(&sky, eye.x, eye.y, eye.z, true);
        Mtx_Scale(&sky, .0625f, .0625f, .0625f);
        Mtx_Translate(&sky, -eye.x, -eye.y, -eye.z, true);
        C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, transform, &sky);
        while (first < count && selected[first].page->sky) ++first;
        drawPages(selected, first, planes, shading, true);
    }
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, transform, vp);
    drawPages(selected+first, count-first, planes, shading, false);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
}
