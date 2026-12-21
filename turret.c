#include "turret.h"
#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef __3DS__
#include "sector.h"
#include "ui.h"
typedef Point V;
#define meshAlloc linearAlloc
#define meshFree linearFree
#else
typedef struct { float x, y, z; } V;
typedef struct { V pos; float uv[2], light[2]; } Vertex;
#define meshAlloc malloc
#define meshFree free
#endif

// TUR1 records are little-endian, unpadded arrays of 32-bit words. Only the
// selected arena's paths and GPU meshes need to stay resident.
typedef struct {
    uint32_t targets, tracks, frames, guns, models, playerGuns, cockpit, hull;
    uint32_t hp, reserve, titleBytes, lossBytes;
    V origin, camera, dummy;
    float nearClip, farClip, fov, yawMin, yawMax, pitchMin, pitchMax;
    float startPitch, startYaw, speed, acceleration, radius, limit;
    float poisonPeriod, poisonDuration, poisonDamage;
} Arena;
enum { FIGHTER, BOARDER, EXTRA, BARREL };
typedef struct {
    uint32_t role, track, model, bank, banks, hp;
    float delay, radius, speed;
    V spawn;
} Target;
typedef struct { uint32_t first, count; float duration; } Track;
typedef struct { V pos, right, forward; } Frame;
typedef struct {
    uint32_t model, damage;
    float speed, life, interval, range, horizontal, vertical, error;
    V mount, muzzle;
} Gun;
typedef struct { uint32_t vertices, indices, parts, frames[3]; float duration[3]; } Rig;
typedef struct { uint32_t count, additive; } Part;
typedef struct {
    Rig rig;
    Part *parts;
    Vertex *vertices;
    uint16_t *indices;
#ifdef __3DS__
    C3D_Tex *textures;
    uint32_t loaded;
#endif
} Model;

typedef struct {
    Frame pose;
    V previous;
    uint32_t track, next;
    int hp, effect;
    float time, heartbeat, attacking, stun, poison, tick, hit, death;
    bool active, dead;
} Actor;
typedef struct {
    V pos, velocity;
    float life;
    uint32_t gun;
} Bolt;

typedef struct {
    Arena map;
    char *title, *loss;
    Target *targets;
    Track *tracks;
    Frame *frames;
    Gun *guns;
    Model *models;
    uint32_t loaded;
    Actor *actors;
    float *cooldown;
    Bolt *shots;
    uint32_t count, capacity, random;
    V eye, forward, right, up;
    float yaw, pitch, hSpeed, vSpeed, elapsed, damage, flash, endTime;
    bool ended, sent;
    TurretResult result;
    void (*finish)(const TurretResult *);
#ifdef __3DS__
    Vertex *overlay;
    int written;
#endif
} Turret;
static Turret game;

static V add(V a, V b, float t) { return (V){a.x+t*b.x, a.y+t*b.y, a.z+t*b.z}; }
static V sub(V a, V b) { return add(a,b,-1); }
static V mix(V a, V b, float t) { return add(a,sub(b,a),t); }
static V scale(V a, float t) { return (V){a.x*t,a.y*t,a.z*t}; }
static float dot(V a, V b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
static V cross(V a, V b) { return (V){a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
static V normal(V a) { return scale(a,1/sqrtf(fmaxf(1e-12f,dot(a,a)))); }
static float clamp(float x, float lo, float hi) { return fminf(hi,fmaxf(lo,x)); }
static V local(V origin, V right, V forward, V up, V p) {
    return add(add(add(origin,right,p.x),forward,p.y),up,p.z);
}
static uint32_t roll(void) {
    uint32_t x = game.random;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return game.random = x;
}

void turretClose(void) {
    for (uint32_t i = 0; i < game.loaded; ++i) {
        Model *m = &game.models[i];
#ifdef __3DS__
        for (uint32_t j = 0; j < m->loaded; ++j) C3D_TexDelete(&m->textures[j]);
        free(m->textures);
#endif
        if (m->vertices) meshFree(m->vertices);
        if (m->indices) meshFree(m->indices);
        free(m->parts);
    }
#ifdef __3DS__
    if (game.overlay) linearFree(game.overlay);
#endif
    free(game.title);
    free(game.loss);
    free(game.targets);
    free(game.tracks);
    free(game.frames);
    free(game.guns);
    free(game.models);
    free(game.actors);
    free(game.cooldown);
    free(game.shots);
    game = (Turret){0};
}

bool turretActive(void) { return game.finish && !game.sent; }

typedef struct { FILE *file; uint32_t remaining; } Reader;
static bool readBytes(Reader *r, void *dest, size_t n) {
    if (n > r->remaining || fread(dest,1,n,r->file) != n) return false;
    r->remaining -= n;
    return true;
}

static void *readArray(Reader *r, uint32_t count, size_t size, bool gpu) {
    if (!count || count > r->remaining/size) return NULL;
    size_t bytes = count*size;
    void *p = gpu ? meshAlloc(bytes) : malloc(bytes);
    if (!p) return NULL;
    if (!readBytes(r,p,bytes)) {
        if (gpu) meshFree(p); else free(p);
        return NULL;
    }
#ifdef __3DS__
    if (gpu) GSPGPU_FlushDataCache(p,bytes);
#endif
    return p;
}

static bool loadModel(Reader *r, Model *m) {
    Rig *g = &m->rig;
    if (!readBytes(r,g,sizeof(*g)) || !g->vertices || g->vertices > 65536 || !g->frames[0]) return false;
    uint64_t n = (uint64_t)g->frames[0]+g->frames[1]+g->frames[2];
    if (n*g->vertices > r->remaining/sizeof(Vertex)) return false;
    m->parts = readArray(r,g->parts,sizeof(Part),false);
    m->vertices = readArray(r,n*g->vertices,sizeof(Vertex),true);
    m->indices = readArray(r,g->indices,sizeof(uint16_t),true);
    if (!m->parts || !m->vertices || !m->indices) return false;
    for (uint32_t i = 0; i < g->indices; ++i) if (m->indices[i] >= g->vertices) return false;
#ifdef __3DS__
    m->textures = calloc(g->parts,sizeof(C3D_Tex));
    if (!m->textures) return false;
#endif
    uint32_t left = g->indices;
    for (uint32_t i = 0; i < g->parts; ++i) {
        Part p = m->parts[i];
        if (!p.count || p.count%3 || p.count > left || p.additive > 1) return false;
        left -= p.count;
        struct { uint16_t w,h,light,alpha; } t;
        if (!readBytes(r,&t,sizeof(t)) || t.w < 8 || t.w > 1024 || (t.w & (t.w-1)) ||
            t.h < 8 || t.h > 1024 || (t.h & (t.h-1))) return false;
#ifdef __3DS__
        C3D_Tex *tex = &m->textures[i];
        if (!C3D_TexInit(tex,t.w,t.h,t.alpha ? GPU_RGBA5551 : GPU_RGB565)) return false;
        ++m->loaded;
        if (!readBytes(r,tex->data,tex->size)) return false;
        C3D_TexFlush(tex);
        C3D_TexSetFilter(tex,GPU_LINEAR,GPU_LINEAR);
        C3D_TexSetWrap(tex,GPU_REPEAT,GPU_REPEAT);
#else
        unsigned char block[4096];
        size_t bytes = 2*t.w*t.h;
        while (bytes) {
            size_t chunk = bytes > sizeof(block) ? sizeof(block) : bytes;
            if (!readBytes(r,block,chunk)) return false;
            bytes -= chunk;
        }
#endif
    }
    return !left;
}

static void aim(float dt, float x, float y) {
    Arena *m = &game.map;
    float change = dt*m->acceleration;
    game.hSpeed += clamp(x*m->speed-game.hSpeed,-change,change);
    game.vSpeed += clamp(y*m->speed-game.vSpeed,-change,change);
    game.yaw += dt*game.hSpeed;
    if (m->yawMin != m->yawMax) game.yaw = clamp(game.yaw,m->yawMin,m->yawMax);
    else game.yaw = remainderf(game.yaw,6.28318530718f);
    game.pitch = clamp(game.pitch+dt*game.vSpeed,m->pitchMin,m->pitchMax);
    float s = sinf(game.yaw), c = cosf(game.yaw), cp = cosf(game.pitch);
    game.right = (V){c,-s,0};
    game.forward = (V){s*cp,c*cp,sinf(game.pitch)};
    game.up = cross(game.right,game.forward);
    game.eye = local(m->origin,game.right,game.forward,game.up,m->camera);
}

static Frame fly(const Track *track, float time) {
    float u = time*(track->count-1)/track->duration;
    uint32_t i = (uint32_t)u;
    if (i >= track->count-1) i = track->count-2;
    const Frame *p = &game.frames[track->first+i];
    float t = u-i;
    return (Frame){mix(p[0].pos,p[1].pos,t),normal(mix(p[0].right,p[1].right,t)),
                   normal(mix(p[0].forward,p[1].forward,t))};
}

static bool loadArena(Reader *r) {
    Arena *m = &game.map;
    if (!readBytes(r,m,sizeof(*m)) || !m->targets || !m->tracks || !m->playerGuns ||
        m->playerGuns > m->guns || m->hp <= m->reserve || m->hp > INT_MAX ||
        m->cockpit >= m->models || (m->hull != UINT32_MAX && m->hull >= m->models) ||
        !(m->speed > 0 && m->fov > 0 && m->fov < 3.14f && m->nearClip > 0 && m->farClip > m->nearClip))
        return false;
    game.title = readArray(r,m->titleBytes,1,false);
    game.loss = readArray(r,m->lossBytes,1,false);
    game.targets = readArray(r,m->targets,sizeof(Target),false);
    game.tracks = readArray(r,m->tracks,sizeof(Track),false);
    game.frames = readArray(r,m->frames,sizeof(Frame),false);
    game.guns = readArray(r,m->guns,sizeof(Gun),false);
    if (!game.title || !game.loss || game.title[m->titleBytes-1] || game.loss[m->lossBytes-1] ||
        !game.targets || !game.tracks || !game.frames || !game.guns || m->models > r->remaining/sizeof(Rig))
        return false;
    for (uint32_t i = 0; i < m->tracks; ++i) {
        Track t = game.tracks[i];
        if (t.count < 2 || t.count > m->frames || t.first > m->frames-t.count ||
            !(m->limit ? t.duration > 0 : t.duration == 0)) return false;
    }
    for (uint32_t i = 0; i < m->guns; ++i) {
        Gun g = game.guns[i];
        if (!(g.speed > 0 && g.life > 0 && g.interval > 0) || !g.damage || g.damage > INT_MAX ||
            (i < m->playerGuns && g.model >= m->models)) return false;
        double slots = ceil((double)g.life/g.interval)+2;
        if (slots > UINT32_MAX-game.capacity) return false;
        game.capacity += (uint32_t)slots;
    }
    game.models = calloc(m->models,sizeof(Model));
    game.actors = calloc(m->targets,sizeof(Actor));
    game.cooldown = calloc(m->guns,sizeof(float));
    game.shots = calloc(game.capacity,sizeof(Bolt));
    if (!game.models || !game.actors || !game.cooldown || !game.shots) return false;
    for (uint32_t i = 0; i < m->models; ++i) {
        ++game.loaded;
        if (!loadModel(r,&game.models[i])) return false;
    }
    for (uint32_t i = 0; i < m->targets; ++i) {
        Target *t = &game.targets[i];
        Actor *a = &game.actors[i];
        if (t->track >= m->tracks || t->model >= m->models || t->banks > m->guns ||
            t->bank > m->guns-t->banks || !t->hp || t->hp > INT_MAX || !(t->radius > 0) ||
            t->role > BARREL || (t->role == FIGHTER) != (m->limit > 0)) return false;
        if (t->role == BOARDER || t->role == EXTRA) {
            Rig *g = &game.models[t->model].rig;
            if (!(t->speed > 0 && g->frames[1] && g->frames[2] && g->duration[0] > 0 &&
                  g->duration[1] > 0 && g->duration[2] > 0)) return false;
        }
        if (t->role == FIGHTER || t->role == BOARDER) ++game.result.total;
        a->hp = t->hp;
        a->track = t->track;
        a->active = t->delay == 0;
        a->heartbeat = 6;
        a->pose = (Frame){t->spawn,{1,0,0},{0,1,0}};
        if (t->role == FIGHTER) a->pose = fly(&game.tracks[t->track],0);
        a->previous = a->pose.pos;
    }
#ifdef __3DS__
    // Per-target hull markers, lead pip and explosion rays, bolt trails,
    // plus the fixed crosshair, damage frame and shield meter.
    uint64_t vertices = 6*(24ull*m->targets+2ull*game.capacity+32);
    if (vertices > SIZE_MAX/sizeof(Vertex)) return false;
    game.overlay = linearAlloc(vertices*sizeof(Vertex));
    if (!game.overlay) return false;
#endif
    game.result.hp = m->hp-m->reserve;
    game.yaw = m->startYaw;
    game.pitch = m->startPitch;
    aim(0,0,0);
    return !r->remaining && game.result.total;
}

bool turretOpen(FILE *file, uint32_t length, const char *module, void (*finish)(const TurretResult *)) {
    turretClose();
    static const char *const names[] = {"107per","421dxn","505ond"};
    if (!file || !finish || !module || strlen(module) != 6) return false;
    long start = ftell(file);
    Reader r = {file,length};
    struct { char magic[4]; uint32_t count; } header;
    if (start < 0 || !readBytes(&r,&header,sizeof(header)) || memcmp(header.magic,"TUR1",4) ||
        header.count != 3) return false;
    char key[8] = {0};
    for (int i = 0; i < 6; ++i) key[i] = tolower((unsigned char)module[i]);
    for (int i = 0; i < 3; ++i) {
        struct { char name[8]; uint32_t offset,size; } entry;
        if (!readBytes(&r,&entry,sizeof(entry))) return false;
        if (strcmp(key,names[i])) continue;
        if (memcmp(key,entry.name,8) || entry.offset < 56 || entry.offset > length ||
            entry.size > length-entry.offset || entry.offset > (unsigned long)(LONG_MAX-start) ||
            fseek(file,start+entry.offset,SEEK_SET)) return false;
        r.remaining = entry.size;
        game.random = 0x9e3779b9u;
#ifdef __3DS__
        game.random ^= (uint32_t)osGetTime();
#endif
        if (!loadArena(&r)) { turretClose(); return false; }
        game.result.module = names[i];
        game.result.dialog = i == 0 ? "turend" : "";
        game.result.destination = i == 0 ? "" : i == 1 ? "003ebo" : "504ond";
        game.result.waypoint = i == 2 ? "From_505OND" : "";
        game.finish = finish;
        return true;
    }
    return false;
}

static void damage(uint32_t i, int points) {
    Actor *a = &game.actors[i];
    a->hit = .16f;
    a->hp -= points;
    if (a->hp > 0) return;
    a->active = false;
    a->dead = true;
    uint32_t role = game.targets[i].role;
    if (role == BOARDER || role == FIGHTER) ++game.result.kills;
    if (role != BARREL) return;
    // a_barrelexplode selects one of four effects. Barrels affect creatures
    // only: no chain reaction, and ExtraSith deaths don't count as boarders.
    a->effect = 1+roll()%4;
    float radius = a->effect == 2 ? 5 : 4;
    for (uint32_t j = 0; j < game.map.targets; ++j) {
        Actor *b = &game.actors[j];
        if (!b->active || game.targets[j].role == BARREL) continue;
        V d = sub(b->pose.pos,a->pose.pos);
        if (dot(d,d) > radius*radius) continue;
        switch (a->effect) {
            case 1: damage(j,200); break;
            case 2: b->poison = game.map.poisonDuration; b->tick = 0; break;
            case 3: b->stun = 9; break;
            case 4: b->stun = 2; damage(j,40); break;
        }
    }
}

static void face(Actor *a, V dir) {
    dir.z = 0;
    a->pose.forward = normal(dir);
    a->pose.right = (V){a->pose.forward.y,-a->pose.forward.x,0};
}

static void advanceSoldier(Actor *a, const Target *t, float dt) {
    a->heartbeat -= dt;
    if (a->heartbeat <= 0) {
        a->heartbeat += 6;
        if (a->stun <= 0 && (roll() & 1)) {
            // k_sith_heart fires at the invulnerable TargetDummy briefly.
            a->attacking = 1.6f;
            face(a,sub(game.map.dummy,a->pose.pos));
        }
    }
    if (a->stun > 0) { a->stun -= dt; return; }
    if (a->attacking > 0) { a->attacking -= dt; return; }
    a->time += dt;
    Track tr = game.tracks[a->track];
    float distance = dt*t->speed;
    while (distance > 0) {
        V to = game.frames[tr.first+a->next].pos;
        V dir = sub(to,a->pose.pos);
        float length = sqrtf(dot(dir,dir));
        if (distance < length) {
            face(a,dir);
            a->pose.pos = add(a->pose.pos,dir,distance/length);
            break;
        }
        a->pose.pos = to;
        distance -= length;
        if (++a->next == tr.count) {
            a->active = false;
            if (t->role == BOARDER) ++game.result.boarded;
            break;
        }
    }
}

static void shoot(uint32_t gun, V from, V dir) {
    Gun g = game.guns[gun];
    // The slot pool is the sum of every bank's maximum concurrent bolts.
    game.shots[game.count++] = (Bolt){from,scale(dir,g.speed),g.life,gun};
    game.cooldown[gun] += g.interval;
}

static void enemyFire(Actor *a, const Target *t) {
    V to = sub(game.map.origin,a->pose.pos);
    float d2 = dot(to,to);
    for (uint32_t j = t->bank; j < t->bank+t->banks; ++j) {
        const Gun *g = &game.guns[j];
        if (game.cooldown[j] > 0 || d2 > g->range*g->range) continue;
        V up = cross(a->pose.right,a->pose.forward);
        float side = dot(to,a->pose.right), height = dot(to,up), ahead = dot(to,a->pose.forward);
        if (ahead < g->horizontal*sqrtf(ahead*ahead+side*side) ||
            ahead < g->vertical*sqrtf(ahead*ahead+height*height)) continue;
        V start = local(a->pose.pos,a->pose.right,a->pose.forward,up,g->muzzle);
        V aimAt = normal(sub(game.map.origin,start));
        aimAt = add(aimAt,a->pose.right,((roll()&65535)/32767.5f-1)*g->error);
        aimAt = add(aimAt,up,((roll()&65535)/32767.5f-1)*g->error);
        shoot(j,start,normal(aimAt));
    }
}

static void advanceTargets(float dt) {
    for (uint32_t i = 0; i < game.map.targets; ++i) {
        Actor *a = &game.actors[i];
        Target *t = &game.targets[i];
        if (a->dead) { a->death += dt; continue; }
        if (!a->active) {
            if (a->next || game.elapsed < t->delay) continue;
            a->active = true;
        }
        a->previous = a->pose.pos;
        a->hit = fmaxf(0,a->hit-dt);
        if (t->role == BARREL) continue;
        if (t->role == FIGHTER) {
            Track *track = &game.tracks[t->track];
            a->time += dt;
            if (a->time >= track->duration) a->time = fmodf(a->time,track->duration);
            a->pose = fly(track,a->time);
            enemyFire(a,t);
            continue;
        }
        if (!a->next) {
            a->track = roll()%game.map.tracks;
            a->next = 1;
            if (t->role == EXTRA) {
                // The four GIT sentries join the routes part-way through.
                Track tr = game.tracks[a->track];
                float best = INFINITY;
                for (uint32_t j = 1; j < tr.count; ++j) {
                    V d = sub(game.frames[tr.first+j].pos,t->spawn);
                    if (dot(d,d) < best) { best = dot(d,d); a->next = j; }
                }
            }
        }
        if (a->poison > 0) {
            a->poison -= dt;
            a->tick -= dt;
            if (a->tick <= 0) {
                damage(i,(int)game.map.poisonDamage);
                a->tick += game.map.poisonPeriod;
                if (a->dead) continue;
            }
        }
        advanceSoldier(a,t,dt);
    }
}

// Sweep in the target's moving frame. Infantry have a vertical hit volume;
// fighters use their ARE collision spheres. Return the first contact time.
static float contact(V offset, V delta, float radius, float height) {
    float begin = 0, end = 1;
    if (height > 0) {
        if (fabsf(delta.z) < 1e-6f) {
            if (offset.z < 0 || offset.z > height) return INFINITY;
        } else {
            float a = -offset.z/delta.z, b = (height-offset.z)/delta.z;
            begin = fmaxf(begin,fminf(a,b));
            end = fminf(end,fmaxf(a,b));
        }
        offset.z = delta.z = 0;
    }
    if (begin > end) return INFINITY;
    V p = add(offset,delta,begin);
    float c = dot(p,p)-radius*radius;
    if (c <= 0) return begin;
    float b = dot(p,delta), a = dot(delta,delta);
    float discriminant = b*b-a*c;
    if (b >= 0 || discriminant < 0) return INFINITY;
    float time = begin+c/(sqrtf(discriminant)-b);
    return time <= end ? time : INFINITY;
}

static void moveBolts(float dt) {
    for (uint32_t i = 0; i < game.count;) {
        Bolt *b = &game.shots[i];
        V travel = scale(b->velocity,fminf(dt,b->life));
        int power = game.guns[b->gun].damage;
        if (b->gun < game.map.playerGuns) {
            float first = INFINITY;
            uint32_t hit = 0;
            for (uint32_t j = 0; j < game.map.targets; ++j) {
                Actor *a = &game.actors[j];
                if (!a->active) continue;
                Target *t = &game.targets[j];
                float height = t->role == FIGHTER ? 0 : t->role == BARREL ? .83f : 1.85f;
                V delta = sub(travel,sub(a->pose.pos,a->previous));
                float time = contact(sub(b->pos,a->previous),delta,t->radius,height);
                if (time < first) { first = time; hit = j; }
            }
            if (first <= 1) { damage(hit,power); b->life = 0; game.flash = .1f; }
        } else if (contact(sub(b->pos,game.map.origin),travel,game.map.radius,0) <= 1) {
            game.damage = .24f;
            game.result.hp -= power;
            b->life = 0;
        }
        b->life -= dt;
        if (b->life <= 0) *b = game.shots[--game.count];
        else { b->pos = add(b->pos,travel,1); ++i; }
    }
}

static void simulate(float dt, float horizontal, float vertical, bool firing) {
    game.elapsed += dt;
    game.damage = fmaxf(0,game.damage-dt);
    game.flash = fmaxf(0,game.flash-dt);
    aim(dt,horizontal,vertical);
    for (uint32_t i = 0; i < game.map.guns; ++i)
        game.cooldown[i] = fmaxf(0,game.cooldown[i])-dt;
    advanceTargets(dt);
    if (firing) {
        for (uint32_t i = 0; i < game.map.playerGuns; ++i) {
            if (game.cooldown[i] > 0) continue;
            V muzzle = local(game.map.origin,game.right,game.forward,game.up,game.guns[i].muzzle);
            // Converge the bank pair on the sight ray rather than firing two
            // parallel lines to either side of the crosshair.
            V focus = add(game.eye,game.forward,game.map.limit ? 180 : 20);
            shoot(i,muzzle,normal(sub(focus,muzzle)));
        }
    }
    moveBolts(dt);
    TurretResult *r = &game.result;
    r->won = r->kills == r->total;
    r->timedOut = !r->won && game.map.limit && game.elapsed >= game.map.limit;
    if (r->kills+r->boarded >= r->total || r->hp < 0 || r->timedOut) {
        if (r->hp < 0) r->hp = 0;
        r->xp = game.map.limit ? r->kills*100 : 0;
        game.ended = true;
    }
}

void turretStep(float dt, float horizontal, float vertical, bool firing, bool confirm) {
    if (!turretActive()) return;
    if (game.ended) {
        game.endTime += dt;
        if (confirm && game.endTime >= .4f) {
            // The transition callback can close this arena before reading
            // the destination or writing the kill count to campaign globals.
            TurretResult result = game.result;
            game.sent = true;
            game.finish(&result);
        }
        return;
    }
    while (dt > 0 && !game.ended) {
        float step = fminf(dt,1/120.f);
        simulate(step,horizontal,vertical,firing);
        dt -= step;
    }
}

#ifdef __3DS__
static float stick(int axis) {
    float magnitude = clamp((abs(axis)-16)/135.f,0,1);
    return copysignf(magnitude*magnitude,axis);
}

void turretUpdate(uint32_t down, uint32_t held, float dt) {
    circlePosition pad;
    hidCircleRead(&pad);
    float x = stick(pad.dx), y = stick(pad.dy);
    if (held & (KEY_DLEFT|KEY_DRIGHT)) x = held & KEY_DLEFT ? -.33f : .33f;
    if (held & (KEY_DUP|KEY_DDOWN)) y = held & KEY_DDOWN ? -.24f : .24f;
    if (held & KEY_L) { x *= .28f; y *= .28f; }
    turretStep(dt,x,y,(held & (KEY_A|KEY_R)) != 0,(down & (KEY_A|KEY_START)) != 0);
}

static C3D_FVec vec(V p) { return FVec3_New(p.x,p.y,p.z); }

static void bindMesh(const Vertex *vertices) {
    C3D_BufInfo *buf = C3D_GetBufInfo();
    BufInfo_Init(buf);
    BufInfo_Add(buf,vertices,sizeof(Vertex),3,0x210);
}

static void drawRig(uint32_t index, uint32_t frame, const C3D_Mtx *vp, int transform) {
    const Model *m = &game.models[index];
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,transform,vp);
    bindMesh(m->vertices+frame*m->rig.vertices);
    bool additive = false;
    const uint16_t *idx = m->indices;
    for (uint32_t i = 0; i < m->rig.parts; ++i) {
        Part part = m->parts[i];
        if (part.additive != additive) {
            additive = part.additive;
            C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,additive ? GPU_ONE : GPU_ZERO,GPU_ONE,GPU_ZERO);
            C3D_DepthTest(true,GPU_GEQUAL,additive ? GPU_WRITE_COLOR : GPU_WRITE_ALL);
        }
        C3D_TexBind(0,&m->textures[i]);
        C3D_DrawElements(GPU_TRIANGLES,part.count,C3D_UNSIGNED_SHORT,idx);
        idx += part.count;
    }
    if (additive) {
        C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
        C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
    }
}

static uint32_t animation(const Actor *a, const Rig *rig) {
    if (!rig->frames[1]) return 0;
    uint32_t clip = a->dead ? 2 : a->attacking > 0 ? 1 : 0;
    float seconds = a->dead ? a->death+game.endTime : clip ? 1.6f-a->attacking : a->time;
    float t = seconds/rig->duration[clip];
    if (clip == 2) t = fminf(.9999f,t);
    else t -= floorf(t);
    uint32_t start = clip ? rig->frames[0] : 0;
    if (clip == 2) start += rig->frames[1];
    return start+(uint32_t)(t*rig->frames[clip]);
}

static void drawTargets(const C3D_Mtx *vp, int transform) {
    for (uint32_t i = 0; i < game.map.targets; ++i) {
        const Actor *a = &game.actors[i];
        const Target *t = &game.targets[i];
        bool trooper = t->role == BOARDER || t->role == EXTRA;
        if (!a->active && !(trooper && a->dead && a->death+game.endTime < 2)) continue;
        V p = a->pose.pos, d = sub(p,game.eye);
        float extent = trooper ? 2 : t->radius*2.5f;
        float z = dot(d,game.forward);
        if (z < -extent || fabsf(dot(d,game.right)) > 1.1f*z+extent ||
            fabsf(dot(d,game.up)) > .7f*z+extent) continue;
        V x = a->pose.right, y = a->pose.forward, u = cross(x,y);
        C3D_Mtx world, matrix;
        world.r[0] = FVec4_New(x.x,y.x,u.x,p.x);
        world.r[1] = FVec4_New(x.y,y.y,u.y,p.y);
        world.r[2] = FVec4_New(x.z,y.z,u.z,p.z);
        world.r[3] = FVec4_New(0,0,0,1);
        Mtx_Multiply(&matrix,vp,&world);
        drawRig(t->model,animation(a,&game.models[t->model].rig),&matrix,transform);
    }
}

static void line(float x, float y, float x2, float y2, float width) {
    float dx = x2-x, dy = y2-y;
    float s = .5f*width/sqrtf(fmaxf(.001f,dx*dx+dy*dy));
    float vx = dy*s, vy = -dx*s;
    V a = {x+vx,y+vy,0}, b = {x-vx,y-vy,0}, c = {x2+vx,y2+vy,0}, d = {x2-vx,y2-vy,0};
    Vertex *out = game.overlay+game.written;
    out[0].pos = a; out[1].pos = b; out[2].pos = c;
    out[3].pos = c; out[4].pos = b; out[5].pos = d;
    game.written += 6;
}

static void ink(int first, uint32_t color) {
    if (game.written == first) return;
    C3D_TexEnvColor(C3D_GetTexEnv(0),color);
    C3D_DrawArrays(GPU_TRIANGLES,first,game.written-first);
}

static bool project(V p, float focal, float *x, float *y) {
    V d = sub(p,game.eye);
    float depth = dot(d,game.forward);
    if (depth < game.map.nearClip) return false;
    *x = dot(d,game.right)*focal/depth;
    *y = dot(d,game.up)*focal/depth;
    return true;
}

static void laser(V from, V to, float focal) {
    float x,y,a,b;
    if (!project(to,focal,&x,&y) || !project(from,focal,&a,&b)) return;
    line(a,b,x,y,2);
    line(x-1,y,x+1,y,4);
}

static void sight(float focal) {
    for (uint32_t i = 0; i < game.map.targets; ++i) {
        const Target *t = &game.targets[i];
        const Actor *a = &game.actors[i];
        if (!a->active && !a->dead) continue;
        float x,y;
        V p = a->pose.pos;
        if (t->role != FIGHTER) p.z += t->role == BARREL ? .42f : 1;
        if (!project(p,focal,&x,&y) || fabsf(x) > 210 || fabsf(y) > 130) continue;
        int first = game.written;
        if (a->dead) {
            float t0 = (a->death+game.endTime)*1.5f;
            if (t0 >= 1) continue;
            for (int j = 0; j < 12; ++j) {
                float angle = j*2.4f, radius = (20+5*(j%4))*t0;
                float dx = cosf(angle)*radius, dy = sinf(angle)*radius;
                line(x+dx*t0,y+dy*t0,x+dx,y+dy,4-3*t0);
            }
            ink(first,a->effect == 2 ? 0xff66ff87 : a->effect == 3 ? 0xffffe749 : 0xff50aaff);
            continue;
        }
        if (a->attacking > .8f && a->attacking < 1.1f) {
            V end = mix(p,game.map.dummy,(1.1f-a->attacking)/.3f);
            laser(mix(p,end,.72f),end,focal);
        }
        if (t->role == FIGHTER) {
            float depth = dot(sub(p,game.eye),game.forward);
            float r = clamp(t->radius*focal/depth,6,40);
            for (int side = -1; side <= 1; side += 2) {
                float edge = x+side*r;
                line(edge,y-r*.55f,edge,y+r*.55f,1.3f);
                line(edge,y+r*.55f,edge-side*4,y+r*.55f,1.3f);
                line(edge,y-r*.55f,edge-side*4,y-r*.55f,1.3f);
            }
            line(x-r,y+r*.55f+3,x-r+2*r*a->hp/t->hp,y+r*.55f+3,2);
            ink(first,a->hit ? 0xffffffff : 0xff464dff);
            // The same MDL track used by physics predicts a ballistic lead
            // marker; iterate the flight time for fast approaching fighters.
            const Track *track = &game.tracks[a->track];
            V lead = p;
            for (int j = 0; j < 3; ++j) {
                V d = sub(lead,game.eye);
                float dt = sqrtf(dot(d,d))/game.guns[0].speed;
                lead = fly(track,fmodf(a->time+dt,track->duration)).pos;
            }
            if (project(lead,focal,&x,&y)) {
                line(x-2,y,x+2,y,3);
                ink(game.written-6,0xff7bffed);
            }
        } else {
            float height = focal/dot(sub(p,game.eye),game.forward);
            y += height*(t->role == BARREL ? .5f : 1)+3;
            line(x-3,y+3,x,y,1.5f);
            line(x,y,x+3,y+3,1.5f);
            ink(first,t->role == BARREL ? 0xff42baff : a->poison > 0 ? 0xff60ea90 :
                      a->stun > 0 ? 0xfffce33a : 0xff464dff);
        }
    }
}

static void drawOverlay(int transform) {
    C3D_Mtx ortho;
    Mtx_OrthoTilt(&ortho,-200,200,-120,120,-1,1,false);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,transform,&ortho);
    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env,C3D_Both,GPU_CONSTANT,0,0);
    C3D_TexEnvFunc(env,C3D_Both,GPU_REPLACE);
    C3D_DepthTest(false,GPU_ALWAYS,GPU_WRITE_COLOR);
    C3D_CullFace(GPU_CULL_NONE);
    bindMesh(game.overlay);
    game.written = 0;
    float focal = 120/tanf(game.map.fov*.5f);
    sight(focal);
    for (int enemy = 0; enemy < 2; ++enemy) {
        int first = game.written;
        for (uint32_t i = 0; i < game.count; ++i) {
            Bolt *b = &game.shots[i];
            if ((b->gun >= game.map.playerGuns) != enemy) continue;
            float age = game.guns[b->gun].life-b->life;
            laser(add(b->pos,b->velocity,-fminf(age,.04f)),b->pos,focal);
        }
        ink(first,enemy ? 0xff405dff : 0xfffff590);
    }
    int first = game.written;
    for (int s = -1; s <= 1; s += 2) {
        line(s*5,0,s*13,0,1.5f);
        line(0,s*5,0,s*13,1.5f);
    }
    line(-1,0,1,0,2);
    ink(first,game.flash > 0 ? 0xff328cff : 0xff83ffd5);
    float hp = (float)game.result.hp/(game.map.hp-game.map.reserve);
    if (game.map.limit) {
        line(-54,108,54,108,6);
        ink(game.written-6,0xff21200a);
        line(-53,108,-53+106*hp,108,3);
        ink(game.written-6,hp < .25f ? 0xff4545ff : 0xff9aff71);
    }
    if (game.damage > 0) {
        first = game.written;
        for (int s = -1; s <= 1; s += 2) {
            line(-200,s*118,200,s*118,4);
            line(s*198,-120,s*198,120,4);
        }
        ink(first,0xff3d3aff);
    }
    GSPGPU_FlushDataCache(game.overlay,game.written*sizeof(Vertex));
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env,C3D_Both,GPU_TEXTURE0,GPU_TEXTURE1,0);
    C3D_TexEnvFunc(env,C3D_Both,GPU_MODULATE);
    C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
    C3D_CullFace(GPU_CULL_BACK_CCW);
}

void turretDraw(C3D_Tex *shading, int transform) {
    if (!turretActive()) return;
    Arena *m = &game.map;
    C3D_Mtx perspective, view, vp;
    V look = add(game.eye,game.forward,1);
    Mtx_PerspTilt(&perspective,m->fov,C3D_AspectRatioTop,m->nearClip,m->farClip,false);
    Mtx_LookAt(&view,vec(game.eye),vec(look),vec(game.up),false);
    Mtx_Multiply(&vp,&perspective,&view);
    sectorDraw(&vp,game.eye,m->origin,shading,transform);
    C3D_TexBind(1,shading);
    if (m->hull != UINT32_MAX) {
        C3D_Mtx hull = vp;
        Mtx_Translate(&hull,m->origin.x,m->origin.y,m->origin.z,true);
        drawRig(m->hull,0,&hull,transform);
    }
    drawTargets(&vp,transform);
    // The cockpit is bolted to the gimbal. Draw it in local space using the
    // PC camerahook, avoiding precision loss at the 10 km far plane.
    Mtx_LookAt(&view,vec(m->camera),vec(add(m->camera,(V){0,1,0},1)),FVec3_New(0,0,1),false);
    Mtx_Multiply(&vp,&perspective,&view);
    drawRig(m->cockpit,0,&vp,transform);
    for (uint32_t i = 0; i < m->playerGuns; ++i) {
        Gun *g = &game.guns[i];
        C3D_Mtx gun = vp;
        float kick = fmaxf(0,game.cooldown[i]/g->interval);
        Mtx_Translate(&gun,g->mount.x,g->mount.y-.12f*kick,g->mount.z,true);
        drawRig(g->model,0,&gun,transform);
    }
    drawOverlay(transform);
}

static void radar(void) {
    uiRect(18,68,284,82,0x1b8c);
    uiRect(19,69,282,80,0x0063);
    uiRect(20,108,280,1,0x1b8c);
    for (int x = 20; x <= 300; x += 35) uiRect(x,104,1,9,DIM);
    uiRect(159,69,2,80,MINT);
    for (uint32_t i = 0; i < game.map.targets; ++i) {
        const Actor *a = &game.actors[i];
        if (!a->active || game.targets[i].role == BARREL) continue;
        V d = sub(a->pose.pos,game.eye);
        float bearing = remainderf(atan2f(d.x,d.y)-game.yaw,TAU);
        float elevation = atan2f(d.z,hypotf(d.x,d.y))-game.pitch;
        int x = 160+(int)(bearing*272/TAU), y = 108-(int)clamp(elevation*74,-35,35);
        bool close = dot(d,d) < (game.map.limit ? 160*160 : 10*10);
        uiRect(x-2,y-2,5,5,close ? GOLD : 0xfa49);
    }
}

void turretBottom(void) {
    if (!turretActive()) return;
    TurretResult *r = &game.result;
    char line[80];
    uiRect(0,0,320,240,0x0042);
    uiRect(10,32,300,1,DIM);
    uiCenter(160,11,game.title,GOLD);
    snprintf(line,sizeof(line),"%d / %d",r->kills,r->total);
    uiLabel(19,42,110,game.map.limit ? "Fighters down" : "Sith down",MINT);
    uiLabel(123,42,65,line,PALE);
    if (game.map.limit) snprintf(line,sizeof(line),"%d s",(int)ceilf(fmaxf(0,game.map.limit-game.elapsed)));
    else snprintf(line,sizeof(line),"Boarded: %d",r->boarded);
    uiLabel(205,42,98,line,GOLD);
    if (game.ended) {
        uiCenter(160,83,r->won ? "All targets destroyed" : r->timedOut ? "Time elapsed" :
                 game.map.limit ? "Turret disabled" : "Boarding party aboard",GOLD);
        if (game.map.limit) {
            if (!r->hp && !r->timedOut) uiParagraph(24,105,272,game.loss,PALE);
            snprintf(line,sizeof(line),"+%d XP",r->xp);
            uiCenter(160,156,line,MINT);
        }
        uiButton(44,191,232,"A    Continue",true);
    } else {
        radar();
        if (game.map.limit) {
            snprintf(line,sizeof(line),"Hull: %d / %u",r->hp,(unsigned)(game.map.hp-game.map.reserve));
            uiLabel(18,159,153,line,r->hp < 250 ? GOLD : PALE);
            uiLabel(176,159,130,"Lead: mint dot",MINT);
        } else uiCenter(160,159,"Shoot barrels to hit nearby troops",GOLD);
        uiCenter(160,190,"Circle Pad   Aim       L   Fine aim",PALE);
        uiCenter(160,211,"Hold A or R to fire",MINT);
    }
}
#endif
