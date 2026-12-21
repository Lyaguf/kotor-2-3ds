#include "cinema.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define RAD (0.01745329252f)

typedef struct { char magic[4]; uint32_t clips, bodies, props, pulls, effects; } Header;
typedef struct {
    char module[12], model[20];
    uint32_t number, offset;
    float length;
    uint32_t positions, rotations;
} Clip;
typedef struct { float mod[3], saturation; int32_t scan, clairvoyance, sight, full, fury; } Effect;
typedef struct { float t, x, y, z; } Position;
typedef struct { float t, x, y, z, w; } Rotation;
_Static_assert(sizeof(Header)==24 && sizeof(Clip)==52 && sizeof(Effect)==36 &&
               sizeof(Position)==16 && sizeof(Rotation)==20, "CIN1 wire layout");

static struct {
    FILE *file;
    long start;
    Header h;
    float *bodies, *props, *pulls;
    Effect *effects;
    Clip *clips;
    Position *keys;
    const Clip *cached;
    bool (*sight)(WorldPos, WorldPos);
} bank;

typedef struct { uint32_t a, b; int side; } Pair;
static struct {
    const TalkInfo *info;
    const Clip *clip;
    float clock, wait, height, target, fov, pull;
    uint32_t speaker, listener, lastSpeaker, pairs;
    WorldPos previousA, previousB;
    Pair pair[4];
    int angle, side, walk, step, effect;
    unsigned char *angles;
    bool first[2], tracking;
} shot;
static struct {
    bool dialog, holdDialog, holdScript;
    float delay, length, time, from, to;
} fade;
static int video;
static CinemaFrame frame;

static float unit(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c; }
static bool same(const char *a, const char *b) {
    while (*a && lower(*a)==lower(*b)) { ++a; ++b; }
    return !*a && !*b;
}

static void lens(int id) {
    if (id < 0 || (uint32_t)id >= bank.h.effects) id = -1;
    if (id == frame.effect) return;
    frame.effect = id;
    static const Effect clear = {.mod={1,1,1}, .saturation=1};
    const Effect *e = id < 0 ? &clear : bank.effects+id;
    memcpy(frame.modulation, e->mod, sizeof(e->mod));
    frame.saturation = e->saturation;
    frame.scan = e->scan;
    frame.clairvoyance = e->clairvoyance;
    frame.forceSight = e->sight;
    frame.full = e->full;
    frame.fury = e->fury;
    // Single overlay for renderers without a saturation pass. The original
    // modulation and Force vision flags above remain available independently.
    float high = fmaxf(e->mod[0], fmaxf(e->mod[1], e->mod[2]));
    float low = fminf(e->mod[0], fminf(e->mod[1], e->mod[2]));
    for (int i=0; i<3; ++i) frame.tint[i] = high > low ? (e->mod[i]-low)/(high-low) : 0;
    frame.tint[3] = high > 0 ? unit((1-low/high)*(1-e->saturation)*0.5f) : 0;
    if (e->fury) { frame.tint[0]=1; frame.tint[3]=unit(0.1f*e->fury); }
    if (e->full || e->clairvoyance || e->sight) {
        frame.tint[0]=0.35f; frame.tint[1]=0.52f; frame.tint[2]=0.8f;
        frame.tint[3]=e->full ? 0.3f : 0.17f;
    }
}

void cinemaVideo(int effect) {
    video = effect;
    lens(effect >= 0 ? effect : shot.effect);
}

static void transition(float from, float to, float delay, float length,
                       float red, float green, float blue, bool dialog) {
    fade.dialog=dialog;
    fade.delay=fmaxf(0,delay);
    fade.length=fmaxf(0,length);
    fade.time=0;
    fade.from=from;
    fade.to=to;
    frame.fade[0]=unit(red); frame.fade[1]=unit(green); frame.fade[2]=unit(blue);
    frame.fade[3]=fade.delay || fade.length ? from : to;
}

void cinemaFade(bool out, float delay, float length, float r, float g, float b) {
    if (!out) fade.holdDialog=fade.holdScript=false;
    transition(frame.fade[3], out ? 1 : 0, delay, length, r, g, b, false);
}

void cinemaHold(bool untilScript) {
    if (untilScript) {
        fade.holdScript=true;
        if (fade.to==1) return; // let a preceding FadeOut finish
    } else fade.holdDialog=true;
    transition(1,1,0,0,0,0,0,false);
}

void cinemaLoad(void) {
    cinemaEnd();
    cinemaVideo(-1);
    transition(1,fade.holdScript || fade.holdDialog ? 1 : 0,0,1,0,0,0,false);
}

void cinemaEnd(void) {
    free(shot.angles);
    memset(&shot,0,sizeof(shot));
    shot.effect=-1;
    frame.active=false;
    frame.post=0;
    lens(video);
    if (fade.dialog && !fade.holdScript) transition(0,0,0,0,0,0,0,false);
}

void cinemaReset(void) {
    video=-1;
    memset(&frame,0,sizeof(frame));
    memset(&fade,0,sizeof(fade));
    cinemaEnd();
}

void cinemaClose(void) {
    cinemaReset();
    free(bank.bodies);
    free(bank.keys);
    memset(&bank,0,sizeof(bank));
}

bool cinemaOpen(FILE *file, uint32_t length) {
    cinemaClose();
    Header h;
    long start=ftell(file);
    if (start<0 || length<sizeof(h) || fread(&h,sizeof(h),1,file)!=1 || memcmp(h.magic,"CIN1",4)) return false;
    uint64_t bytes=((uint64_t)h.bodies+h.props+h.pulls)*4 + (uint64_t)h.effects*sizeof(Effect)
                 + (uint64_t)h.clips*sizeof(Clip);
    if (!bytes || bytes>length-sizeof(h)) return false;
    bank.bodies=malloc((size_t)bytes);
    if (!bank.bodies || fread(bank.bodies,1,(size_t)bytes,file)!=bytes) goto fail;
    bank.props=bank.bodies+h.bodies;
    bank.pulls=bank.props+h.props;
    bank.effects=(Effect *)(bank.pulls+h.pulls);
    bank.clips=(Clip *)(bank.effects+h.effects);
    uint32_t largest=0;
    uint64_t next=sizeof(h)+bytes;
    for (uint32_t i=0; i<h.clips; ++i) {
        const Clip *c=bank.clips+i;
        uint64_t n=(uint64_t)c->positions*sizeof(Position)+(uint64_t)c->rotations*sizeof(Rotation);
        if (!c->positions || !c->rotations || !isfinite(c->length) || c->length<=0 ||
            c->module[11] || c->model[19] || c->offset!=next || next+n>length) goto fail;
        next+=n;
        if (n>largest) largest=(uint32_t)n;
    }
    if (next!=length || (largest && !(bank.keys=malloc(largest)))) goto fail;
    bank.file=file; bank.start=start; bank.h=h;
    return true;
fail:
    cinemaClose();
    return false;
}

void cinemaSight(bool (*sight)(WorldPos,WorldPos)) { bank.sight=sight; }

static const Clip *take(const char *name, uint32_t number) {
    const Clip *found=NULL;
    for (uint32_t i=0; i<bank.h.clips; ++i) {
        const Clip *c=bank.clips+i;
        if (number!=c->number || !same(c->model,name)) continue;
        if (!c->module[0]) found=c;
        else if (same(c->module,world.module)) { found=c; break; }
    }
    if (found && found!=bank.cached) {
        bank.cached=NULL;
        size_t bytes=found->positions*sizeof(Position)+found->rotations*sizeof(Rotation);
        if (fseek(bank.file,bank.start+found->offset,SEEK_SET) || fread(bank.keys,1,bytes,bank.file)!=bytes)
            return NULL;
        bank.cached=found;
    }
    return found;
}

static void aim(void) {
    float x=frame.focus.x-frame.pos.x, y=frame.focus.y-frame.pos.y, z=frame.focus.z-frame.pos.z;
    frame.pos.yaw=atan2f(y,x)/RAD;
    frame.pitch=atan2f(z,sqrtf(x*x+y*y))/RAD;
    frame.up=(WorldPoint){0,0,1};
    frame.roll=0;
    frame.active=true;
}

static bool placed(int id) {
    if (id<0) return false;
    for (uint32_t i=0; i<world.cameraCount; ++i) {
        const WorldCamera *c=world.cameras+i;
        if (c->id!=(uint32_t)id) continue;
        float a=c->pos.yaw*RAD, p=c->pitch*RAD;
        float x=cosf(a), y=sinf(a), z=sinf(p), h=cosf(p);
        frame.pos=c->pos;
        frame.focus=(WorldPos){c->pos.x+x*h,c->pos.y+y*h,c->pos.z+z,0};
        frame.up=(WorldPoint){-x*z,-y*z,h};
        frame.pitch=c->pitch; frame.roll=0; frame.fov=c->fov;
        frame.active=true;
        shot.tracking=false;
        shot.angle=6;
        return true;
    }
    return false;
}

void cinemaCamera(int id) { if (shot.info) placed(id); }

// Binary search the two independently timed controllers, including a held
// final key and exporter duplicates. The camera looks along local -Z, +Y up.
static void animate(void) {
    const Position *p=bank.keys;
    const Rotation *q=(const Rotation *)(p+shot.clip->positions);
    float t=shot.clock;
    uint32_t lo=0, hi=shot.clip->positions;
    while (lo+1<hi) {
        uint32_t mid=lo+(hi-lo)/2;
        if (p[mid].t<=t) lo=mid; else hi=mid;
    }
    Position a=p[lo], b=p[hi<shot.clip->positions ? hi : lo];
    float s=b.t>a.t ? unit((t-a.t)/(b.t-a.t)) : 0;
    frame.pos=(WorldPos){a.x+s*(b.x-a.x),a.y+s*(b.y-a.y),a.z+s*(b.z-a.z),0};
    lo=0; hi=shot.clip->rotations;
    while (lo+1<hi) {
        uint32_t mid=lo+(hi-lo)/2;
        if (q[mid].t<=t) lo=mid; else hi=mid;
    }
    Rotation u=q[lo], v=q[hi<shot.clip->rotations ? hi : lo];
    s=v.t>u.t ? unit((t-u.t)/(v.t-u.t)) : 0;
    float dot=u.x*v.x+u.y*v.y+u.z*v.z+u.w*v.w;
    float l=1-s, r=s, d=fabsf(dot);
    if (d<0.9995f) {
        float angle=acosf(d), inv=1/sinf(angle);
        l=sinf(l*angle)*inv; r=sinf(r*angle)*inv;
    }
    if (dot<0) r=-r;
    float x=l*u.x+r*v.x, y=l*u.y+r*v.y, z=l*u.z+r*v.z, w=l*u.w+r*v.w;
    float k=2/(x*x+y*y+z*z+w*w);
    frame.focus=(WorldPos){frame.pos.x-k*(x*z+w*y),frame.pos.y+k*(w*x-y*z),
                           frame.pos.z+k*(x*x+y*y)-1,0};
    aim();
    frame.up=(WorldPoint){k*(x*y-z*w),1-k*(x*x+z*z),k*(y*z+w*x)};
    frame.roll=atan2f(k*(x*z-w*y),frame.up.z)/RAD;
    frame.fov=shot.fov;
}

static WorldPos anchor(const WorldObject *o) {
    WorldPos p=o->pos;
    float h=0;
    if (o->type==W_CREATURE && o->appearance<bank.h.bodies) h=bank.bodies[o->appearance];
    if (o->type==W_PLACEABLE && o->appearance<bank.h.props) h=bank.props[o->appearance];
    p.z+=h>0 ? h : o->type==W_CREATURE ? 1.7f : 1;
    return p;
}

// Odyssey line-of-action construction and shot walk:
// https://github.com/kjk-engine/kjk/blob/master/docs/DIALOGUE.md#the-conversation-screen
static void compose(WorldPos a, WorldPos b, int angle, int side) {
    float x=a.x-b.x, y=a.y-b.y, z=a.z-b.z, h=x*x+y*y;
    if (h<0.0001f) {
        x=-cosf(a.yaw*RAD); y=-sinf(a.yaw*RAD); z=0; h=1;
        b=(WorldPos){a.x-x,a.y-y,a.z,0};
    }
    float range=sqrtf(h+z*z), lift=shot.height, scale;
    if (angle==1) {
        float inv=1/sqrtf(h);
        x*=inv; y*=inv; z=0;
        frame.focus=(WorldPos){a.x-x*0.2f,a.y-y*0.2f,a.z-0.04f,0};
        scale=0.5f+shot.pull;
    } else if (angle==2) {
        z-=0.05f*range;
        frame.focus=(WorldPos){b.x+x*0.3f,b.y+y*0.3f,b.z+z*0.3f-range*0.05f,0};
        scale=0.8f+0.15f/sqrtf(h+z*z);
    } else {
        frame.focus=(WorldPos){b.x+x*0.5f,b.y+y*0.5f,b.z+z*0.5f-range*0.2f,0};
        scale=1.5f; lift+=0.3f*range;
    }
    float c=angle==3 ? 0 : 0.8660254f, s=side*(angle==3 ? 1 : 0.5f);
    frame.focus.z+=shot.target;
    frame.pos=(WorldPos){frame.focus.x-scale*(x*c-y*s),frame.focus.y-scale*(y*c+x*s),
                         frame.focus.z-scale*z+lift,0};
}

static bool visible(WorldPos a, WorldPos b, int angle, int side) {
    compose(a,b,angle,side);
    return bank.sight(frame.pos,a) && (angle!=3 || (bank.sight(frame.pos,b) && bank.sight(frame.pos,frame.focus)));
}

static int pickSide(WorldPos a, WorldPos b) {
    for (unsigned i=0; i<4; ++i) {
        Pair p=shot.pair[i];
        if (p.a==shot.speaker && p.b==shot.listener) return p.side;
        if (p.a==shot.listener && p.b==shot.speaker) return -p.side;
    }
    int side=-1;
    if (bank.sight) {
        int best=-1;
        for (int s=-1; s<=1; s+=2) {
            int score=visible(a,b,3,s);
            score+=visible(a,b,2,s);
            score+=visible(b,a,2,-s);
            if (score>best) { best=score; side=s; }
            if (score==3) break;
        }
    }
    shot.pair[shot.pairs++ % 4]=(Pair){shot.speaker,shot.listener,side};
    return side;
}

static void track(void) {
    WorldObject *s=worldGet(shot.speaker), *l=worldGet(shot.listener);
    if (!s) s=l ? l : worldGet(worldPC());
    if (!s) { frame.active=false; return; }
    WorldPos a=anchor(s), b=l ? anchor(l) : a;
    if (shot.side && frame.active && !memcmp(&a,&shot.previousA,sizeof(a)) &&
        !memcmp(&b,&shot.previousB,sizeof(b))) return;
    shot.previousA=a; shot.previousB=b;
    if (!shot.side) {
        if (!l || s==l) shot.angle=1;
        shot.side=pickSide(a,b);
        if (bank.sight && !visible(a,b,shot.angle,shot.side)) {
            shot.angle=1;
            if (!visible(a,b,1,shot.side)) shot.side=-shot.side;
        }
    }
    compose(a,b,shot.angle,shot.side);
    frame.fov=shot.fov;
    aim();
}

void cinemaSeed(const char *ref) {
    uint32_t hash=0, power=1;
    for (; ref && *ref; ++ref) {
        hash+=(uint32_t)lower(*ref)*(power+1);
        power=power<=UINT32_C(100000000) ? power*10 : UINT32_C(0x80000000);
    }
    shot.walk=(int)(hash%19);
    shot.step=(int)(hash%5+1)*(hash&1 ? 1 : -1);
}

void cinemaBegin(const TalkInfo *info) {
    cinemaEnd();
    shot.info=info;
    shot.first[0]=shot.first[1]=true;
    shot.angles=calloc((size_t)info->entry_count+info->reply_count,1);
    cinemaSeed(info->vo_id);
    if (fade.holdDialog) {
        fade.holdDialog=false;
        if (!fade.holdScript) cinemaFade(false,0,1,0,0,0);
    }
}

static int preset(const TalkNode *n) {
    static const unsigned char sequence[19]={1,3,1,3,2,2,1,3,1,2,1,2,1,3,2,3,1,1,1};
    unsigned char *slot=NULL;
    if (shot.angles && n->index<(n->reply ? shot.info->reply_count : shot.info->entry_count))
        slot=&shot.angles[n->index+(n->reply ? shot.info->entry_count : 0)];
    if (slot && *slot) return *slot;
    int angle=shot.first[n->reply] ? 2 : sequence[shot.walk];
    shot.first[n->reply]=false;
    shot.walk+=shot.step;
    if (shot.walk<0) shot.walk=18;
    if (shot.walk>18) shot.walk=0;
    if (slot) *slot=(unsigned char)angle;
    return angle;
}

static float camera(const TalkNode *n, uint32_t speaker, uint32_t listener) {
    int angle=n->camera_angle, normal=preset(n);
    if (angle==5 && frame.active) return 0;
    shot.effect=n->camera_effect;
    lens(shot.effect>=0 ? shot.effect : video);
    if (angle==6 && placed(n->camera_id)) return 0;
    shot.fov=n->camera_fov>0 && n->camera_fov<180 ? n->camera_fov : 55;
    if (angle==4 && shot.info->camera_model && *shot.info->camera_model) {
        int id=n->camera_anim;
        const Clip *c=id>=1000 && id<1600 ? take(shot.info->camera_model,1+(id-1000)%200) : NULL;
        // 1000/1400 carry the previous take. Repeating a still-running 1200
        // cue must not rewind the flight at every subtitle or silent reply.
        if (c) {
            if (c!=shot.clip || (id>=1200 && id<1400 && shot.clock>=c->length)) shot.clock=0;
            shot.clip=c;
        } else if (!bank.cached) shot.clip=NULL;
        if (shot.clip) {
            shot.angle=4; shot.tracking=false;
            animate();
            return shot.clip->length-shot.clock;
        }
    }
    if (angle==4 && n->camera_id>=0 && placed(n->camera_id)) return 0;
    // Consecutive two-shots can change actors (HK502 to HK501). Rebind
    // the pair; pickSide preserves the line of action for returning pairs.
    shot.angle=angle>=1 && angle<=3 ? angle : normal;
    shot.tracking=true;
    shot.speaker=speaker; shot.listener=listener; shot.side=0;
    shot.height=n->camera_height; shot.target=n->target_height;
    shot.pull=0;
    const WorldObject *actor=worldGet(speaker);
    for (uint32_t i=0; i<n->animation_count; ++i) {
        const TalkAnimation *a=n->animations+i;
        if (a->animation<10000 || (uint32_t)(a->animation-10000)>=bank.h.pulls) continue;
        if (!*a->participant || same(a->participant,"speaker") ||
            (actor && same(a->participant,actor->tag)) || (speaker==worldPC() && same(a->participant,"player")) ||
            ((!n->speaker || !*n->speaker) && same(a->participant,"owner")))
            shot.pull=bank.pulls[a->animation-10000];
    }
    track();
    return 0;
}

float cinemaNode(const TalkNode *n, uint32_t speaker, uint32_t listener) {
    if (!shot.info) return 0;
    shot.wait=0;
    shot.lastSpeaker=speaker;
    frame.post=n->post_process ? n->post_process : shot.info->post_process;
    if (n->fade_type>=1 && n->fade_type<=4 && !fade.holdScript) {
        bool out=n->fade_type==1 || n->fade_type==4;
        float length=n->fade_type<3 ? 0 : n->fade_length;
        transition(n->fade_type==3 ? 1 : frame.fade[3],out ? 1 : 0,n->fade_delay,length,
                   n->fade_color[0],n->fade_color[1],n->fade_color[2],true);
        if (n->wait_flags&8) shot.wait=fade.delay+fade.length;
    }
    if (n->reply && !n->camera_angle && !n->duration_ms && n->camera_effect<0) {
        preset(n);
        return 0;
    }
    float left=camera(n,speaker,listener);
    if ((n->wait_flags&1) && left>shot.wait) shot.wait=left;
    return left;
}

void cinemaChoices(const TalkNode *firstReply) {
    if (shot.info && firstReply) camera(firstReply,worldPC(),shot.lastSpeaker);
}

bool cinemaWaiting(void) { return shot.wait>0; }

const CinemaFrame *cinemaTick(float dt) {
    if (dt>0) {
        if (shot.wait>0) shot.wait-=dt;
        if (fade.time<fade.delay+fade.length) {
            fade.time+=dt;
            if (fade.time>=fade.delay) {
                float u=fade.length ? unit((fade.time-fade.delay)/fade.length) : 1;
                frame.fade[3]=fade.from+(fade.to-fade.from)*u;
            }
        }
        if (shot.clip && shot.clock<shot.clip->length) {
            shot.clock=fminf(shot.clock+dt,shot.clip->length);
            if (shot.angle==4) animate();
        }
    }
    if (shot.tracking) track();
    return &frame;
}
