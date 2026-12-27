#include "ordnance.h"
#include "glow.h"
#include "members.h"

// VFX_FNF_GRENADE_* and VFX_COM_DROID_EXPLOSION_* in nwscript.
typedef struct { const char *sound; u32 color; } Blast;
static const Blast blasts[]={
    {"cb_gr_fragment",0x206aff}, {"cb_gr_stun",0xffe6c0}, {"cb_gr_thermal",0x153bff},
    {"cb_gr_poison",0x39e286}, {"cb_gr_sonic",0xffca65}, {"cb_gr_sticky",0x70d1ed},
    {"cb_gr_cryoban",0xffef99}, {"cb_gr_plasma",0x7b38ff}, {"cb_gr_ion",0xff8837},
    {"v_drdexpld_01",0x207aff}, {"v_drdexpld_02",0x369cff}
};
enum { SPARKS=12, MAX_BURSTS=12, MINE_VERTICES=8*9+12, BURST_VERTICES=(SPARKS+4)*6 };
typedef struct { Point center; float start; u32 color; } Burst;
static Burst bursts[MAX_BURSTS];
static unsigned first,count;
static C3D_Tex glow;

enum { MAX_BEAMS=16, MAX_IMPACTS=24, STEPS=12, FORK=4,
       BEAM_VERTICES=(2*STEPS+FORK+2)*6, IMPACT_VERTICES=10*6 };
typedef struct {
    uint32_t source,target;
    WorldPos at;
    Point origin;
    int node;
    float start,seconds,attached;
    u32 color;
    bool electric;
} Beam;
typedef enum { SPARK, AURA, WAVE, CLOUD } Shape;
typedef struct { uint32_t target; WorldPos at; float start; u32 color; Shape shape; } Impact;
static Beam beams[MAX_BEAMS];
static Impact impacts[MAX_IMPACTS];
static unsigned beamCount,impactCount;

bool ordnanceOpen(void) { return glowInit(&glow); }
void ordnanceReset(void) { count=beamCount=impactCount=0; }
void ordnanceClose(void) {
    if (glow.data) C3D_TexDelete(&glow);
    glow=(C3D_Tex){0};
    ordnanceReset();
}
const char *ordnanceBurst(Point center,int effect) {
    const Blast *b;
    if (effect>=3003 && effect<=3011) b=blasts+(effect-3003);
    else if (effect==4034 || effect==4035) b=blasts+9+(effect-4034);
    else return NULL;
    bursts[(first+count)%MAX_BURSTS]=(Burst){center,world.clock,b->color};
    if (count<MAX_BURSTS) ++count;
    else first=(first+1)%MAX_BURSTS;
    return b->sound;
}

// The visualeffects table is sparse. These are script IDs, not row indices.
bool ordnanceImpact(uint32_t target,WorldPos at,int effect) {
    u32 color;
    Shape shape=AURA;
    switch (effect) {
        case 1007: case 1008: case 1021: case 1028: case 1035: case 1036: case 2067:
            color=0xff994d; shape=SPARK; break;
        case 1001: case 1005: case 1019: case 9008: color=0x9cff63; break;
        case 1003: case 1004: case 1006: case 1009: case 1041: case 1042: case 1043:
            color=0xfd46be; shape=CLOUD; break;
        case 1014: case 1017: case 1018: case 2007: case 3001:
            color=0xffdd94; shape=WAVE; break;
        case 9005: case 9006: case 9007: color=0x6773ff; shape=WAVE; break;
        case 1012: case 1032: case 4036: case 4037:
            color=0x64abff; shape=SPARK; break;
        case 1031: case 1033: case 1034: case 1040: case 2008: case 2025: case 9009:
            color=0xff89ca; shape=CLOUD; break;
        case 9003: case 9004: case 9011: case 9012: case 9013: case 2024:
            color=0x594aff; break;
        case 1010: case 1011: case 1015: case 1020: case 1022: case 1025: case 1026: case 1027:
        case 2004: case 2031: case 2064: case 9000: case 9001: case 9002:
            color=0xffdb55; break;
        default: return false;
    }
    // Linked effects can apply an impact multiple times to the same target.
    for (unsigned i=0;i<impactCount;i++)
        if (target!=W_INVALID && impacts[i].target==target && impacts[i].shape==shape &&
            impacts[i].start==world.clock) return true;
    if (impactCount<MAX_IMPACTS)
        impacts[impactCount++]=(Impact){target,at,world.clock,color,shape};
    return true;
}

const char *ordnanceBeam(uint32_t source,int node,uint32_t target,WorldPos at,int effect,float duration) {
    if (!worldGet(source) || beamCount==MAX_BEAMS) return NULL;
    Beam *b=&beams[beamCount++];
    *b=(Beam){.source=source,.node=node,.target=target,.at=at,.start=world.clock,
              .seconds=duration>0 ? duration : .7f,.attached=-1,.color=0xff8649,.electric=true};
    const char *sound="v_pro_lightning";
    switch (effect) {
        case 2026: case 2029: b->color=0xd636ed; b->electric=false; sound="v_bem_drainlife"; break;
        case 2027: case 2028: case 2065: b->color=0xffe251; sound="v_bem_droiddisbl"; break;
        case 2049: case 2050: b->color=0xffb03d; sound="v_bem_ionray"; break;
        case 2051: b->color=0xffef99; b->electric=false; sound="v_bem_coldray"; break;
        case 2052: b->color=0xffdd7e; sound="v_bem_stunray"; break;
        case 2053: b->color=0x1d68ff; b->electric=false; sound="v_bem_flamespray"; break;
        case 2037: case 2038: case 2061: case 2066: break; // Lightning, Storm, Shock
        default: b->electric=false; sound=NULL; break;
    }
    // One sound per discharge, even when Storm hits a roomful of enemies.
    for (unsigned i=0;i+1<beamCount;i++)
        if (beams[i].source==source && beams[i].start==world.clock) return NULL;
    return sound;
}

bool ordnanceEmitting(uint32_t actor) {
    for (unsigned i=0;i<beamCount;i++)
        if (beams[i].source==actor && beams[i].node!=BODY_CHEST) return true;
    return false;
}
void ordnanceAttach(uint32_t actor,Point head,Point right,Point left) {
    for (unsigned i=0;i<beamCount;i++) {
        Beam *b=beams+i;
        if (b->source!=actor || b->node==BODY_CHEST) continue;
        // The stock castout1 gesture extends the left hand.
        b->origin=b->node==BODY_HEAD ? head : b->node==BODY_RIGHT ? right : left;
        b->attached=world.clock;
    }
}

typedef struct { Vertex *v; unsigned used; Point right,up; } Stream;
static Point offset(Point p,Point v,float scale) {
    return (Point){p.x+scale*v.x,p.y+scale*v.y,p.z+scale*v.z};
}
static void quad(Stream *s,Point p,Point x,Point y,bool ring) {
    static const s8 corners[6][2]={{-1,-1},{1,-1},{1,1},{1,1},{-1,1},{-1,-1}};
    for (int j=0;j<6;++j) {
        int a=corners[j][0],b=corners[j][1];
        s->v[s->used++]=(Vertex){.pos=offset(offset(p,x,a),y,b),.uv={(ring?.75f:.25f)+a*.24f,.5f+b*.49f}};
    }
}
static void sprite(Stream *s,Point p,float w,float h) {
    quad(s,p,(Point){s->right.x*w,s->right.y*w,0},(Point){s->up.x*h,s->up.y*h,s->up.z*h},false);
}
static void drawBatch(const Stream *s,unsigned start,u32 color) {
    C3D_TexEnvColor(C3D_GetTexEnv(0),color);
    C3D_DrawArrays(GPU_TRIANGLES,start,s->used-start);
}
static const Point circle[8]={{1,0,0},{.707f,.707f,0},{0,1,0},{-.707f,.707f,0},
                              {-1,0,0},{-.707f,-.707f,0},{0,-1,0},{.707f,-.707f,0}};
static void casing(Stream *s,WorldPos p,bool lid) {
    Point base={p.x,p.y,p.z-.04f},top={p.x,p.y,p.z+.15f};
    for (int i=0;i<8;i++) {
        Point a=circle[i],b=circle[(i+1)%8];
        Vertex l={.pos=offset(top,a,.16f)},r={.pos=offset(top,b,.16f)};
        if (lid) s->v[s->used++]=(Vertex){.pos=top};
        else {
            Vertex x={.pos=offset(base,a,.26f)},y={.pos=offset(base,b,.26f)};
            s->v[s->used++]=x; s->v[s->used++]=y; s->v[s->used++]=l; s->v[s->used++]=y;
        }
        s->v[s->used++]=l; s->v[s->used++]=r;
    }
}
static void burst(Stream *s,const Burst *b) {
    float t=(world.clock-b->start)/.8f,fade=1-t;
    Point p=b->center;
    p.z+=.14f;
    unsigned start=s->used;
    float radius=.28f+2.2f*t*(2-t);
    quad(s,p,(Point){radius,0,0},(Point){0,radius,0},true);
    p.z+=.55f*t;
    sprite(s,p,.45f+1.25f*t,.42f+1.55f*t);
    for (int i=0;i<SPARKS;++i) {
        Point v=circle[i%8];
        v.z=.3f+.44f*(i%5);
        Point q=offset(p,v,t*(i<8?1.8f:1.1f));
        q.z-=1.85f*t*t;
        if (q.z<b->center.z) continue;
        sprite(s,q,.085f*fade,.14f*fade);
    }
    drawBatch(s,start,b->color|((u32)(255*fade)<<24));
    if (t<.48f) {
        start=s->used;
        float r=.25f+.85f*t;
        sprite(s,p,r,r); sprite(s,p,r*2,.14f);
        drawBatch(s,start,0xffffff|((u32)(255*(1-t/.48f))<<24));
    }
}
static Point center(uint32_t actor,WorldPos at) {
    const WorldObject *o=worldGet(actor);
    if (o) at=o->pos;
    float height=o && o->type==W_CREATURE ? (o->race==5 ? .68f : 1.05f) : .15f;
    return (Point){at.x,at.y,at.z+height};
}

static void impact(Stream *s,const Impact *v) {
    unsigned start=s->used;
    Point p=center(v->target,v->at);
    float t=(world.clock-v->start)/.72f;
    if (v->shape==WAVE) {
        float r=.25f+2.6f*t;
        quad(s,p,(Point){r,0,0},(Point){0,r,0},true);
        sprite(s,p,.45f,.45f);
    } else {
        float radius=v->shape==SPARK ? .12f+.78f*t : .42f;
        if (v->shape==AURA) {
            p.z+=1.3f*t-.65f;
            quad(s,p,(Point){.61f,0,0},(Point){0,.61f,0},true);
        } else if (v->shape==CLOUD) p.z+=.45f;
        sprite(s,p,.65f,.7f);
        for (int i=0;i<8;i++) {
            Point q=offset(p,circle[i],radius);
            q.z+=(i%3-1)*(.18f+.3f*t);
            sprite(s,q,.08f,.18f);
        }
    }
    drawBatch(s,start,v->color|((u32)(255*(1-t))<<24));
}

// Sample the horizontal falloff through the centre of the glow texture.
// The width vector lies in the camera plane, perpendicular to the segment.
static void ribbon(Stream *s,Point a,Point b,float radius) {
    Point d={b.x-a.x,b.y-a.y,b.z-a.z};
    float x=d.x*s->right.x+d.y*s->right.y,y=d.x*s->up.x+d.y*s->up.y+d.z*s->up.z;
    float scale=radius/sqrtf(x*x+y*y+.000001f);
    Point w=offset(offset((Point){0},s->right,-y*scale),s->up,x*scale);
    Vertex l={.pos=offset(a,w,-1),.uv={.01f,.5f}},r={.pos=offset(a,w,1),.uv={.49f,.5f}};
    Vertex u={.pos=offset(b,w,-1),.uv={.01f,.5f}},v={.pos=offset(b,w,1),.uv={.49f,.5f}};
    Vertex *out=s->v+s->used;
    out[0]=l; out[1]=r; out[2]=v; out[3]=v; out[4]=u; out[5]=l;
    s->used+=6;
}
static void discharge(Stream *s,const Beam *b) {
    float age=world.clock-b->start;
    Point p=b->attached==world.clock ? b->origin : center(b->source,(WorldPos){0});
    Point q=center(b->target,b->at),d={q.x-p.x,q.y-p.y,q.z-p.z};
    Point path[STEPS+1];
    path[0]=p; path[STEPS]=q;
    // Local, quantized noise: pausing freezes the arc and rendering never
    // consumes a gameplay die roll.
    u32 seed=(u32)(age*24)+31*b->target+997*b->source;
    float width=fminf(.28f,.06f+.04f*sqrtf(d.x*d.x+d.y*d.y+d.z*d.z));
    for (int j=1;j<STEPS;j++) {
        Point v=offset(p,d,(float)j/STEPS);
        seed=1664525u*seed+1013904223u;
        Point dir=circle[b->electric ? seed>>29 : ((u32)(age*20)+j)%8];
        path[j]=offset(offset(v,s->right,width*dir.x),s->up,width*dir.y);
    }
    unsigned start=s->used;
    for (int j=0;j<STEPS;j++) ribbon(s,path[j],path[j+1],.11f);
    if (b->electric) {
        Point prev=path[4];
        for (int j=1;j<=FORK;j++) {
            Point v=offset(path[j+4],s->up,-width*j*.75f);
            ribbon(s,prev,v,.044f);
            prev=v;
        }
    }
    sprite(s,p,.33f,.33f); sprite(s,q,.54f,.54f);
    float fade=fminf(1,(b->seconds-age)*8);
    drawBatch(s,start,b->color|((u32)(235*fade)<<24));
    start=s->used;
    for (int j=0;j<STEPS;j++) ribbon(s,path[j],path[j+1],.035f);
    drawBatch(s,start,0xffffff|((u32)(225*fade)<<24));
}
unsigned ordnanceDraw(const C3D_Mtx *vp,const MineView *view,Vertex *vertices,unsigned capacity) {
    while (count && world.clock-bursts[first].start>=.8f) {
        first=(first+1)%MAX_BURSTS;
        --count;
    }
    for (unsigned i=0;i<beamCount;) {
        if (world.clock-beams[i].start>=beams[i].seconds || !worldGet(beams[i].source))
            beams[i]=beams[--beamCount];
        else ++i;
    }
    for (unsigned i=0;i<impactCount;) {
        if (world.clock-impacts[i].start>=.72f) impacts[i]=impacts[--impactCount];
        else ++i;
    }
    unsigned mines=capacity/MINE_VERTICES;
    if (mines>view->count) mines=view->count;
    if (!mines && (!count || capacity<BURST_VERTICES) && (!beamCount || capacity<BEAM_VERTICES) &&
        (!impactCount || capacity<IMPACT_VERTICES)) return 0;
    C3D_FVec f=vp->r[3];
    float h=sqrtf(f.x*f.x+f.y*f.y);
    Point right=h>.0001f ? (Point){f.y/h,-f.x/h,0} : (Point){1,0,0};
    Stream s={.v=vertices,.right=right,.up={right.y*f.z,-right.x*f.z,h}};
    C3D_BufInfo *buf=C3D_GetBufInfo();
    BufInfo_Init(buf);
    BufInfo_Add(buf,vertices,sizeof(Vertex),3,0x210);
    C3D_CullFace(GPU_CULL_NONE);
    if (mines) {
        C3D_TexEnv *env=C3D_GetTexEnv(0);
        C3D_TexEnvSrc(env,C3D_Both,GPU_CONSTANT,0,0);
        C3D_TexEnvFunc(env,C3D_Both,GPU_REPLACE);
        for (int lid=0;lid<2;lid++) {
            unsigned start=s.used;
            for (unsigned j=0;j<mines;j++) casing(&s,view->mines[j]->pos,lid);
            drawBatch(&s,start,lid?0xff827769:0xff312c26);
        }
    }
    C3D_TexBind(0,&glow);
    C3D_TexEnv *env=C3D_GetTexEnv(0);
    C3D_TexEnvSrc(env,C3D_Both,GPU_TEXTURE0,GPU_CONSTANT,0);
    C3D_TexEnvFunc(env,C3D_Both,GPU_MODULATE);
    C3D_AlphaTest(false,GPU_ALWAYS,0);
    C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_COLOR);
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_SRC_ALPHA,GPU_ONE,GPU_ONE,GPU_ZERO);
    for (unsigned j=0;j<beamCount && s.used+BEAM_VERTICES<=capacity && C3D_GetCmdBufUsage()<.86f;j++)
        discharge(&s,beams+j);
    for (unsigned j=0;j<impactCount && s.used+IMPACT_VERTICES<=capacity && C3D_GetCmdBufUsage()<.86f;j++)
        impact(&s,impacts+j);
    for (unsigned j=0;j<count && s.used+BURST_VERTICES<=capacity && C3D_GetCmdBufUsage()<.86f;j++)
        burst(&s,&bursts[(first+j)%MAX_BURSTS]);
    if (mines) {
        float pulse=.23f+.065f*sinf(world.clock*8);
        for (unsigned j=0;j<mines && s.used+12<=capacity && C3D_GetCmdBufUsage()<.88f;j++) {
            const WorldObject *o=view->mines[j];
            Point p={o->pos.x,o->pos.y,o->pos.z+.11f};
            unsigned start=s.used;
            quad(&s,p,(Point){.48f,0,0},(Point){0,.48f,0},true);
            p.z+=.095f;
            sprite(&s,p,pulse,pulse);
            drawBatch(&s,start,membersInParty(o->owner)?0xffffe046:0xff1624ff);
        }
    }
    C3D_TexEnvSrc(C3D_GetTexEnv(0),C3D_Both,GPU_TEXTURE0,GPU_TEXTURE1,0);
    C3D_AlphaTest(true,GPU_GREATER,127);
    C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
    C3D_CullFace(GPU_CULL_BACK_CCW);
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
    return s.used;
}
