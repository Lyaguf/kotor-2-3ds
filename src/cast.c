#include "cast.h"
#include "world.h"
#include "members.h"
#ifdef __3DS__
#include "ordnance.h"
#endif
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

// CST1 offsets are relative to the borrowed subfile. Only the directory and
// per-object playback state are persistent. Mesh/index and texture cache entries
// touched by this frame cannot be evicted until the next GPU frame fence.
enum { MESH_LIMIT = 3*1024*1024, IMAGE_LIMIT = 2*1024*1024, TAKE_LIMIT = 1536*1024,
       MAX_BONES = 512, MAX_JOINTS = 1024, STREAM_COUNT = 65536, VISIBLE = 128,
       FORCE_CAST = 121, WALK = 300, RUN, DIE, OPENED, OPENED2, CLOSED, OPENING2, CLOSING2, ON, OFF, DEFAULT, BUSTED };
typedef struct { char magic[4]; uint32_t directory, bindings, suits, meshes, images, names; } CastHeader;
typedef struct { uint16_t type, appearance; char ref[20], module[12]; uint32_t suit; } Binding;
typedef struct { uint16_t mesh, texture; } Piece;
typedef struct { Piece piece[4]; } Suit;
typedef struct { uint32_t offset, size; float radius; } MeshEntry;
typedef struct { uint32_t offset; uint16_t width, height, alpha, additive; } ImageEntry;
typedef struct { uint32_t bones, joints, parts, vertices, indices, clips; uint16_t hook[3], muzzle; } Mesh;
typedef struct { float m[3][4]; } Matrix;
typedef struct { uint16_t parent, name; float pos[3], rot[4], scale, alpha; } Bone;
typedef struct { uint32_t bone; Matrix inverse; } Joint;
typedef struct { uint32_t start, count; uint16_t texture, node; } Part;
typedef struct { uint16_t action, loop; uint32_t offset, size; float seconds, scale; } Clip;
typedef struct { float p[3], uv[2], light; uint16_t joint[4]; uint8_t weight[4]; } Skin;
typedef struct { uint16_t name, kind, rows, width; float keys[]; } Track;
_Static_assert(sizeof(CastHeader)==28 && sizeof(Binding)==40 && sizeof(Suit)==16 &&
               sizeof(ImageEntry)==12 && sizeof(MeshEntry)==12 && sizeof(Mesh)==32 &&
               sizeof(Bone)==40 && sizeof(Joint)==52 && sizeof(Part)==12 && sizeof(Clip)==20 &&
               sizeof(Skin)==36 && sizeof(Track)==8, "CST1 layout");

typedef struct {
    const Mesh *mesh;
    const Bone *bones;
    const Joint *joints;
    const Part *parts;
    const Clip *clips;
    const Skin *skin;
    const uint16_t *indices;
} Rig;
typedef struct { uint32_t offset, size, last; void *data; } Slot;
typedef struct { const Track *move, *turn, *scale, *alpha; } Channels;
typedef struct { const Clip *clip; float time; } Sample;
typedef struct {
    uint32_t suit, stunt, flags, type, appearance;
    char ref[20];
    float x, y, clock, stride, changed, started, duration, speed, openingUntil;
    int action, motion, prop, style;
    WorldPoint muzzle;
    float muzzleTime, seconds;
    bool initialized, dressed, looping;
} Playback;
typedef struct { WorldPoint start, end; float fired, seconds; uint32_t tint; } Shot;
static struct {
    FILE *file;
    long base;
    CastHeader h;
    Binding *bindings;
    Suit *suits;
    MeshEntry *meshes;
    ImageEntry *images;
    Playback *play;
    Channels *channels;
    Matrix pose[MAX_BONES], palette[MAX_JOINTS];
    float alpha[MAX_BONES];
    char module[12];
    Shot shots[32];
    unsigned nextShot;
    uint32_t frame, meshBytes, takeBytes;
    Slot mesh[128], take[64];
#ifdef __3DS__
    Vertex *stream;
    uint32_t used, imageBytes;
    struct Image { uint32_t id, last; C3D_Tex tex; } image[128];
#endif
} bank;

#ifdef __3DS__
#define meshAlloc linearAlloc
#define meshFree linearFree
#else
#define meshAlloc malloc
#define meshFree free
#endif

void castClose(void) {
#ifdef __3DS__
    for (unsigned i=0; i<128; ++i) if (bank.image[i].id) C3D_TexDelete(&bank.image[i].tex);
    if (bank.stream) linearFree(bank.stream);
#endif
    for (unsigned i=0; i<128; ++i) if (bank.mesh[i].data) meshFree(bank.mesh[i].data);
    for (unsigned i=0; i<64; ++i) free(bank.take[i].data);
    free(bank.bindings);
    free(bank.channels);
    free(bank.play);
    memset(&bank, 0, sizeof(bank));
}

static bool extent(uint32_t offset, uint32_t size) {
    return offset >= sizeof(CastHeader) && offset < bank.h.directory && size && size <= bank.h.directory-offset;
}

static bool readBlock(uint32_t offset, void *data, uint32_t size) {
    return !fseek(bank.file, bank.base+offset, SEEK_SET) && fread(data, size, 1, bank.file)==1;
}

bool castOpen(FILE *borrowed, uint32_t bytes) {
    castClose();
    if (!borrowed || bytes < sizeof(CastHeader) || bytes > 400u*1024*1024) return false;
    bank.file = borrowed;
    bank.base = ftell(borrowed);
    CastHeader *h = &bank.h;
    if (bank.base < 0 || bank.base > INT32_MAX-(long)bytes || !fread(h, sizeof(*h), 1, borrowed) ||
        memcmp(h->magic, "CST1", 4) || h->directory < sizeof(CastHeader) || h->directory > bytes ||
        !h->bindings || h->bindings > 65535 || !h->suits || h->suits > 65535 ||
        !h->meshes || h->meshes > 65535 || !h->images || h->images > 65535 ||
        !h->names || h->names > 65536) goto fail;
    uint32_t n = h->bindings*sizeof(Binding) + h->suits*sizeof(Suit) +
                 h->meshes*sizeof(MeshEntry) + h->images*sizeof(ImageEntry);
    if (n != bytes-h->directory) goto fail;
    bank.bindings = malloc(n);
    if (!bank.bindings || !readBlock(h->directory,bank.bindings,n)) goto fail;
    bank.suits = (Suit *)(bank.bindings+h->bindings);
    bank.meshes = (MeshEntry *)(bank.suits+h->suits);
    bank.images = (ImageEntry *)(bank.meshes+h->meshes);
    for (uint32_t i=0; i<h->bindings; ++i) {
        const Binding *b = bank.bindings+i;
        if (!b->suit || b->ref[19] || b->module[11]) goto fail;
        if (b->type==W_ITEM) {
            if (b->suit>>16 && ((b->suit & 65535)>h->meshes || (b->suit>>16)>9)) goto fail;
        } else if (b->suit > h->suits) goto fail;
    }
    for (uint32_t i=0; i<h->suits; ++i) {
        const Suit *s = bank.suits+i;
        if (!s->piece[0].mesh) goto fail;
        for (int j=0; j<4; ++j)
            if (s->piece[j].mesh > h->meshes || s->piece[j].texture > h->images) goto fail;
    }
    for (uint32_t i=0; i<h->meshes; ++i) {
        const MeshEntry *m = bank.meshes+i;
        if (!extent(m->offset,m->size) || m->size < sizeof(Mesh) || m->size > MESH_LIMIT ||
            !isfinite(m->radius) || m->radius < 0) goto fail;
    }
    for (uint32_t i=0; i<h->images; ++i) {
        const ImageEntry *t = bank.images+i;
        if (t->width<8 || t->height<8 || t->width>128 || t->height>128 ||
            (t->width & (t->width-1)) || (t->height & (t->height-1)) || t->alpha>1 ||
            (t->additive>1 && ((t->additive!=4 && t->additive!=16) || t->additive>h->images-i)) ||
            !extent(t->offset,t->width*t->height*2)) goto fail;
    }
    bank.play = calloc(W_LIMIT, sizeof(Playback));
    bank.channels = calloc(h->names, sizeof(Channels));
    if (!bank.play || !bank.channels) goto fail;
#ifdef __3DS__
    bank.stream = linearAlloc(STREAM_COUNT*sizeof(Vertex));
    if (!bank.stream) goto fail;
#endif
    bank.frame = 1;
    return true;
fail:
    castClose();
    return false;
}

static uint32_t lookup(uint32_t type, uint32_t appearance, const char *ref, const char *module) {
    uint32_t lo = 0, hi = bank.h.bindings;
    while (lo < hi) {
        uint32_t i = (lo+hi)/2;
        const Binding *b = bank.bindings+i;
        int cmp = b->type < type ? -1 : b->type > type;
        if (!cmp) cmp = b->appearance < appearance ? -1 : b->appearance > appearance;
        if (!cmp) cmp = strcasecmp(b->ref,ref);
        if (!cmp) cmp = strcasecmp(b->module,module);
        if (!cmp) return b->suit;
        if (cmp < 0) lo = i+1; else hi = i;
    }
    return 0;
}

static Playback *state(uint32_t id, const WorldObject *obj) {
    if (strcmp(bank.module, world.module)) {
        memcpy(bank.module, world.module, sizeof(bank.module));
        memset(bank.play, 0, W_LIMIT*sizeof(Playback));
        memset(bank.shots, 0, sizeof(bank.shots));
    }
    Playback *p = bank.play+id;
    if (p->initialized && p->type==obj->type && p->appearance==obj->appearance &&
        world.clock>=p->clock && !strcmp(p->ref,obj->ref)) return p;
    uint32_t suit = 0;
    if (obj->type == W_CREATURE) {
        suit = lookup(obj->type,obj->appearance,obj->ref,world.module);
        if (!suit) suit = lookup(obj->type,obj->appearance,obj->ref,"");
    }
    if (!suit) suit = lookup(obj->type,obj->appearance,"","");
    *p = (Playback){.suit=suit, .flags=obj->flags, .type=obj->type, .appearance=obj->appearance,
                    .x=obj->pos.x, .y=obj->pos.y, .clock=world.clock,
                    .changed=-1e6f, .muzzleTime=-1e6f, .action=-1, .initialized=true};
    memcpy(p->ref,obj->ref,sizeof(p->ref));
    return p;
}

static uint32_t equipment(const WorldObject *it) {
    if (!it || it->type!=W_ITEM) return 0;
    uint32_t code=lookup(W_ITEM,it->baseItem,it->ref,world.module);
    return code ? code : lookup(W_ITEM,it->baseItem,it->ref,"");
}

// Inventory is mutable; an unequipped item must not reappear simply because
// the original UTC equipped it. Keep the UTC outfit for uninstantiated gear.
static Suit dress(Playback *p, const WorldObject *armor, const WorldObject *right, const WorldObject *left) {
    uint32_t a=equipment(armor), r=equipment(right), l=equipment(left);
    if (a || r || l) p->dressed=true;
    uint32_t suit=p->suit;
    if (p->dressed) {
        uint32_t base=0;
        if (a & 0x8000) base=lookup(W_CREATURE,a & 0x7fff,"","");
        else if (a) base=lookup(a,p->appearance,"","");
        if (!base) base=lookup(W_CREATURE,p->appearance,"","");
        if (base) suit=base;
    }
    Suit result=bank.suits[suit-1];
    if (p->dressed) {
        result.piece[2]=(Piece){r>>16 ? (uint16_t)r : 0,0};
        result.piece[3]=(Piece){l>>16 ? (uint16_t)l : 0,0};
    }
    p->style=r>>16;
    if (p->style && (l>>16)) p->style=p->style>=5 ? 6 : 4;
    return result;
}

void castShot(uint32_t id, uint32_t target, float seconds, uint32_t tint) {
    const WorldObject *o=worldGet(id), *victim=worldGet(target);
    if (!bank.play || !o || !victim || id>=W_LIMIT || target>=W_LIMIT || !(seconds>0) ||
        ((o->flags|victim->flags) & WF_HIDDEN)) return;
    Playback *p=state(id,o), *v=state(target,victim);
    WorldPoint start=p->muzzle;
    if (world.clock-p->muzzleTime>.25f) {
        float z=p->suit ? bank.meshes[bank.suits[p->suit-1].piece[0].mesh-1].radius*.62f : 1;
        start=(WorldPoint){o->pos.x,o->pos.y,o->pos.z+z};
    }
    float z=v->suit ? bank.meshes[bank.suits[v->suit-1].piece[0].mesh-1].radius*.52f : 1;
    WorldPoint end={victim->pos.x,victim->pos.y,victim->pos.z+z};
    bank.shots[bank.nextShot++%32]=(Shot){start,end,world.clock,seconds,tint};
}

void castAnimate(uint32_t id, int animation, float speed, float duration) {
    const WorldObject *obj = worldGet(id);
    if (!bank.play || !obj || id>=W_LIMIT) return;
    Playback *p = state(id,obj);
    // An ordinary reaction must not cancel the channel. Death, knockdown
    // and scripted interruptions still replace the gesture immediately.
    if (p->action==FORCE_CAST && world.clock-p->started<p->duration &&
        (animation==CAST_HIT || animation==CAST_DEFLECT || animation==CAST_DODGE)) return;
    // Repeated DLG cues continue across subtitles, silent links and camera cuts.
    if (animation>=1000 && p->action==animation && p->looping && world.inDialog) return;
    p->action = animation;
    p->started = world.clock;
    p->speed = speed > 0 ? speed : 1;
    p->duration = duration;
    p->seconds = -1;
    p->looping = animation>=1400 && animation<1800;
    if (animation == 200 || animation == 201) p->prop = animation == 200 ? ON : OFF;
}

void castStunt(uint32_t id, const char *model) {
    const WorldObject *obj = worldGet(id);
    if (!bank.play || !obj || id>=W_LIMIT) return;
    Playback *p = state(id,obj);
    uint32_t stunt = model && *model ? lookup(0,0,model,"") : 0;
    if (p->stunt!=stunt) {
        p->stunt = stunt;
        p->action = -1;
    }
}

static bool unpackRig(const Mesh *m, uint32_t bytes, Rig *rig) {
    if (!m->bones || m->bones>MAX_BONES || m->joints>MAX_JOINTS || m->parts>MAX_BONES ||
        m->vertices>65535 || m->indices>600000 || m->clips>4096 ||
        bytes != sizeof(Mesh) + m->bones*sizeof(Bone) + m->joints*sizeof(Joint) + m->parts*sizeof(Part) +
                 m->clips*sizeof(Clip) + m->vertices*sizeof(Skin) + m->indices*sizeof(uint16_t)) return false;
    rig->mesh = m;
    rig->bones = (const Bone *)(m+1);
    rig->joints = (const Joint *)(rig->bones+m->bones);
    rig->parts = (const Part *)(rig->joints+m->joints);
    rig->clips = (const Clip *)(rig->parts+m->parts);
    rig->skin = (const Skin *)(rig->clips+m->clips);
    rig->indices = (const uint16_t *)(rig->skin+m->vertices);
    return true;
}

static bool validRig(const Rig *r) {
    const Mesh *m = r->mesh;
    for (uint32_t i=0; i<m->bones; ++i) {
        const Bone *b = r->bones+i;
        if (b->name>=bank.h.names || (b->parent!=UINT16_MAX && b->parent>=i)) return false;
    }
    for (uint32_t i=0; i<m->joints; ++i) if (r->joints[i].bone>=m->bones) return false;
    uint32_t at = 0;
    for (uint32_t i=0; i<m->parts; ++i) {
        const Part *p = r->parts+i;
        if (p->node>=m->bones || p->texture>bank.h.images || p->start!=at ||
            !p->count || p->count%3 || p->count>m->indices-at) return false;
        at += p->count;
    }
    if (at!=m->indices) return false;
    for (uint32_t i=0; i<m->indices; ++i) if (r->indices[i]>=m->vertices) return false;
    for (uint32_t i=0; i<m->vertices; ++i) {
        const Skin *v = r->skin+i;
        unsigned total = 0;
        for (int j=0; j<4; ++j) {
            if (v->weight[j] && v->joint[j]>=m->joints) return false;
            total += v->weight[j];
        }
        if (total!=255) return false;
    }
    for (uint32_t i=0; i<m->clips; ++i) {
        const Clip *c = r->clips+i;
        if ((c->size && !extent(c->offset,c->size)) || c->size>TAKE_LIMIT || c->loop>1 ||
            !isfinite(c->seconds) || c->seconds<0 ||
            (i && c->action<=c[-1].action)) return false;
    }
    return true;
}

// Pose keys live in ordinary memory. Their lifetime only extends until the
// current body and its mounted pieces have been transformed into the stream.
static Slot *load(uint32_t offset, uint32_t size, bool mesh, bool *fresh) {
    Slot *slots = mesh ? bank.mesh : bank.take;
    int count = mesh ? 128 : 64;
    uint32_t *used = mesh ? &bank.meshBytes : &bank.takeBytes;
    uint32_t limit = mesh ? MESH_LIMIT : TAKE_LIMIT;
    for (int i=0; i<count; ++i) if (slots[i].offset==offset && slots[i].size==size) {
        slots[i].last = bank.frame;
        *fresh = false;
        return slots+i;
    }
    Slot *empty = NULL;
    do {
        Slot *victim = NULL;
        for (int i=0; i<count; ++i) {
            Slot *s = slots+i;
            if (!s->data) empty = s;
            else if ((!mesh || s->last!=bank.frame) && (!victim || s->last<victim->last)) victim = s;
        }
        if (empty && *used+size<=limit) break;
        if (!victim) return NULL;
        *used -= victim->size;
        if (mesh) meshFree(victim->data); else free(victim->data);
        *victim = (Slot){0};
        empty = victim;
    } while (*used+size>limit);
    void *data = mesh ? meshAlloc(size) : malloc(size);
    if (!data) return NULL;
    if (!readBlock(offset,data,size)) {
        if (mesh) meshFree(data); else free(data);
        return NULL;
    }
    *fresh = true;
    *used += size;
    *empty = (Slot){offset,size,bank.frame,data};
    return empty;
}

static bool meshRig(uint32_t id, Rig *r) {
    const MeshEntry *entry = bank.meshes+id-1;
    bool fresh;
    Slot *s = load(entry->offset,entry->size,true,&fresh);
    if (!s) return false;
    if (!unpackRig(s->data,s->size,r) || (fresh && !validRig(r))) {
        bank.meshBytes -= s->size;
        meshFree(s->data);
        *s = (Slot){0};
        return false;
    }
#ifdef __3DS__
    if (fresh && r->mesh->indices) GSPGPU_FlushDataCache((void *)r->indices,r->mesh->indices*2);
#endif
    return true;
}

static const Clip *findClip(const Rig *r, uint32_t action) {
    uint32_t lo=0, hi=r->mesh->clips;
    while (lo<hi) {
        uint32_t i=(lo+hi)/2;
        if (r->clips[i].action==action) return r->clips+i;
        if (r->clips[i].action<action) lo=i+1; else hi=i;
    }
    return NULL;
}

// A wait can be tested before the first draw or for an off-camera participant.
bool castPlaying(uint32_t id, int animation) {
    const WorldObject *o=worldGet(id);
    if (!bank.play || !o || id>=W_LIMIT || animation<0) return false;
    Playback *p=state(id,o);
    if (p->action!=animation) return false;
    if (p->seconds<0) {
        uint32_t suit=p->stunt ? p->stunt : p->suit;
        Rig r;
        if (!suit || !meshRig(bank.suits[suit-1].piece[0].mesh,&r)) return false;
        const Clip *c=findClip(&r,animation);
        if (!c) return false;
        p->seconds=c->seconds;
        p->looping|=c->loop;
    }
    return (world.clock-p->started)*p->speed<p->seconds;
}

// CUTnnnW and CUTnnnWL carry module coordinates on cutscenedummy. Local
// takes, including ordinary prone/sitting loops, still use the actor's pose.
static bool worldTake(const Clip *clip) {
    return clip && ((clip->action>=1200 && clip->action<1400) ||
                    (clip->action>=1600 && clip->action<1800));
}

static const WorldPos *placement(uint32_t id, const uint32_t *exclude, int count) {
    const WorldObject *o=worldGet(id);
    if (!o || !(o->type & (W_CREATURE|W_DOOR|W_PLACEABLE))) return NULL;
    for (int j=0; j<count; ++j) if (exclude[j]==id) return NULL;
    return o->flags & WF_HIDDEN ? NULL : &o->pos;
}

static bool partyActor(uint32_t id) {
    if (id==world.leader) return true;
    for (uint32_t i=0; i<world.partySize; ++i) if (world.party[i]==id) return true;
    return false;
}

// WF_OPEN changes in the interaction tick, before the next draw. Keep the
// sight line blocked across that frame and the door's actual opening take.
bool castDoorOpening(uint32_t id) {
    const Playback *p=bank.play+id;
    return p->initialized && p->type==W_DOOR && p->suit &&
           (!(p->flags&WF_OPEN) || world.clock<p->openingUntil);
}

static void advance(Playback *p, const WorldObject *o) {
    if ((o->flags ^ p->flags) & (WF_OPEN | WF_DEAD)) {
        p->changed = world.clock;
        p->openingUntil=0;
    }
    p->flags = o->flags;
    float elapsed = world.clock-p->clock;
    if (elapsed<=0) return;
    p->motion = 0;
    if (o->type == W_CREATURE) {
        float x=o->pos.x-p->x, y=o->pos.y-p->y;
        float distance=sqrtf(x*x+y*y);
        if (distance>.0001f && distance<elapsed*20) {
            p->motion = distance>3.1f*elapsed ? RUN : WALK;
            p->stride += distance/(p->motion==RUN ? 4.2f : 1.49f);
            p->stride -= floorf(p->stride);
        }
        p->x = o->pos.x;
        p->y = o->pos.y;
    }
    p->clock = world.clock;
}

static bool combatStance(uint32_t id) {
    return world.combat && ((world.objects[id].flags & WF_HOSTILE) || partyActor(id));
}

static Sample stance(const Rig *r,const Playback *p,int action,uint32_t id) {
    const Clip *c = action==19 && p->style ? findClip(r,605+p->style*10) : NULL;
    if (!c) c = findClip(r,action);
    if (!c && action) c = findClip(r,0);
    return (Sample){c, c && c->seconds>0 ? fmodf(world.clock+id*.37f,c->seconds) : 0};
}

static Sample sample(const Rig *r, Playback *p, const WorldObject *o, uint32_t id) {
    const Clip *c;
    if (p->action>=0) {
        c = NULL;
        if (p->style && p->action>=CAST_SWING && p->action<=CAST_HIT)
            c=findClip(r,600+p->style*10+p->action-CAST_SWING);
        if (!c) c = findClip(r,p->action);
        float t = world.clock-p->started;
        if (c) {
            p->seconds=c->seconds;
            p->looping|=c->loop;
            float key=t*p->speed;
            bool cue=world.inDialog && p->action>=1000 && p->duration==0;
            bool cut=cue && p->action<1800;
            // ActionPlayAnimation(-1s) lasts until another animation. In
            // particular, a_bet3m4 spawns and poses MEDBAY_PC itself.
            bool sustain=p->duration<0 && (p->action<=46 || p->action==116) &&
                         !(o->flags&WF_DEAD) && !p->motion;
            if (cut || (cue && p->looping) || sustain ||
                (p->duration>0 ? t<p->duration : key<=c->seconds)) {
                // CST1 contains castout1, the short windup, not a looping take.
                if (key>c->seconds) key=p->action==FORCE_CAST || (cut && !p->looping) ? c->seconds :
                    c->seconds>0 ? fmodf(key,c->seconds) : 0;
                return (Sample){c,key};
            }
        }
        p->action = -1;
    }
    int action = 0, transition = -1;
    if (o->type==W_PLACEABLE && (o->flags&WF_DEAD) && (o->flags&WF_INVENTORY)) {
        // A bashed container remains lootable. Its death take hides the mesh.
        action = OPENED;
    } else if ((o->flags & WF_DEAD) && !(o->type==W_DOOR && (o->flags & WF_OPEN))) {
        // Some BUSTED takes (including the medical bay) show a jammed,
        // closed door. A broken lock that opened uses the normal open pose.
        action = o->type==W_DOOR ? BUSTED : 26;
        transition = DIE;
    } else if (o->type==W_DOOR || o->type==W_PLACEABLE) {
        bool open = o->flags & WF_OPEN;
        bool back = o->type==W_DOOR && o->animation==2;
        transition = open ? (back ? OPENING2 : 202) : (back ? CLOSING2 : 203);
        action = open ? (back ? OPENED2 : OPENED) : CLOSED;
        if (o->type==W_PLACEABLE && !open) {
            if (p->prop) action = p->prop;
            else if (o->animation==0) action = DEFAULT;
            else if (o->animation==3) action = 26;
            else if (o->animation==4) action = ON;
            else if (o->animation==5) action = OFF;
        }
    } else if (p->motion && (c=findClip(r,p->motion))) {
        return (Sample){c,c->seconds*p->stride};
    } else if (worldProne(o)) {
        // A restored map has the script action but no renderer playback clock.
        action = o->animation;
    } else if (world.inDialog && world.speaker==id) action = 5;
    else if (world.inDialog && world.listener==id) action = 2;
    else if (combatStance(id)) action = 19;
    if (transition>=0 && (c=findClip(r,transition))) {
        float t = world.clock-p->changed;
        if (o->type==W_DOOR && (o->flags&WF_OPEN)) p->openingUntil=p->changed+c->seconds;
        if (t<c->seconds || !findClip(r,action)) return (Sample){c,fminf(t,c->seconds)};
    }
    return stance(r,p,action,id);
}

static bool tracks(const Rig *r, const Rig *head, const Clip *clip) {
    for (uint32_t i=0; i<r->mesh->bones; ++i) bank.channels[r->bones[i].name]=(Channels){0};
    if (head) for (uint32_t i=0; i<head->mesh->bones; ++i) bank.channels[head->bones[i].name]=(Channels){0};
    if (!clip || !clip->size) return true;
    bool fresh;
    Slot *s = load(clip->offset,clip->size,false,&fresh);
    if (!s) return false;
    const uint8_t *at=s->data, *end=at+s->size;
    while (at<end) {
        if ((size_t)(end-at)<sizeof(Track)) return false;
        const Track *t=(const Track *)at;
        at += sizeof(Track);
        if (t->name>=bank.h.names || !t->rows || t->width>10 ||
            (size_t)(end-at)<t->width*t->rows*sizeof(float)) return false;
        Channels *a = bank.channels+t->name;
        if (t->kind==8 && (t->width==4 || t->width==10)) a->move=t;
        else if (t->kind==20 && t->width==5) a->turn=t;
        else if (t->kind==36 && t->width==2) a->scale=t;
        else if (t->kind==132 && t->width==2) a->alpha=t;
        else return false;
        at += t->width*t->rows*sizeof(float);
    }
    return true;
}

static void interpolate(const Track *t, float time, float *out) {
    const float *a=t->keys;
    unsigned n=t->rows-1, width=t->width;
    if (time>=a[n*width]) a+=n*width;
    else if (time>a[0]) {
        unsigned lo=0, hi=n;
        while (lo+1<hi) {
            unsigned i=(lo+hi)/2;
            if (a[i*width]<=time) lo=i; else hi=i;
        }
        a+=lo*width;
        const float *b=a+width;
        float u=(time-a[0])/(b[0]-a[0]), v=1-u;
        if (width==10) {
            for (int i=1; i<=3; ++i)
                out[i-1]=v*v*v*a[i]+3*v*v*u*(a[i]+a[i+6])+3*v*u*u*(b[i]+b[i+3])+u*u*u*b[i];
        } else {
            if (width==5 && a[1]*b[1]+a[2]*b[2]+a[3]*b[3]+a[4]*b[4]<0) u=-u;
            for (unsigned i=1; i<width; ++i) out[i-1]=v*a[i]+u*b[i];
        }
        return;
    }
    memcpy(out,a+1,(width==10 ? 3 : width-1)*sizeof(float));
}

static Matrix compose(const Matrix *a, const Matrix *b) {
    Matrix result;
    for (int i=0; i<3; ++i) {
        const float *r=a->m[i];
        for (int j=0; j<4; ++j)
            result.m[i][j]=r[0]*b->m[0][j]+r[1]*b->m[1][j]+r[2]*b->m[2][j];
        result.m[i][3]+=r[3];
    }
    return result;
}

typedef struct { unsigned first,end; float weight,turn[MAX_BONES][4]; } Gesture;

static void rotation(const Bone *bone,float time,float q[4]) {
    const Track *turn=bank.channels[bone->name].turn;
    if (turn) interpolate(turn,time,q);
    else memcpy(q,bone->rot,sizeof(bone->rot));
}

static void prependTurn(const float a[4],float q[4]) {
    float w=q[0],x=q[1],y=q[2],z=q[3];
    q[0]=a[0]*w-a[1]*x-a[2]*y-a[3]*z;
    q[1]=a[0]*x+a[1]*w+a[2]*z-a[3]*y;
    q[2]=a[0]*y+a[2]*w+a[3]*x-a[1]*z;
    q[3]=a[0]*z+a[3]*w+a[1]*y-a[2]*x;
}

// Accumulate the rotation above the shoulders. Weapon stances turn the
// pelvis sideways, so copying local arm keys alone can aim across the room.
static void globalTurn(const Rig *r,unsigned index,float time,float q[4]) {
    q[0]=1; q[1]=q[2]=q[3]=0;
    for (;index!=UINT16_MAX;index=r->bones[index].parent) {
        float a[4];
        rotation(r->bones+index,time,a);
        prependTurn(a,q);
    }
}

static void pose(const Rig *r, Sample s, const Matrix *mount,const Gesture *gesture) {
    for (uint32_t i=0; i<r->mesh->bones; ++i) {
        const Bone *b=r->bones+i;
        const Channels a=s.clip ? bank.channels[b->name] : (Channels){0};
        float pos[3], q[4], scale=b->scale;
        if (a.move) {
            interpolate(a.move,s.time,pos);
            for (int k=0; k<3; ++k) pos[k]=b->pos[k]+pos[k]*s.clip->scale;
        } else memcpy(pos,b->pos,sizeof(pos));
        if (a.turn) interpolate(a.turn,s.time,q); else memcpy(q,b->rot,sizeof(q));
        if (gesture && i>=gesture->first && i<gesture->end) {
            const float *g=gesture->turn[i];
            float dot=q[0]*g[0]+q[1]*g[1]+q[2]*g[2]+q[3]*g[3];
            float u=gesture->weight,v=1-u;
            if (dot<0) u=-u;
            for (int k=0;k<4;k++) q[k]=v*q[k]+u*g[k];
        }
        if (a.scale) interpolate(a.scale,s.time,&scale);
        if (a.alpha) interpolate(a.alpha,s.time,bank.alpha+i); else bank.alpha[i]=b->alpha;
        float w=q[0], x=q[1], y=q[2], z=q[3];
        // Normalized shortest-arc interpolation without a square root.
        float mag=w*w+x*x+y*y+z*z, t=mag>0 ? 2*scale/mag : 0;
        Matrix local={{{scale-t*(y*y+z*z), t*(x*y-z*w), t*(x*z+y*w), pos[0]},
                       {t*(x*y+z*w), scale-t*(x*x+z*z), t*(y*z-x*w), pos[1]},
                       {t*(x*z-y*w), t*(y*z+x*w), scale-t*(x*x+y*y), pos[2]}}};
        const Matrix *parent=b->parent==UINT16_MAX ? mount : bank.pose+b->parent;
        bank.pose[i]=parent ? compose(parent,&local) : local;
    }
    for (uint32_t i=0; i<r->mesh->joints; ++i) {
        const Joint *j=r->joints+i;
        bank.palette[i]=compose(bank.pose+j->bone,&j->inverse);
    }
}

static bool bodyPose(const Rig *r,const Rig *head,Sample *s,const Playback *p,uint32_t id) {
    if (!tracks(r,head,s->clip)) return false;
    unsigned first=r->mesh->hook[0],hand=r->mesh->hook[2],n=r->mesh->bones;
    if (!s->clip || s->clip->action!=FORCE_CAST || p->duration<=0 || first>=n || hand>=n) {
        pose(r,*s,NULL,NULL);
        return true;
    }

    // CST1 stores a depth-first tree. Animate only the common upper-body
    // subtree, keeping the feet and hips in the character's normal stance.
    while (first!=hand && first<n && hand<n) {
        if (first>hand) first=r->bones[first].parent;
        else hand=r->bones[hand].parent;
    }
    if (first>=n || r->bones[first].parent==UINT16_MAX) {
        pose(r,*s,NULL,NULL);
        return true;
    }
    static Gesture g;
    g.first=first;
    float elapsed=world.clock-p->started;
    g.weight=fminf(1,fminf(elapsed/.12f,(p->duration-elapsed)/.22f));
    globalTurn(r,first,s->time,g.turn[first]);
    for (g.end=first+1;g.end<n && r->bones[g.end].parent!=UINT16_MAX && r->bones[g.end].parent>=first;g.end++)
        rotation(r->bones+g.end,s->time,g.turn[g.end]);

    // Loading the stance can evict the previous take. Only sampled keys,
    // never pointers into the take cache, survive this boundary.
    *s=stance(r,p,combatStance(id) ? 19 : 0,id);
    if (!tracks(r,head,s->clip)) return false;
    float parent[4];
    globalTurn(r,r->bones[first].parent,s->time,parent);
    for (int k=1;k<4;k++) parent[k]=-parent[k];
    prependTurn(parent,g.turn[first]);
    pose(r,*s,NULL,&g);
    return true;
}

static inline float transformPoint(const float row[4], const float v[3]) {
    return row[0]*v[0]+row[1]*v[1]+row[2]*v[2]+row[3];
}

static inline void skinPoint(const Skin *v, float out[3]) {
    if (v->weight[0]==255) {
        const Matrix *m=bank.palette+v->joint[0];
        for (int j=0; j<3; ++j) out[j]=transformPoint(m->m[j],v->p);
    } else {
        out[0]=out[1]=out[2]=0;
        for (int i=0; i<4; ++i) if (v->weight[i]) {
            const Matrix *m=bank.palette+v->joint[i];
            float w=v->weight[i]*(1.f/255);
            for (int j=0; j<3; ++j) out[j]+=w*transformPoint(m->m[j],v->p);
        }
    }
}

static bool peragusField(const WorldObject *o) {
    // DOR_PER04 and DOR_PER06 consist entirely of PER_Dr03A/B planes.
    return o->type==W_DOOR && (o->appearance==74 || o->appearance==88);
}
static uint16_t fieldFrame(uint16_t image,float clock) {
    unsigned frames=bank.images[image-1].additive;
    if (frames<2) return image;
    return image+(unsigned)(clock*(frames==16 ? 12 : 16))%frames;
}
static bool additivePart(const WorldObject *o,const Part *p,uint16_t textureId) {
    if (peragusField(o) || (textureId && bank.images[textureId-1].additive)) return true;
    // Older CST1 banks omitted TXI blending. Both PLC_FrcDist layers are
    // additive; the metal frame of the second force-cage rig stays opaque.
    return o->type==W_PLACEABLE && (o->appearance==151 || (o->appearance==173 && p->node>=11));
}

#ifdef __3DS__
static void drawShots(Point eye) {
    bool active=false;
    for (unsigned i=0; i<32 && bank.used+6<=STREAM_COUNT; ++i) {
        const Shot *s=bank.shots+i;
        float age=world.clock-s->fired;
        if (age<0 || age>=s->seconds) continue;
        WorldPoint d={s->end.x-s->start.x,s->end.y-s->start.y,s->end.z-s->start.z};
        float k=age/s->seconds;
        Point tip={s->start.x+k*d.x,s->start.y+k*d.y,s->start.z+k*d.z};
        Point v={eye.x-tip.x,eye.y-tip.y,eye.z-tip.z};
        Point side={d.y*v.z-d.z*v.y,d.z*v.x-d.x*v.z,d.x*v.y-d.y*v.x};
        float length=sqrtf(side.x*side.x+side.y*side.y+side.z*side.z);
        if (length<.00001f) continue;
        if (!active) {
            C3D_TexEnv *env=C3D_GetTexEnv(0);
            C3D_TexEnvSrc(env,C3D_Both,GPU_CONSTANT,0,0);
            C3D_TexEnvFunc(env,C3D_Both,GPU_REPLACE);
            C3D_CullFace(GPU_CULL_NONE);
            C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_COLOR);
            C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ONE,GPU_ONE,GPU_ZERO);
            active=true;
        }
        Vertex *dest=bank.stream+bank.used;
        bank.used+=6;
        float span=fminf(k+.025f,.24f);
        for (int j=0; j<6; ++j) {
            float off=(j==0 || j==2 || j==3 ? -.045f : .045f)/length;
            float t=(j==2 || j==3 || j==5) ? span : 0;
            dest[j]=(Vertex){.pos={tip.x+off*side.x-t*d.x,tip.y+off*side.y-t*d.y,tip.z+off*side.z-t*d.z}};
        }
        C3D_BufInfo *buf=C3D_GetBufInfo();
        BufInfo_Init(buf);
        BufInfo_Add(buf,dest,sizeof(Vertex),3,0x210);
        C3D_TexEnvColor(C3D_GetTexEnv(0),s->tint);
        C3D_DrawArrays(GPU_TRIANGLES,0,6);
    }
    if (active) {
        C3D_TexEnv *env=C3D_GetTexEnv(0);
        C3D_TexEnvSrc(env,C3D_Both,GPU_TEXTURE0,GPU_TEXTURE1,0);
        C3D_TexEnvFunc(env,C3D_Both,GPU_MODULATE);
        C3D_CullFace(GPU_CULL_BACK_CCW);
        C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
        C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
    }
}

static C3D_Tex *texture(uint16_t id) {
    if (!id) return NULL;
    const ImageEntry *t=bank.images+id-1;
    struct Image *empty=NULL;
    for (int i=0; i<128; ++i) {
        struct Image *im=bank.image+i;
        if (im->id==id) {
            im->last=bank.frame;
            return &im->tex;
        }
        if (!im->id) empty=im;
    }
    uint32_t bytes=t->width*t->height*2;
    while (!empty || bank.imageBytes+bytes>IMAGE_LIMIT) {
        struct Image *victim=NULL;
        for (int i=0; i<128; ++i) {
            struct Image *im=bank.image+i;
            if (im->id && im->last!=bank.frame && (!victim || im->last<victim->last)) victim=im;
        }
        if (!victim) return NULL;
        bank.imageBytes-=victim->tex.size;
        C3D_TexDelete(&victim->tex);
        victim->id=0;
        empty=victim;
    }
    C3D_Tex *tex=&empty->tex;
    if (!C3D_TexInit(tex,t->width,t->height,t->alpha ? GPU_RGBA5551 : GPU_RGB565)) return NULL;
    if (!readBlock(t->offset,tex->data,bytes)) {
        C3D_TexDelete(tex);
        return NULL;
    }
    C3D_TexFlush(tex);
    C3D_TexSetFilter(tex,GPU_LINEAR,GPU_LINEAR);
    C3D_TexSetWrap(tex,GPU_REPEAT,GPU_REPEAT);
    bank.imageBytes+=tex->size;
    empty->id=id;
    empty->last=bank.frame;
    return tex;
}

// Opaque actors must be in the depth buffer before drawing a field in front
// of them. The streamed vertices, indices and textures are pinned this frame.
typedef struct {
    C3D_Mtx matrix;
    const Vertex *vertices;
    const uint16_t *indices;
    C3D_Tex *texture;
    uint32_t count;
    uint8_t alpha;
    bool additive;
} Layer;
static Layer layers[VISIBLE*2];
static unsigned layerCount;

static void drawLayers(int transform) {
    if (!layerCount) return;
    C3D_TexEnv *env=C3D_GetTexEnv(0);
    C3D_TexEnvSrc(env,C3D_Alpha,GPU_TEXTURE0,GPU_CONSTANT,0);
    C3D_AlphaTest(false,GPU_ALWAYS,0);
    C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_COLOR);
    for (int pass=0; pass<2; ++pass) {
        C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_SRC_ALPHA,pass ? GPU_ONE : GPU_ONE_MINUS_SRC_ALPHA,GPU_ONE,GPU_ZERO);
        for (unsigned i=layerCount; i && C3D_GetCmdBufUsage()<.8f; --i) {
            Layer *l=layers+i-1;
            if (l->additive!=pass) continue;
            C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,transform,&l->matrix);
            C3D_BufInfo *buf=C3D_GetBufInfo();
            BufInfo_Init(buf);
            BufInfo_Add(buf,l->vertices,sizeof(Vertex),3,0x210);
            C3D_TexEnvColor(env,(uint32_t)l->alpha<<24);
            C3D_TexBind(0,l->texture);
            C3D_DrawElements(GPU_TRIANGLES,l->count,C3D_UNSIGNED_SHORT,l->indices);
        }
    }
    C3D_TexEnvSrc(env,C3D_Alpha,GPU_TEXTURE0,GPU_TEXTURE1,0);
    C3D_AlphaTest(true,GPU_GREATER,127);
    C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
}

static void drawPiece(const Rig *r, uint16_t override,const WorldObject *o,const C3D_Mtx *matrix) {
    if (!r->mesh->vertices) return;
    Vertex *dest=bank.stream+bank.used;
    bank.used+=r->mesh->vertices;
    bool field=peragusField(o);
    // Installed single-frame banks can still scroll and pulse the field.
    float scroll=0;
    if (field && r->mesh->parts && r->parts->texture && bank.images[r->parts->texture-1].additive<2) {
        scroll=world.clock*.29f;
        scroll-=floorf(scroll);
    }
    for (uint32_t i=0; i<r->mesh->vertices; ++i) {
        const Skin *src=r->skin+i;
        float xyz[3];
        skinPoint(src,xyz);
        dest[i]=(Vertex){{xyz[0],xyz[1],xyz[2]}, {src->uv[0],src->uv[1]+scroll}, {src->light,.5f}};
    }
    C3D_BufInfo *buf=C3D_GetBufInfo();
    BufInfo_Init(buf);
    BufInfo_Add(buf,dest,sizeof(Vertex),3,0x210);
    for (uint32_t i=0; i<r->mesh->parts; ++i) {
        const Part *p=r->parts+i;
        float alpha=bank.alpha[p->node];
        if (alpha<=.005f) continue;
        uint16_t image=override ? override : p->texture;
        bool additive=additivePart(o,p,image);
        uint32_t count=p->count;
        while (i+1<r->mesh->parts && (override || r->parts[i+1].texture==p->texture) &&
               bank.alpha[r->parts[i+1].node]==alpha && additivePart(o,r->parts+i+1,image)==additive)
            count+=r->parts[++i].count;
        if (field && image) {
            image=fieldFrame(image,world.clock);
            // The barrier stacks three overlapping planes in both directions.
            alpha*=.42f+.055f*sinf(world.clock*5);
        }
        C3D_Tex *tex=texture(image);
        if (!tex) continue;
        if (additive || alpha<.999f) {
            if (layerCount<VISIBLE*2)
                layers[layerCount++]=(Layer){*matrix,dest,r->indices+p->start,tex,count,
                                             (uint8_t)(fminf(alpha,1)*255+.5f),additive};
        } else {
            C3D_TexBind(0,tex);
            C3D_DrawElements(GPU_TRIANGLES,count,C3D_UNSIGNED_SHORT,r->indices+p->start);
        }
    }
}

typedef struct { uint32_t id; float score; } Choice;

static bool inView(const C3D_FVec plane[4],const WorldPos *pos,float radius) {
    for (int j=0;j<4;++j) {
        C3D_FVec p=plane[j];
        if (p.x*pos->x+p.y*pos->y+p.z*pos->z+p.w < -radius) return false;
    }
    return true;
}
static int choose(Choice *selected, MineView *view, const C3D_Mtx *vp, Point eye, const uint32_t *exclude, int count) {
    C3D_FVec plane[4]={FVec4_Add(vp->r[3],vp->r[0]), FVec4_Subtract(vp->r[3],vp->r[0]),
                       FVec4_Add(vp->r[3],vp->r[1]), FVec4_Subtract(vp->r[3],vp->r[1])};
    for (int j=0; j<4; ++j) {
        C3D_FVec p=plane[j];
        plane[j]=FVec4_Scale(p,1/sqrtf(p.x*p.x+p.y*p.y+p.z*p.z));
    }
    int n=0;
    for (uint32_t id=1; id<world.count && id<W_LIMIT; ++id) {
        const WorldObject *o=world.objects+id;
        if (o->type==W_TRIGGER) {
            if (!(o->flags&WF_TRAP) || view->count>=sizeof(view->mines)/sizeof(view->mines[0])) continue;
            float x=o->pos.x-eye.x,y=o->pos.y-eye.y,z=o->pos.z-eye.z;
            if (x*x+y*y+z*z<18*18 && inView(plane,&o->pos,.55f) && worldMineVisible(o))
                view->mines[view->count++]=o;
            continue;
        }
        const WorldPos *pos=placement(id,exclude,count);
        if (!pos) continue;
        Playback *play=state(id,o);
        uint32_t suit=play->stunt ? play->stunt : play->suit;
        if (!suit) continue;
        advance(play,o);
        const MeshEntry *mesh=bank.meshes+bank.suits[suit-1].piece[0].mesh-1;
        float radius=mesh->radius+(o->type==W_CREATURE ? 1.f : .25f);
        float x=pos->x-eye.x, y=pos->y-eye.y, z=pos->z-eye.z;
        float d=x*x+y*y+z*z;
        bool speaker=world.inDialog && (world.speaker==id || world.listener==id);
        if (!speaker && !play->stunt) {
            if (d>(65+radius)*(65+radius)) continue;
            if (!inView(plane,pos,radius)) continue;
        }
        float score=speaker || play->stunt ? -2 : partyActor(id) ? -1 : d/(1+fminf(radius,4));
        int at=n;
        while (at && score<selected[at-1].score) --at;
        if (at==VISIBLE) continue;
        if (n<VISIBLE) ++n;
        for (int j=n-1; j>at; --j) selected[j]=selected[j-1];
        selected[at]=(Choice){id,score};
    }
    return n;
}

static Point attachment(unsigned bone,WorldPos pos,float c,float s) {
    const Matrix *hook=bank.pose+bone;
    float x=hook->m[0][3],y=hook->m[1][3];
    return (Point){pos.x+c*x-s*y,pos.y+s*x+c*y,pos.z+hook->m[2][3]};
}
static void recordMuzzle(Playback *p, const Mesh *m, WorldPos pos, float yaw) {
    if (m->muzzle >= m->bones) return;
    Point at=attachment(m->muzzle,pos,cosf(yaw),sinf(yaw));
    p->muzzle=(WorldPoint){at.x,at.y,at.z};
    p->muzzleTime=world.clock;
}

static void drawObject(uint32_t id, const C3D_Mtx *vp, int transform) {
    const WorldObject *o=world.objects+id;
    Playback *p=bank.play+id;
    Suit outfit;
    const Suit *s;
    if (p->stunt) s=bank.suits+p->stunt-1;
    else if (o->type==W_CREATURE) {
        outfit=dress(p,worldGet(membersSlot(id,1)),worldGet(membersSlot(id,4)),worldGet(membersSlot(id,5)));
        s=&outfit;
    } else s=bank.suits+p->suit-1;
    Rig rigs[4]={0};
    if (!meshRig(s->piece[0].mesh,rigs)) return;
    const Mesh *body=rigs[0].mesh;
    uint32_t total=body->vertices;
    for (int i=1; i<4; ++i) {
        uint16_t mesh=s->piece[i].mesh;
        if (!mesh || body->hook[i-1]>=body->bones) continue;
        if (!meshRig(mesh,rigs+i)) return;
        total+=rigs[i].mesh->vertices;
    }
    if (total>STREAM_COUNT-bank.used) return;
    Sample anim=sample(rigs,p,o,id);
    if (!bodyPose(rigs,rigs[1].mesh ? rigs+1 : NULL,&anim,p,id)) return;
    C3D_Mtx matrix=*vp;
    WorldPos pos={0};
    float yaw=0;
    if (!worldTake(anim.clip)) {
        pos=o->pos;
        Mtx_Translate(&matrix,pos.x,pos.y,pos.z,true);
        // Creatures face local +Y, while GIT doors and props face -Y.
        yaw=(pos.yaw+(o->type==W_CREATURE ? -90 : 90))*TAU/360;
        Mtx_RotateZ(&matrix,yaw,true);
    }
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,transform,&matrix);
    recordMuzzle(p,body,pos,yaw);
    if (ordnanceEmitting(id)) {
        float c=cosf(yaw),sine=sinf(yaw);
        Point anchor[3];
        for (int i=0;i<3;i++) anchor[i]=body->hook[i]<body->bones ?
            attachment(body->hook[i],pos,c,sine) : (Point){pos.x,pos.y,pos.z+1};
        ordnanceAttach(id,anchor[0],anchor[1],anchor[2]);
    }
    Matrix hooks[3];
    for (int i=1; i<4; ++i) if (rigs[i].mesh) hooks[i-1]=bank.pose[body->hook[i-1]];
    drawPiece(rigs,s->piece[0].texture,o,&matrix);
    for (int i=1; i<4; ++i) if (rigs[i].mesh) {
        pose(rigs+i,i==1 ? anim : (Sample){0},hooks+i-1,NULL);
        if (i==2) recordMuzzle(p,rigs[i].mesh,pos,yaw);
        drawPiece(rigs+i,s->piece[i].texture,o,&matrix);
    }
}

void castDraw(const C3D_Mtx *vp, Point eye, C3D_Tex *shading, int transform,
              const uint32_t *exclude, int count) {
    if (!bank.file) return;
    ++bank.frame;
    bank.used=layerCount=0;
    Choice selected[VISIBLE];
    MineView view={.count=0};
    int n=choose(selected,&view,vp,eye,exclude,count);
    C3D_TexBind(1,shading);
    for (int i=0; i<n && C3D_GetCmdBufUsage()<.73f; ++i) {
        uint32_t id=selected[i].id;
        drawObject(id,vp,transform);
    }
    drawLayers(transform);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,transform,vp);
    drawShots(eye);
    bank.used+=ordnanceDraw(vp,&view,bank.stream+bank.used,STREAM_COUNT-bank.used);
    // All parts and effects occupy one contiguous stream. Citro3D
    // submits the queued draws only at frame end.
    if (bank.used) GSPGPU_FlushDataCache(bank.stream,bank.used*sizeof(Vertex));
}
#endif
