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

bool ordnanceOpen(void) { return glowInit(&glow); }
void ordnanceReset(void) { count=0; }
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
unsigned ordnanceDraw(const C3D_Mtx *vp,const MineView *view,Vertex *vertices,unsigned capacity) {
    while (count && world.clock-bursts[first].start>=.8f) {
        first=(first+1)%MAX_BURSTS;
        --count;
    }
    unsigned mines=capacity/MINE_VERTICES;
    if (mines>view->count) mines=view->count;
    if (!mines && (!count || capacity<BURST_VERTICES)) return 0;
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
