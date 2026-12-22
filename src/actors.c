#include "actors.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { IDLE, ATTACKING, HURT, DOWN, WALKING, CLIPS, MAX_PARTS = 128 };
enum { SPARKS = 15,
       // Shadow, selection, shot, contact flash + sparks, overhead marker.
       MAX_SPRITES = FIELD_MAX * (1 + 1 + 5 + 2 + SPARKS + 4) };
typedef struct { u32 vertices, indices, parts, textures; float height, radius; } Geometry;
typedef struct { u32 start, count, diffuse; } Part;
typedef struct { u32 count; s16 *xyz; } Clip;
typedef struct {
    Vertex *vertices;
    const Clip *pose;
    float sample;
} Stream;
typedef struct {
    Geometry geo;
    Point muzzle;
    Part *parts;
    Stream mesh;
    u16 *indices;
    C3D_Tex *textures;
    u32 loaded;
    Point *bindPose;
    Clip clips[CLIPS];
    float aimHeight;
} Model;

// Citro3D queues pointers, not snapshots. A second instance shares the rig,
// textures and indices but owns its own posed stream until the frame fence.
typedef struct {
    Model asset;
    Stream duplicate;
    Model *model;
    Stream *stream;
    Point previous;
    float stride;
    bool positioned;
} Actor;
static Actor actors[FIELD_MAX];
static int actorCount;
static u32 offsets[256+128+2], stageBase, audioBlock;
static u32 poolStart, poolBytes;
static Model humanModel;
static u32 humanIndex;
static bool loadModel(FILE *file, Model *m, u32 block);
static struct {
    s16 *pcm, *start[CUES];
    u32 length[CUES];
    ndspWaveBuf wave[2];
} audio;
static struct {
    Vertex *vertices;
    C3D_Tex glow;
    int count;
    Point right, up, forward;
    float focal;
} fx;

bool actorsIndex(FILE *file, u32 models, u32 stages, u32 human, bool shared) {
    if (human >= models || models > 256 || !stages || stages > 128) return false;
    stageBase = models;
    audioBlock = models+stages;
    u32 n = audioBlock+1;
    poolBytes = 0;
    if (shared && (!fread(&poolBytes, 4, 1, file) || !poolBytes)) return false;
    if (fread(offsets+1, 4, n, file) != n) return false;
    long pos = ftell(file);
    if (pos < 0 || poolBytes > (u32)(INT32_MAX-pos)) return false;
    poolStart = pos;
    offsets[0] = poolStart + poolBytes;
    for (u32 i = 1; i <= n; ++i) {
        u32 limit = i > models && i <= audioBlock ? 256 : 24;
        if (!offsets[i] || offsets[i] > limit*1024*1024 || offsets[i-1] > 0x7fffffffu-offsets[i]) return false;
        offsets[i] += offsets[i-1];
    }
    humanIndex = human;
    return loadModel(file,&humanModel,human) && fseek(file,offsets[n],SEEK_SET) == 0;
}

u32 actorsSharedOffset(u32 relative, u32 bytes) {
    if (relative >= poolBytes || bytes > poolBytes-relative) return 0;
    return poolStart+relative;
}

u32 actorsAreaOffset(u32 stage) {
    return stage < audioBlock-stageBase ? offsets[stageBase+stage] : 0;
}

static void release(Model *m) {
    for (u32 i = 0; i < m->loaded; ++i) C3D_TexDelete(&m->textures[i]);
    free(m->textures);
    free(m->parts);
    for (int i = 0; i < CLIPS; ++i) free(m->clips[i].xyz);
    free(m->bindPose);
    if (m->mesh.vertices) linearFree(m->mesh.vertices);
    if (m->indices) linearFree(m->indices);
    *m = (Model){0};
}

void actorsClose(void) {
    if (audio.pcm) {
        for (int i = 1; i <= 2; ++i) {
            ndspChnWaveBufClear(i);
            ndspChnSetPaused(i, false);
        }
        linearFree(audio.pcm);
        audio.pcm = NULL;
    }
    if (fx.glow.data) C3D_TexDelete(&fx.glow);
    if (fx.vertices) linearFree(fx.vertices);
    memset(&fx, 0, sizeof(fx));
    for (int i = 0; i < actorCount; ++i) {
        Actor *actor = &actors[i];
        if (actor->duplicate.vertices) linearFree(actor->duplicate.vertices);
        release(&actor->asset);
        *actor = (Actor){0};
    }
    actorCount = 0;
}

void actorsExit(void) {
    actorsClose();
    release(&humanModel);
}

bool actorsTextures(FILE *file, C3D_Tex *textures, u32 *loaded, u32 count, const u32 *refs,
                    u32 maxEdge, u32 budget) {
    u32 next = 0;
    for (u32 i = 0; i < count; ++i) {
        struct { u16 w, h, light, alpha; } t;
        if (refs) {
            u32 pos = actorsSharedOffset(refs[i], sizeof(t));
            if (!pos || (pos != next && fseek(file, pos, SEEK_SET))) return false;
            next = pos;
        }
        C3D_Tex *tex = &textures[i];
        if (!fread(&t, sizeof(t), 1, file) || t.w < 8 || t.h < 8 || t.w > maxEdge || t.h > maxEdge ||
            (t.w & (t.w-1)) || (t.h & (t.h-1))) return false;
        u32 bytes = t.w*t.h*2u;
        if (bytes > budget || (refs && !actorsSharedOffset(refs[i], sizeof(t)+bytes)) ||
            !C3D_TexInit(tex, t.w, t.h, t.alpha ? GPU_RGBA5551 : GPU_RGB565)) return false;
        ++*loaded;
        budget -= bytes;
        next += sizeof(t)+bytes;
        if (!fread(tex->data, bytes, 1, file)) return false;
        C3D_TexFlush(tex);
        C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
        GPU_TEXTURE_WRAP_PARAM wrap = t.light ? GPU_CLAMP_TO_EDGE : GPU_REPEAT;
        C3D_TexSetWrap(tex, wrap, wrap);
    }
    return true;
}

static bool loadModel(FILE *file, Model *m, u32 block) {
    Geometry *g = &m->geo;
    if (fseek(file, offsets[block], SEEK_SET) || !fread(g, sizeof(*g), 1, file) ||
        !g->vertices || g->vertices > 65535 || !g->indices || g->indices > 600000 ||
        !g->parts || g->parts > MAX_PARTS || !g->textures || g->textures > MAX_PARTS ||
        !(g->height > 0 && g->height < 30) || !(g->radius > 0 && g->radius < 30) ||
        !fread(&m->muzzle, sizeof(Point), 1, file)) return false;
    m->parts = malloc(g->parts*sizeof(Part));
    Vertex *vertices = m->mesh.vertices = linearAlloc(g->vertices*sizeof(Vertex));
    m->indices = linearAlloc(g->indices*sizeof(u16));
    m->textures = calloc(g->textures, sizeof(C3D_Tex));
    if (!m->parts || !vertices || !m->indices || !m->textures) return false;
    u32 start = 0;
    for (u32 i = 0; i < g->parts; ++i) {
        Part *p = &m->parts[i];
        if (!fread(p, sizeof(*p), 1, file) || p->diffuse >= g->textures || p->start != start ||
            !p->count || p->count%3 || p->count > g->indices-start) return false;
        start += p->count;
    }
    if (start != g->indices || fread(vertices, sizeof(Vertex), g->vertices, file) != g->vertices ||
        fread(m->indices, sizeof(u16), g->indices, file) != g->indices) return false;
    for (u32 i = 0; i < g->indices; ++i) if (m->indices[i] >= g->vertices) return false;
    GSPGPU_FlushDataCache(m->indices, g->indices*sizeof(u16));
    u32 refs[MAX_PARTS+CLIPS], count = g->textures+CLIPS;
    if (poolBytes && (fread(refs, 4, count, file) != count || ftell(file) != (long)offsets[block+1]))
        return false;
    if (!actorsTextures(file, m->textures, &m->loaded, g->textures, poolBytes ? refs : NULL,
                        1024, 24u*1024*1024)) return false;
    m->bindPose = malloc(g->vertices*sizeof(Point));
    if (!m->bindPose) return false;
    float low = g->height;
    for (u32 i = 0; i < g->vertices; ++i) {
        m->bindPose[i] = vertices[i].pos;
        low = fminf(low, vertices[i].pos.z);
    }
    // Hovering mines and maintenance droids have no geometry near the floor.
    m->aimHeight = .57f*g->height + .43f*fmaxf(0,low);
    for (int i = 0; i < CLIPS; ++i) {
        Clip *c = &m->clips[i];
        if (poolBytes) {
            u32 pos = actorsSharedOffset(refs[g->textures+i], 4);
            if (!pos || fseek(file, pos, SEEK_SET)) return false;
        }
        if (!fread(&c->count, 4, 1, file)) return false;
        if (i == WALKING && !c->count && block != humanIndex) continue;
        if (c->count < 2 || c->count > 20) return false;
        u32 size = c->count*g->vertices*3*sizeof(s16);
        long pos = ftell(file);
        u32 end = poolBytes ? offsets[0] : offsets[block+1];
        if (pos < 0 || size > end || (u32)pos > end-size) return false;
        c->xyz = malloc(size);
        if (!c->xyz || !fread(c->xyz, size, 1, file)) return false;
    }
    return poolBytes || ftell(file) == (long)offsets[block+1];
}

static bool loadAudio(FILE *file) {
    if (fseek(file, offsets[audioBlock], SEEK_SET) || !fread(audio.length, sizeof(audio.length), 1, file)) return false;
    u32 total = 0;
    for (int i = 0; i < CUES; ++i) {
        if (!audio.length[i] || audio.length[i] > 5*22050) return false;
        total += (audio.length[i]+15)&~15u;
    }
    if (sizeof(audio.length)+total*2 != offsets[audioBlock+1]-offsets[audioBlock]) return false;
    audio.pcm = linearAlloc(total*2);
    if (!audio.pcm || !fread(audio.pcm, total*2, 1, file)) return false;
    DSP_FlushDataCache(audio.pcm, total*2);
    s16 *pcm = audio.pcm;
    for (int i = 0; i < CUES; ++i) {
        audio.start[i] = pcm;
        pcm += (audio.length[i]+15)&~15u;
    }
    for (int i = 1; i <= 2; ++i) {
        ndspChnSetFormat(i, NDSP_FORMAT_MONO_PCM16);
        ndspChnSetRate(i, 22050);
        float mix[12] = {.72f, .72f};
        ndspChnSetMix(i, mix);
    }
    return true;
}

void actorsSound(enum Cue cue) {
    if (!audio.pcm) return;
    int channel = cue >= METAL_HIT ? 2 : 1;
    ndspWaveBuf *buf = &audio.wave[channel-1];
    ndspChnWaveBufClear(channel);
    *buf = (ndspWaveBuf){.data_pcm16 = audio.start[cue], .nsamples = audio.length[cue]};
    ndspChnWaveBufAdd(channel, buf);
}

void actorsPause(bool paused) {
    if (audio.pcm) for (int i = 1; i <= 2; ++i) ndspChnSetPaused(i, paused);
}

static bool makeGlow(void) {
    fx.vertices = linearAlloc(MAX_SPRITES*6*sizeof(Vertex));
    if (!fx.vertices || !C3D_TexInit(&fx.glow, 64, 32, GPU_RGB565)) return false;
    // Two Morton-tiled cells: a radial falloff and a soft selection ring.
    u16 *texels = fx.glow.data;
    for (int y = 0; y < 32; ++y) for (int x = 0; x < 32; ++x) {
        int a = 0;
        for (int i = 0; i < 3; ++i) a |= ((x>>i)&1)<<(2*i) | ((y>>i)&1)<<(2*i+1);
        float dx = (x-15.5f)/16, dy = (y-15.5f)/16;
        float d2 = dx*dx+dy*dy;
        float f = fmaxf(0, 1-d2);
        float ring = fmaxf(0, 1-7*fabsf(sqrtf(d2)-.82f));
        int index = ((y>>3)*8+(x>>3))*64+a;
        texels[index] = (u16)(31*f*f)*0x0841;
        texels[index+4*64] = (u16)(31*ring)*0x0841;
    }
    C3D_TexFlush(&fx.glow);
    C3D_TexSetFilter(&fx.glow, GPU_LINEAR, GPU_LINEAR);
    C3D_TexSetWrap(&fx.glow, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    return true;
}

static bool loadActor(FILE *file, const u32 *models, int index) {
    Actor *a = &actors[index];
    u32 id = models[index];
    for (int i = 0; i < index; ++i) {
        if (models[i] != id) continue;
        a->model = actors[i].model;
        a->stream = &a->duplicate;
        size_t bytes = a->model->geo.vertices*sizeof(Vertex);
        a->stream->vertices = linearAlloc(bytes);
        if (!a->stream->vertices) return false;
        memcpy(a->stream->vertices, a->model->mesh.vertices, bytes);
        return true;
    }
    a->model = id == humanIndex ? &humanModel : &a->asset;
    a->stream = &a->model->mesh;
    return id == humanIndex || loadModel(file, a->model, id);
}

bool actorsOpen(const u32 *models, int count, bool sound) {
    if (count < 1 || count > FIELD_MAX) return false;
    for (int i = 0; i < count; ++i) if (models[i] >= stageBase) return false;
    FILE *file = fopen(SCENE_PATH, "rb");
    if (!file) return false;
    if (actorCount) actorsClose();
    bool ok = true;
    while (ok && actorCount < count) {
        ok = loadActor(file, models, actorCount);
        ++actorCount; // Also release partial allocations on failure.
    }
    ok = ok && makeGlow() && (!sound || loadAudio(file));
    fclose(file);
    if (!ok) actorsClose();
    return ok;
}

bool actorsMobile(int index) {
    return index >= 0 && index < actorCount && actors[index].model->clips[WALKING].count != 0;
}

static void pose(const Model *m, Stream *stream, int anim, float time) {
    const Clip *clip = &m->clips[anim];
    bool loop = anim == IDLE || anim == WALKING;
    float key = time*(loop ? clip->count : clip->count-1);
    if (clip == stream->pose && key == stream->sample) return;
    stream->pose = clip;
    stream->sample = key;
    u32 frame = (u32)key, next = frame+1;
    if (next >= clip->count) next = loop ? 0 : frame;
    const s16 *a = clip->xyz + 3*frame*m->geo.vertices, *b = clip->xyz + 3*next*m->geo.vertices;
    float t = (key-frame)/4096, u = 1.f/4096-t;
    for (u32 i = 0; i < m->geo.vertices; ++i, a += 3, b += 3) {
        Point p = m->bindPose[i];
        stream->vertices[i].pos = (Point){p.x+a[0]*u+b[0]*t, p.y+a[1]*u+b[1]*t, p.z+a[2]*u+b[2]*t};
    }
    GSPGPU_FlushDataCache(stream->vertices, m->geo.vertices*sizeof(Vertex));
}

static void bindStream(Vertex *vertices) {
    C3D_BufInfo *buf = C3D_GetBufInfo();
    BufInfo_Init(buf);
    BufInfo_Add(buf, vertices, sizeof(Vertex), 3, 0x210);
}

static void model(const Model *m, const Stream *stream, const C3D_Mtx *matrix, C3D_Tex *shading, int transform) {
    bindStream(stream->vertices);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, transform, matrix);
    C3D_TexBind(1, shading);
    for (u32 i = 0; i < m->geo.parts; ++i) {
        Part *p = &m->parts[i];
        C3D_TexBind(0, &m->textures[p->diffuse]);
        C3D_DrawElements(GPU_TRIANGLES, p->count, C3D_UNSIGNED_SHORT, m->indices+p->start);
    }
}

void actorsStep(float distance, float dt) {
    static float stride, idle;
    stride = fmodf(stride+distance/1.49f,1);
    idle = fmodf(idle+dt*.52f,1);
    pose(&humanModel,&humanModel.mesh,distance > .0001f ? WALKING : IDLE,distance > .0001f ? stride : idle);
}

void actorsPlayer(const C3D_Mtx *vp, const Camera *camera, C3D_Tex *shading, int transform) {
    C3D_Mtx matrix = *vp;
    Mtx_Translate(&matrix,camera->pos.x,camera->pos.y,camera->pos.z,true);
    Mtx_RotateZ(&matrix,-camera->facing,true);
    model(&humanModel,&humanModel.mesh,&matrix,shading,transform);
}

static Point add(Point a, Point b, float t) {
    return (Point){a.x+t*b.x, a.y+t*b.y, a.z+t*b.z};
}

static float unit(float x) { return fminf(1, fmaxf(0, x)); }
static float smooth(float x) { x = unit(x); return x*x*(3-2*x); }

static float dot(Point a, Point b) {
    return a.x*b.x+a.y*b.y+a.z*b.z;
}

static Point cross(Point a, Point b) {
    return (Point){a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x};
}

static Point scaled(Point p, float scale) {
    return (Point){p.x*scale,p.y*scale,p.z*scale};
}

// Use the module camera's basis, including its pitch. The PICA projection
// is quarter-turned, so row 0 describes the 240-pixel screen dimension.
static void cameraAxes(const C3D_Mtx *vp) {
    C3D_FVec w = vp->r[3], vertical = vp->r[0];
    fx.forward = (Point){w.x,w.y,w.z};
    fx.right = scaled((Point){w.y,-w.x,0},1/sqrtf(w.x*w.x+w.y*w.y));
    fx.up = cross(fx.right,fx.forward);
    fx.focal = 120*sqrtf(vertical.x*vertical.x+vertical.y*vertical.y+vertical.z*vertical.z);
}

typedef struct {
    const ActionTrack *action;
    Point foot;
    float radius, reaction;
    bool visible;
} Visual;

static void place(const Formation *f, Visual *v) {
    for (int i = 0; i < f->count; ++i) {
        const ActionTrack *a = &f->action[i];
        const Geometry *g = &actors[i].model->geo;
        v[i] = (Visual){.foot=f->position[i], .radius=fminf(.70f,fmaxf(.23f,g->radius*.69f)),
                        .reaction=HALF_ROUND};
        if (f->health[i] > 0 && a->elapsed >= 0 && a->elapsed < HALF_ROUND &&
            a->target >= 0 && a->target < f->count &&
            (f->health[a->target] > 0 || a->elapsed >= CONTACT_TIME))
            v[i].action = a;
    }
    // Navigation owns root motion. Only animate the very last step into a
    // swing, the weapon's kick and the target's response to a landed blow.
    for (int i = 0; i < f->count; ++i) {
        const ActionTrack *a = v[i].action;
        if (!a || a->move == REPAIR) continue;
        int j = a->target;
        float t = a->elapsed, dt = t-CONTACT_TIME;
        bool landed = a->hit && dt >= 0 && dt < v[j].reaction && f->health[j] > 0;
        if (landed) v[j].reaction = dt;
        Point d = add(f->position[j],f->position[i],-1);
        d.z = 0;
        float distance = sqrtf(dot(d,d));
        if (distance < .001f) continue;
        Point dir = scaled(d,1/distance);
        if (a->ranged) {
            float kick = smooth((t-FIRE_TIME)*22)*(1-smooth((t-.5f)*4));
            v[i].foot = add(v[i].foot,dir,-.07f*kick);
        } else {
            float step = fminf(.23f,fmaxf(0,distance-v[i].radius-v[j].radius)*.45f);
            float strike = smooth((t-.24f)/.38f)*(1-smooth((t-.79f)/.42f));
            v[i].foot = add(v[i].foot,dir,step*strike);
        }
        // Immediate flinch even if the victim is finishing its own swing.
        if (landed && dt < .24f)
            v[j].foot = add(v[j].foot,dir,.065f*(1-smooth(dt/.24f)));
    }
}

static void drawActor(const Formation *f, int i, Visual *v, C3D_Tex *shading, int transform) {
    Actor *actor = &actors[i];
    const Geometry *g = &actor->model->geo;
    bool walking = f->moving[i] && actorsMobile(i);
    if (walking && actor->positioned) {
        Point d = add(f->position[i],actor->previous,-1);
        actor->stride += sqrtf(dot(d,d))/1.49f;
        actor->stride -= floorf(actor->stride);
    }
    actor->previous = f->position[i];
    actor->positioned = true;

    // Avoid skinning off-camera actors, allowing room for weapon reach and falls.
    Point view = add(v->foot,f->eye,-1);
    view.z += .5f*g->height;
    float bound = fmaxf(g->radius+.9f,g->height);
    float far = dot(view,fx.forward)+bound;
    if (far <= 0 || fabsf(dot(view,fx.right)) > bound+200*far/fx.focal ||
                    fabsf(dot(view,fx.up)) > bound+120*far/fx.focal) return;
    v->visible = true;
    const ActionTrack *a = v->action;
    int clip;
    float phase;
    if (f->health[i] <= 0) {
        clip = DOWN;
        phase = unit(f->fallen[i]/FALL_TIME);
    } else if (a && a->move != REPAIR && a->elapsed < 1.30f &&
               (a->elapsed < CONTACT_TIME+.08f || v->reaction >= .73f)) {
        // Keep the fire and strike keys intact even on simultaneous contacts.
        clip = ATTACKING;
        phase = a->elapsed/1.30f;
    } else if (v->reaction < .73f) {
        clip = HURT;
        phase = v->reaction/.73f;
    } else if (walking) {
        clip = WALKING;
        phase = actor->stride;
    } else {
        clip = IDLE;
        float idle = f->clock*.52f+.37f*i;
        phase = idle-floorf(idle);
    }
    pose(actor->model,actor->stream,clip,phase);
    C3D_Mtx matrix = f->vp;
    Mtx_Translate(&matrix,v->foot.x,v->foot.y,v->foot.z,true);
    Mtx_RotateZ(&matrix,f->yaw[i],true);
    model(actor->model,actor->stream,&matrix,shading,transform);
}

// All effects use distinct ranges in one linear buffer until the GPU fence.
enum Cell { GLOW, SOLID, RING };
static void quad(Point center, Point x, Point y, enum Cell cell) {
    static const s8 corners[6][2] = {{-1,-1},{1,-1},{1,1},{1,1},{-1,1},{-1,-1}};
    float u = cell == RING ? .75f : .25f, span = cell == SOLID ? 0 : .5f;
    for (int i = 0; i < 6; ++i) {
        float a = corners[i][0], b = corners[i][1];
        fx.vertices[fx.count++] = (Vertex){add(add(center,x,a),y,b), {u+a*span*.5f,.5f+b*span}, {0,0}};
    }
}

static void sprite(Point p, float w, float h, enum Cell cell) {
    quad(p, scaled(fx.right,w), scaled(fx.up,h), cell);
}

static void color(int start, u32 tint) {
    if (fx.count == start) return;
    C3D_TexEnvColor(C3D_GetTexEnv(0), tint);
    C3D_DrawArrays(GPU_TRIANGLES, start, fx.count-start);
}

static void shot(const Formation *f, int i, const Visual *v, Point target) {
    const ActionTrack *a = v->action;
    float t = a->elapsed-FIRE_TIME;
    if (t < 0 || t > CONTACT_TIME-FIRE_TIME) return;
    const Model *m = actors[i].model;
    Point hook = m->muzzle;
    if (hook.z <= .01f) hook = (Point){0,v->radius,m->aimHeight};
    float s = sinf(f->yaw[i]), c = cosf(f->yaw[i]);
    Point from = add(v->foot,(Point){c*hook.x-s*hook.y,s*hook.x+c*hook.y,hook.z},1);
    u32 tint = a->move == POWER ? 0xff20baff : i < f->allies ? 0xffffe038 : 0xff1848ff;
    float power = a->move == POWER ? 1.55f : 1;
    int first = fx.count;
    if (t < .18f) {
        float r = (.18f-t)*1.8f*power;
        sprite(from,r,r,GLOW);
        sprite(from,r*.45f,r*1.6f,GLOW);
    }
    Point path = add(target,from,-1);
    float travel = t/(CONTACT_TIME-FIRE_TIME);
    Point head = add(from,path,travel);
    Point half = scaled(path,.5f*fminf(travel,.34f));
    Point center = add(head,half,-1);
    // A ribbon perpendicular to both the sight line and the trajectory
    // stays visible when firing over the controlled character's shoulder.
    Point side = cross(path,add(f->eye,center,-1));
    float length2 = dot(side,side);
    side = length2 > 1e-6f ? scaled(side,1/sqrtf(length2)) : fx.right;
    sprite(head,.10f*power,.10f*power,GLOW);
    quad(center,half,scaled(side,.105f*power),GLOW);
    color(first,tint);
    quad(center,half,scaled(side,.032f*power),GLOW);
    color(fx.count-6,0xffffffff);
}

static void impact(const ActionTrack *a, Point pos, float ground, bool dead) {
    float dt = a->elapsed-CONTACT_TIME;
    bool repair = a->move == REPAIR;
    if (dt < 0 || dt >= .62f || (!a->hit && !repair)) return;
    float scale = a->critical || dead ? 1.45f : 1;
    int first = fx.count;
    if (dt < .28f) {
        float r = (.28f-dt)*2.1f*scale;
        sprite(pos,r,r,GLOW);
        sprite(pos,r*1.45f,r*.32f,GLOW);
    }
    for (int i = 0; i < SPARKS; ++i) {
        float t = dt*(1+(i%5)*.24f);
        if (t >= .62f) continue;
        float angle = 2.4f*i, x = cosf(angle), y = sinf(angle);
        Point velocity = add(scaled(fx.right,1.3f*x),fx.forward,-.5f+.18f*(i%4));
        velocity.z += 1.9f*y+.8f;
        if (repair) velocity = (Point){.48f*x,.48f*y,1.5f};
        Point p = add(pos,velocity,t*scale);
        if (!repair) p.z -= 3.2f*t*t;
        if (p.z < ground) continue;
        float r = (.62f-t)*.085f;
        quad(p,scaled(velocity,r),scaled(fx.right,r*.64f),GLOW);
    }
    color(first,repair ? 0xff60ff50 : 0xff57ceff);
}

static void effects(const Formation *f, int i, const Visual *vis) {
    const Visual *v = &vis[i];
    const ActionTrack *a = v->action;
    if (!a) return;
    bool repair = a->move == REPAIR;
    int j = a->target;
    Point target = vis[j].foot;
    target.z += actors[j].model->aimHeight;
    if (!repair && a->ranged) {
        Point aim = target;
        if (!a->hit) aim.z = vis[j].foot.z + actors[j].model->geo.height + .23f;
        shot(f,i,v,aim);
    }
    if (vis[j].visible) {
        // Put the burst on the visible surface, not inside the opaque hull.
        target = add(target,fx.forward,-vis[j].radius*.8f);
        impact(a,target,vis[j].foot.z,f->health[j] <= 0);
    }
}

enum { SELECTED_COLOR = 0xffffec34, TARGET_COLOR = 0xff3434ff };
typedef struct { float x, y, half; } Label;

static void meter(const Formation *f, int i, Point p, Label *labels, int *count) {
    p.z += actors[i].model->geo.height+.16f;
    Point delta = add(p,f->eye,-1);
    float depth = dot(delta,fx.forward);
    if (depth < .25f) return;
    float pixel = depth/fx.focal;
    float x = dot(delta,fx.right)/pixel, y = dot(delta,fx.up)/pixel;
    if (fabsf(x) >= 200 || fabsf(y) >= 120) return;
    float half = fminf(21,fmaxf(11,.35f/pixel));
    // Stack nearby labels without disabling the room's depth test.
    float edge = 197-half;
    float column = fmaxf(-edge,fminf(x,edge));
    float row = fmaxf(-115,fminf(y,111));
    for (int attempt = 0; attempt < *count; ++attempt) {
        int k = 0;
        while (k < *count && (fabsf(column-labels[k].x) > half+labels[k].half+6 ||
                              fabsf(row-labels[k].y) >= 11)) ++k;
        if (k == *count) break;
        row = labels[k].y+(y > 0 ? -11 : 11);
    }
    labels[(*count)++] = (Label){column,row,half};
    p = add(add(p,fx.right,(column-x)*pixel),fx.up,(row-y)*pixel);
    float h = f->health[i], width = half*pixel;
    sprite(p,width+pixel,2.5f*pixel,SOLID);
    color(fx.count-6,0xff121211);
    int first = fx.count;
    sprite(add(p,fx.right,-width*(1-h)),width*h,1.5f*pixel,SOLID);
    u32 tint = i < f->allies ? 0xffbaff63 : 0xff5960ef;
    if (i == f->selected) {
        tint = SELECTED_COLOR;
        Point tip = add(p,fx.up,4*pixel);
        for (int side = -1; side <= 1; side += 2) {
            Point edge = add(scaled(fx.right,side*3*pixel),fx.up,2*pixel);
            quad(add(tip,edge,.5f),scaled(edge,.5f),scaled(fx.up,pixel),SOLID);
        }
    } else if (i == f->target) {
        tint = TARGET_COLOR;
        for (int side = -1; side <= 1; side += 2)
            sprite(add(p,fx.right,side*(width+2*pixel)),pixel,4*pixel,SOLID);
    }
    color(first,tint);
}

void actorsDraw(const Formation *f, C3D_Tex *shading, int transform) {
    Visual vis[FIELD_MAX];
    cameraAxes(&f->vp);
    place(f,vis);
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
    C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
    C3D_CullFace(GPU_CULL_BACK_CCW);
    for (int i = 0; i < f->count; ++i) drawActor(f,i,&vis[i],shading,transform);

    fx.count = 0;
    bindStream(fx.vertices);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,transform,&f->vp);
    C3D_TexBind(0,&fx.glow);
    C3D_TexEnvSrc(C3D_GetTexEnv(0),C3D_Both,GPU_TEXTURE0,GPU_CONSTANT,0);
    C3D_CullFace(GPU_CULL_NONE);
    C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_COLOR);
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ZERO,GPU_ONE_MINUS_SRC_COLOR,GPU_ONE,GPU_ZERO);
    for (int i = 0; i < f->count; ++i) {
        if (!vis[i].visible) continue;
        Point p = vis[i].foot;
        p.z += .022f;
        float r = vis[i].radius+.23f;
        quad(p,(Point){r,0,0},(Point){0,r,0},GLOW);
    }
    color(0,0xffb0b0b0);
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ONE,GPU_ONE,GPU_ZERO);
    for (int i = 0; i < f->count; ++i) {
        if (vis[i].visible && f->health[i] > 0 && (i == f->selected || i == f->target)) {
            Point p = vis[i].foot;
            p.z += .035f;
            float r = vis[i].radius+.24f;
            quad(p,(Point){r,0,0},(Point){0,r,0},RING);
            color(fx.count-6,i == f->selected ? SELECTED_COLOR : TARGET_COLOR);
        }
        effects(f,i,vis);
    }
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
    Label labels[FIELD_MAX];
    int count = 0;
    for (int i = 0; i < f->count; ++i)
        if (vis[i].visible && f->health[i] > 0) meter(f,i,vis[i].foot,labels,&count);
    if (fx.count) GSPGPU_FlushDataCache(fx.vertices,fx.count*sizeof(Vertex));
    // DrawArrays consumed the dirty flag. Reacquire the stage or the last
    // health bar tint will replace lighting on the next frame.
    C3D_TexEnvSrc(C3D_GetTexEnv(0),C3D_Both,GPU_TEXTURE0,GPU_TEXTURE1,0);
    C3D_CullFace(GPU_CULL_BACK_CCW);
    C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
}
