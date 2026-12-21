#include "swoop.h"
#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef __3DS__
#include "sector.h"
#include "ui.h"
#define gpuAlloc linearAlloc
#define gpuFree linearFree
#else
#define gpuAlloc malloc
#define gpuFree free
typedef struct { float x, y, z; } Point;
typedef struct { Point pos; float uv[2], light[2]; } Vertex;
#endif

typedef struct {
    uint32_t text, road, objects, keys, faces, images, groups, vertices, indices, hp;
    float fov, lateral, movement, radius, invincibility, center, halfHeight;
    Point eye;
    float finish, width, offset, ceiling, shift[5], accel[5], cap[5];
} Track;
typedef struct { float at; Point p; } Key;
typedef struct { Point a, b, c; } Face;
enum Kind { PAD, MINE, VEHICLE, BARRIER, FORCE_LEFT, FORCE_RIGHT, FORCE_UP, FORCE_DOWN, EVENT, BONUS };
typedef struct {
    uint32_t kind, model, key, keys, face, faces;
    float radius, pitch, yaw;
    Point low, high;
} Object;
typedef struct { uint32_t model, widget, texture, vertex, vertices, index, indices; } Group;
typedef struct {
#ifdef __3DS__
    C3D_Tex tex;
#endif
    bool additive;
} Image;
_Static_assert(sizeof(Track) == 156 && sizeof(Object) == 60 && sizeof(Key) == 16 &&
               sizeof(Face) == 36 && sizeof(Group) == 28 && sizeof(Vertex) == 28, "SWP1 layout");

enum { BIKE = 1, DASH = 2, DNF = 359999 };
static struct {
    Track track;
    char id[8], *title, *module, *waypoint;
    Object *objects;
    Key *keys;
    Face *faces;
    Image *images;
    Group *groups;
    Vertex *vertices;
    uint16_t *indices;
    uint32_t loaded;
    float *contact;
    float pending, x, y, height, vx, vz, speed, acceleration, boost, damage, immunity, shiftFlash;
    int gear, hp, meter, ticks, finishTicks;
    bool quit, forfeit, ended;
    uint32_t time;
} race;

void swoopClose(void) {
#ifdef __3DS__
    for (uint32_t i = 0; i < race.loaded; ++i) C3D_TexDelete(&race.images[i].tex);
#endif
    if (race.vertices) gpuFree(race.vertices);
    if (race.indices) gpuFree(race.indices);
    free(race.groups);
    free(race.images);
    free(race.faces);
    free(race.keys);
    free(race.objects);
    free(race.contact);
    free(race.title);
    memset(&race, 0, sizeof(race));
}

typedef struct { FILE *file; uint32_t left; } Reader;
static bool take(Reader *r, void *p, size_t bytes) {
    if (!p || bytes > r->left || fread(p, 1, bytes, r->file) != bytes) return false;
    r->left -= bytes;
    return true;
}

static bool loadImage(Reader *r, Image *image) {
    struct { uint32_t additive; uint16_t w, h, light, alpha; } t;
    if (!take(r, &t, sizeof(t)) || t.w < 8 || t.w > 1024 || t.h < 8 || t.h > 1024 ||
        (t.w & (t.w-1)) || (t.h & (t.h-1))) return false;
    image->additive = t.additive;
#ifdef __3DS__
    C3D_Tex *tex = &image->tex;
    if (!C3D_TexInit(tex, t.w, t.h, t.alpha ? GPU_RGBA5551 : GPU_RGB565)) return false;
    ++race.loaded;
    if (!take(r, tex->data, tex->size)) return false;
    C3D_TexFlush(tex);
    C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
    C3D_TexSetWrap(tex, GPU_REPEAT, GPU_REPEAT);
#else
    uint32_t bytes = t.w*t.h*2u;
    if (bytes > r->left || fseek(r->file, bytes, SEEK_CUR)) return false;
    r->left -= bytes;
#endif
    return true;
}

static bool loadTrack(Reader r) {
    Track *t = &race.track;
    if (!take(&r, t, sizeof(*t)) || !t->text || t->road < 2 || t->keys < t->road ||
        !t->objects || !t->faces || !t->images || !t->vertices || !t->groups || !t->indices ||
        !t->hp || t->hp > INT_MAX || !(t->width > 0 && t->ceiling > 0 && t->radius > 0 && t->halfHeight > 0)) return false;
    uint64_t bytes = t->text + (uint64_t)t->objects*sizeof(Object) + (uint64_t)t->keys*sizeof(Key) +
                     (uint64_t)t->faces*sizeof(Face) + (uint64_t)t->images*(12+8*8*2) +
                     (uint64_t)t->groups*sizeof(Group) + (uint64_t)t->vertices*sizeof(Vertex) +
                     (uint64_t)t->indices*sizeof(uint16_t);
    if (bytes > r.left) return false;
    race.title = malloc(t->text);
    if (!take(&r, race.title, t->text) || race.title[t->text-1]) return false;
    char *end = race.title + t->text;
    race.module = race.title + strlen(race.title)+1;
    if (race.module == end || strlen(race.module) != 6) return false;
    race.waypoint = race.module+7;
    if (race.waypoint == end || !*race.waypoint) return false;
    race.objects = malloc(t->objects*sizeof(Object));
    race.contact = calloc(t->objects, sizeof(float));
    race.keys = malloc(t->keys*sizeof(Key));
    race.faces = malloc(t->faces*sizeof(Face));
    if (!race.contact || !take(&r, race.objects, t->objects*sizeof(Object)) ||
        !take(&r, race.keys, t->keys*sizeof(Key)) || !take(&r, race.faces, t->faces*sizeof(Face))) return false;
    for (uint32_t i = 0; i < t->objects; ++i) {
        const Object *o = &race.objects[i];
        if (o->kind > BONUS || o->key > t->keys || o->keys > t->keys-o->key ||
            o->face > t->faces || o->faces > t->faces-o->face ||
            (!o->faces && !o->keys) || (o->model && !o->keys)) return false;
    }
    race.images = calloc(t->images, sizeof(Image));
    if (!race.images) return false;
    for (uint32_t i = 0; i < t->images; ++i)
        if (!loadImage(&r, &race.images[i])) return false;
    race.groups = malloc(t->groups*sizeof(Group));
    race.vertices = gpuAlloc(t->vertices*sizeof(Vertex));
    race.indices = gpuAlloc(t->indices*sizeof(uint16_t));
    if (!take(&r, race.groups, t->groups*sizeof(Group)) || !take(&r, race.vertices, t->vertices*sizeof(Vertex)) ||
        !take(&r, race.indices, t->indices*sizeof(uint16_t)) || r.left) return false;
    for (uint32_t i = 0; i < t->groups; ++i) {
        const Group *g = &race.groups[i];
        if (g->texture >= t->images || g->vertex >= t->vertices || g->vertices > t->vertices-g->vertex ||
            g->index >= t->indices || g->indices > t->indices-g->index || g->indices%3) return false;
        for (uint32_t k = 0; k < g->indices; ++k)
            if (race.indices[g->index+k] >= g->vertices) return false;
    }
#ifdef __3DS__
    GSPGPU_FlushDataCache(race.vertices, t->vertices*sizeof(Vertex));
    GSPGPU_FlushDataCache(race.indices, t->indices*sizeof(uint16_t));
#endif
    race.hp = (int)t->hp;
    race.ticks = -5*120;
    race.y = race.keys[0].p.y;
    return race.y < t->finish && t->finish <= race.keys[t->road-1].p.y;
}

bool swoopOpen(FILE *file, uint32_t length, const char *module) {
    swoopClose();
    long start = ftell(file);
    struct { char magic[4]; uint32_t count; } header;
    Reader r = {file, length};
    if (start < 0 || !take(&r, &header, sizeof(header)) || memcmp(header.magic, "SWP1", 4) ||
        header.count > r.left/16 || strlen(module) != 6) return false;
    char id[8] = {0};
    for (int i = 0; i < 6; ++i) id[i] = (char)tolower((unsigned char)module[i]);
    for (uint32_t i = 0; i < header.count; ++i) {
        struct { char id[8]; uint32_t offset, size; } entry;
        if (!take(&r, &entry, sizeof(entry))) return false;
        if (memcmp(id, entry.id, sizeof(id))) continue;
        if (entry.offset > length || entry.size > length-entry.offset || entry.offset > (unsigned long)(LONG_MAX-start) ||
            fseek(file, start+(long)entry.offset, SEEK_SET)) return false;
        if (!loadTrack((Reader){file, entry.size})) {
            swoopClose();
            return false;
        }
        memcpy(race.id, id, sizeof(id));
        return true;
    }
    return false;
}

static float clamp(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
static Point sub(Point a, Point b) { return (Point){a.x-b.x, a.y-b.y, a.z-b.z}; }
static Point addScaled(Point a, Point b, float t) { return (Point){a.x+t*b.x, a.y+t*b.y, a.z+t*b.z}; }
static float dot(Point a, Point b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
static Point cross(Point a, Point b) {
    return (Point){a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x};
}

static Point sample(const Key *keys, uint32_t count, float at) {
    uint32_t i = 0, j = count-1;
    if (at <= keys[i].at) return keys[i].p;
    if (at >= keys[j].at) return keys[j].p;
    while (j-i > 1) {
        uint32_t m = i+(j-i)/2;
        if (at < keys[m].at) j = m;
        else i = m;
    }
    float t = (at-keys[i].at)/(keys[j].at-keys[i].at);
    return addScaled(keys[i].p, sub(keys[j].p, keys[i].p), t);
}

static Point road(float y) { return sample(race.keys, race.track.road, y); }
static float clockSeconds(void) { return (race.ticks + 5*120 + race.finishTicks)*(1.0f/120); }
static Point position(uint32_t i) {
    const Object *o = &race.objects[i];
    const Key *k = &race.keys[o->key];
    if (o->keys == 1) return k->p;
    float t = clockSeconds();
    if (o->kind == EVENT) t = race.contact[i] ? t-race.contact[i] : 0;
    else if (t > k[o->keys-1].at) t = fmodf(t, k[o->keys-1].at);
    return sample(k, o->keys, t);
}

// Transform into the bike ellipsoid's unit space. A bounding box alone
// seals the openings under the rotated rock arches on Onderon.
static bool hitsFace(Point p, const Face *f, float radius2, float scale) {
    Point edge = sub(f->b, f->a), side = sub(f->c, f->a), rel = sub(p, f->a);
    edge.z *= scale;
    side.z *= scale;
    rel.z *= scale;
    Point n = cross(edge, side);
    float n2 = dot(n, n), d = dot(n, rel);
    if (n2 == 0 || d*d > radius2*n2) return false;
    Point a = f->a;
    bool inside = true;
    for (int i = 0; i < 3; ++i) {
        Point b = i == 0 ? f->b : i == 1 ? f->c : f->a;
        Point v = sub(p, a);
        edge = sub(b, a);
        v.z *= scale;
        edge.z *= scale;
        if (dot(cross(edge, v), n) < 0) {
            inside = false;
            Point nearest = addScaled(v, edge, -clamp(dot(v, edge)/dot(edge, edge), 0, 1));
            if (dot(nearest, nearest) <= radius2) return true;
        }
        a = b;
    }
    return inside;
}

static bool hit(uint32_t i, Point p) {
    const Object *o = &race.objects[i];
    float r = race.track.radius;
    if (o->faces) {
        float half = race.track.halfHeight;
        if (p.y+r < o->low.y || p.y-r > o->high.y || p.x+r < o->low.x || p.x-r > o->high.x ||
            p.z+half < o->low.z || p.z-half > o->high.z) return false;
        for (uint32_t j = 0; j < o->faces; ++j)
            if (hitsFace(p, &race.faces[o->face+j], r*r, r/half)) return true;
        return false;
    }
    r += o->radius;
    if (p.y+r+10 < o->low.y || p.y-r-12 > o->high.y) return false;
    Point delta = sub(p, position(i));
    if (o->kind == PAD) {
        // Unlike mines the pads have a long ground trigger, following the
        // inclined surface rather than a sphere at the buried model pivot.
        float above = delta.z-delta.y*tanf(o->pitch);
        return fabsf(delta.x) <= r && delta.y >= -8 && delta.y <= 11 && above >= -1 && above <= 5;
    }
    return dot(delta, delta) <= r*r;
}

static void selectGear(int gear) {
    race.gear = gear;
    race.acceleration = gear ? race.track.accel[gear-1] : 0;
}

static void impact(uint32_t i, Point p) {
    const Object *o = &race.objects[i];
    // Pickups and mines are consumed. Solid hitbumps remain on the course
    // if the rider backs up and takes another run at the same obstacle.
    if (o->kind != BARRIER) race.contact[i] = clockSeconds();
    switch (o->kind) {
        case EVENT: return;
        case FORCE_LEFT: race.vx -= 30; return;
        case FORCE_RIGHT: race.vx += 30; return;
        case FORCE_DOWN: race.vz -= 30; return;
        case FORCE_UP: race.vz += 30; return;
    }
    if (race.immunity > 0 || !race.gear) return;
    if (o->kind == PAD || o->kind == BONUS) {
        race.acceleration *= 1.10f;
        race.speed *= 1.05f;
        race.boost = .67f;
        return;
    }
    race.damage = .55f;
    race.boost = 0;
    if (o->kind == MINE || o->kind == VEHICLE) {
        race.hp -= 100;
        selectGear(race.gear > 2 ? race.gear-2 : 1);
        race.speed = fminf(race.speed, race.track.shift[race.gear-1]);
        race.immunity = 1;
    } else {
        race.immunity = race.track.invincibility;
        float dx = p.x-(o->low.x+o->high.x)*.5f;
        float dy = p.y-(o->low.y+o->high.y)*.5f;
        float force = clamp(.35f*race.speed, 10, 50);
        if (race.track.width < 20 && fabsf(dx) > fabsf(dy)) {
            race.hp -= 25;
            race.vx = copysignf(force, dx);
        } else {
            race.hp -= 50;
            race.speed = -force;
            selectGear(0);
        }
    }
    if (race.hp < 0) race.hp = 0;
}

static void finish(bool forfeit) {
    race.ended = true;
    race.forfeit = forfeit;
    race.quit = false;
    if (forfeit || !race.hp) race.time = DNF;
}

static void tick(float steer) {
    const Track *t = &race.track;
    const float dt = 1.0f/120;
    if (race.ended) {
        ++race.finishTicks;
        race.speed = fmaxf(0, race.speed-dt*240);
        race.y = fminf(race.y+race.speed*dt, race.keys[t->road-1].at);
        race.height = fmaxf(0, race.height-12*dt);
        return;
    }
    if (++race.ticks <= 0) return;
    race.damage = fmaxf(0, race.damage-dt);
    race.boost = fmaxf(0, race.boost-dt);
    race.immunity = fmaxf(0, race.immunity-dt);
    race.shiftFlash = fmaxf(0, race.shiftFlash-dt);
    float prevY = race.y;
    if (race.speed < 0) race.speed = fminf(0, race.speed+60*dt);
    else if (race.gear) race.speed = fminf(t->cap[race.gear-1], race.speed+race.acceleration*dt);
    race.y = fmaxf(race.keys->at, race.y+race.speed*dt);
    // Inertial steering. A released pad brakes the lateral motion rather
    // than snapping the bike back to the middle of the lane.
    float limit = fminf(t->movement, 18+fabsf(race.speed)*.18f);
    float thrust = fminf(t->lateral, 55+fabsf(race.speed));
    if (race.gear || race.speed) race.vx += clamp(steer*limit-race.vx, -thrust*dt, thrust*dt);
    race.x += race.vx*dt;
    if (fabsf(race.x) >= t->width) {
        race.x = copysignf(t->width, race.x);
        race.vx *= -.25f;
    }
    if (race.height || race.vz) {
        race.vz -= 64*dt;
        race.height += race.vz*dt;
        if (race.height >= t->ceiling) { race.height = t->ceiling; race.vz = 0; }
        if (race.height <= 0) race.height = race.vz = 0;
    }
    Point p = road(race.y);
    p.x += race.x;
    p.z += race.height+t->center;
    if (race.speed > 0) {
        for (uint32_t i = 0; i < t->objects; ++i)
            if (!race.contact[i] && hit(i, p)) impact(i, p);
    }
    if (race.gear) {
        float base = race.gear > 1 ? t->shift[race.gear-2] : 0;
        float ratio = (race.speed-base)/(t->shift[race.gear-1]-base);
        race.meter = (int)clamp(8*ratio, 0, race.gear == 5 ? 8 : 9);
    } else race.meter = 0;
    race.time = (uint32_t)race.ticks*5/6;
    if (race.y >= t->finish) {
        float fraction = (t->finish-prevY)/(race.y-prevY);
        race.time = (uint32_t)((race.ticks-1+fraction)*(100.0f/120));
        finish(false);
    } else if (!race.hp || race.time >= DNF) finish(false);
}

bool swoopStep(float dt, float steer, bool shift, bool jump, bool pause) {
    if (race.quit) {
        if (shift) { finish(true); return true; }
        if (jump || pause) race.quit = false;
        return false;
    }
    if (!race.ended) {
        if (pause) { race.quit = true; return false; }
        if (shift && race.ticks >= 0 && race.gear < 5 && race.speed >= 0 &&
            (!race.gear || race.speed > race.track.shift[race.gear-1])) {
            if (race.y == race.keys[0].at) race.y += race.track.offset;
            selectGear(race.gear+1);
            race.shiftFlash = .25f;
        }
        if (jump && race.gear && !race.height && !race.vz) race.vz = 30;
    } else if (shift && race.finishTicks >= 72) return true;
    // Substeps prevent tunnelling past thin gates even at 420 units/s. The
    // countdown and result timer are independent of the display frame rate.
    race.pending += dt*120;
    while (race.pending >= 1 && race.finishTicks < 360) {
        tick(clamp(steer, -1, 1));
        race.pending -= 1;
    }
    return race.finishTicks >= 360;
}

SwoopResult swoopResult(void) {
    return (SwoopResult){race.module, race.waypoint, race.forfeit, race.time};
}

void swoopApply(void (*setNumber)(const char *, int), void (*setBoolean)(const char *, bool)) {
    // The hub OnEnter scripts compare the three time fields, maintain the
    // records and champions and start the announcer conversation themselves.
    const char *suffix[] = {"MIN", "SEC", "MSEC"};
    uint32_t parts[] = {race.time/6000, race.time/100%60, race.time%100};
    char name[24];
    for (int i = 0; i < 3; ++i) {
        snprintf(name, sizeof(name), "%s_SWOOP_%s", race.id, suffix[i]);
        for (int k = 0; k < 6; ++k) name[k] = (char)toupper((unsigned char)name[k]);
        setNumber(name, (int)parts[i]);
    }
    setNumber("MIN_RACE_GEAR", 6);
    setNumber("MIN_RACE_LAP", 0);
    setNumber("MIN_TENTH_GEAR", race.meter);
    setBoolean("GBL_QUIT_SWOOP", false);
    setBoolean("FORFEIT_SWOOPRACE", race.forfeit);
}

#ifdef __3DS__
bool swoopUpdate(uint32_t down, uint32_t held, float dt) {
    circlePosition c;
    hidCircleRead(&c);
    float steer = copysignf(fmaxf(0, abs(c.dx)-18)/125, c.dx);
    if (held & (KEY_DLEFT | KEY_DRIGHT)) steer = !!(held & KEY_DRIGHT)-!!(held & KEY_DLEFT);
    return swoopStep(dt, steer, down & (KEY_A | KEY_R), down & (KEY_B | KEY_L), down & KEY_START);
}

static bool visible(uint32_t id) {
    if (!id) return true;
    if (id <= 60) {
        const unsigned places[] = {1, 10, 100, 1000, 6000, 60000};
        unsigned digit = (id-1)/10;
        return (race.time/places[digit])%(digit == 3 ? 6 : 10) == (id-1)%10;
    }
    if (id <= 66) return id == 61u+race.gear;
    if (id <= 76) return id <= 67u+race.meter;
    if (id <= 79) return race.ticks < 90 && id == (race.ticks < -120 ? 77u : race.ticks < 0 ? 78u : 79u);
    if (id == 80) return race.damage > 0;
    return race.speed > 0;
}

static void modelDraw(uint32_t model, const C3D_Mtx *matrix, int transform, bool overlay) {
    for (int pass = 0; pass <= 1; ++pass) {
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, pass ? GPU_ONE : GPU_ZERO, GPU_ONE, GPU_ZERO);
        C3D_DepthTest(true, overlay ? GPU_ALWAYS : GPU_GEQUAL, overlay || pass ? GPU_WRITE_COLOR : GPU_WRITE_ALL);
        for (uint32_t i = 0; i < race.track.groups; ++i) {
            const Group *g = &race.groups[i];
            if (g->model != model) continue;
            Image *image = &race.images[g->texture];
            if (image->additive != pass || !visible(g->widget)) continue;
            C3D_Mtx matrixJet;
            const C3D_Mtx *m = matrix;
            if (g->widget == 81 && model == BIKE) {
                matrixJet = *matrix;
                Mtx_Scale(&matrixJet, 1, .75f+.06f*race.gear+race.boost+.05f*sinf(clockSeconds()*59), 1);
                m = &matrixJet;
            }
            C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, transform, m);
            C3D_BufInfo *buf = C3D_GetBufInfo();
            BufInfo_Init(buf);
            BufInfo_Add(buf, race.vertices+g->vertex, sizeof(Vertex), 3, 0x210);
            C3D_TexBind(0, &image->tex);
            C3D_DrawElements(GPU_TRIANGLES, g->indices, C3D_UNSIGNED_SHORT, race.indices+g->index);
        }
    }
}

void swoopDraw(C3D_Tex *shading, int transform) {
    const Track *t = &race.track;
    float time = clockSeconds();
    Point p = road(race.y);
    p.x += race.x;
    float slope = (road(race.y+6).z-road(race.y-6).z)/12;
    float chase = -t->eye.y*1.6f+race.boost;
    Point eye = {p.x-race.vx*.04f+race.damage*sinf(time*55), p.y-chase,
                 p.z+t->eye.z*1.9f+race.height*.60f-slope*chase};
    Point aim = road(race.y+17);
    aim.x += race.x;
    aim.z += 1+race.height*.35f;
    C3D_Mtx view, projection, vp;
    Mtx_LookAt(&view, FVec3_New(eye.x, eye.y, eye.z), FVec3_New(aim.x, aim.y, aim.z), FVec3_New(0,0,1), false);
    Mtx_PerspTilt(&projection, C3D_AngleFromDegrees(t->fov+race.boost*8), C3D_AspectRatioTop, .25f, 1600, false);
    Mtx_Multiply(&vp, &projection, &view);
    sectorDraw(&vp, eye, p, shading, transform);
    C3D_TexBind(1, shading);
    C3D_Mtx bike = vp;
    Mtx_Translate(&bike, p.x, p.y, p.z+race.height+.06f*sinf(time*8), true);
    Mtx_RotateZ(&bike, -.004f*race.vx, true);
    Mtx_RotateX(&bike, atanf(slope)+.005f*race.vz+race.shiftFlash*.2f, true);
    Mtx_RotateY(&bike, .008f*race.vx+race.damage*.22f*sinf(time*36), true);
    modelDraw(BIKE, &bike, transform, false);
    for (uint32_t i = 0; i < t->objects; ++i) {
        const Object *o = &race.objects[i];
        if (!o->model || (o->kind != EVENT && race.contact[i])) continue;
        Point at = position(i);
        if (o->kind != EVENT && (at.y < eye.y-12 || at.y > p.y+350)) continue;
        C3D_Mtx m = vp;
        Mtx_Translate(&m, at.x, at.y, at.z, true);
        if (o->kind == MINE) Mtx_RotateZ(&m, time*1.9f, true);
        else if (o->yaw) Mtx_RotateZ(&m, o->yaw, true);
        if (o->pitch) Mtx_RotateX(&m, o->pitch, true);
        modelDraw(o->model, &m, transform, false);
    }
    // The PC dashboard has its own camera-space animation and depth range.
    Mtx_PerspTilt(&projection, C3D_AngleFromDegrees(59), C3D_AspectRatioTop, .1f, 10, false);
    C3D_CullFace(GPU_CULL_NONE);
    modelDraw(DASH, &projection, transform, true);
    C3D_CullFace(GPU_CULL_BACK_CCW);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
}

void swoopHUD(void) {
    const Track *t = &race.track;
    const uint16_t red = 0xfaca;
    char line[64];
    uiRect(6, 6, 308, 228, 0x0144);
    uiRect(8, 8, 304, 224, 0x0082);
    uiCenter(160, 14, race.title, MINT);
    snprintf(line, sizeof(line), "%02u:%02u.%02u   /   %4d m", (unsigned)(race.time/6000),
             (unsigned)(race.time/100%60), (unsigned)(race.time%100), (int)fmaxf(0, t->finish-race.y));
    uiCenter(160, 36, line, PALE);
    uiRect(23, 55, 274, 4, 0x19e8);
    uiRect(23, 55, (int)(274*clamp((race.y-race.keys[0].at)/(t->finish-race.keys[0].at), 0, 1)), 4, MINT);
    snprintf(line, sizeof(line), "%3d km/h    GEAR %d    HULL %d%%", (int)fmaxf(0, 3.6f*race.speed),
             race.gear, (int)(race.hp*100/t->hp));
    uiCenter(160, 68, line, race.hp < 150 ? red : PALE);
    for (int i = 0; i < 10; ++i)
        uiRect(26+i*27, 88, 24, 9, race.gear && i <= race.meter ? (i >= 8 ? GOLD : MINT) : 0x19e8);
    const char *message;
    if (race.quit) message = "Forfeit this race?";
    else if (race.ended) message = race.time == DNF ? "Did not finish" : "Finish";
    else if (race.ticks < 0) message = race.ticks < -240 ? "3" : race.ticks < -120 ? "2" : "1";
    else if (!race.gear) message = race.speed < 0 ? "Impact!" : "A  Launch";
    else if (race.gear < 5 && race.meter >= 8) message = "A  Shift now!";
    else message = race.damage > 0 ? "Damage" : race.boost > 0 ? "Boost" : race.height ? "Airborne" : "Racing";
    uiCenter(160, 107, message, GOLD);
    if (race.quit || race.ended) {
        uiCenter(160, 158, race.quit ? "A  Forfeit     B  Resume" : "A  Return", PALE);
        return;
    }
    // Short-range scanner: red obstacles, mint accelerator pads and yellow
    // lateral/updraft fields, all at their actual lane positions.
    uiRect(25, 128, 270, 63, 0x0103);
    float units = 123/t->width;
    for (uint32_t i = 0; i < t->objects; ++i) {
        const Object *o = &race.objects[i];
        if (o->kind == EVENT || race.contact[i]) continue;
        Point p = o->faces ? o->low : position(i);
        float dy = p.y-race.y;
        if (dy < 0 || dy > 270) continue;
        int left = (int)clamp(160+(p.x-o->radius)*units, 25, 292);
        int right = (int)clamp(160+(o->faces ? o->high.x : p.x+o->radius)*units, 27, 294);
        uint16_t color = o->kind == PAD || o->kind == BONUS ? MINT : o->kind > BARRIER ? GOLD : red;
        uiRect(left, 183-(int)(dy*.2f), right-left, 3, color);
    }
    uiRect(155+(int)(race.x*units), 184, 10, 5, PALE);
    uiCenter(160, 196, "Circle Pad  Steer    A  Shift    B  Jump", PALE);
    uiCenter(160, 213, "START  Pause / forfeit", DIM);
}
#endif
