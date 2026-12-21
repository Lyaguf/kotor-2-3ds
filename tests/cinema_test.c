#include "cinema.h"
#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

World world;
static WorldObject actors[W_FIRST+2];
static FILE *input;
static unsigned totalShots, graphs, nodes, clips, samples, staticNodes, missingStatic, globalStatic,
                moving, missingMoving, fades, effects;

static void readBytes(void *dst, size_t n) {
    if (n) assert(fread(dst,1,n,input)==n);
}

static uint32_t count(void) {
    uint32_t n;
    readBytes(&n,sizeof(n));
    return n;
}

static void nearValue(float actual, float expected) {
    if (!(fabsf(actual-expected)<0.0005f)) {
        fprintf(stderr,"expected %.7f, got %.7f (shot %u, clip %u, sample %u)\n",
                expected,actual,totalShots,clips,samples);
        abort();
    }
}

static void pose(const CinemaFrame *f, const float *ref) {
    assert(f->active);
    nearValue(f->pos.x,ref[0]); nearValue(f->pos.y,ref[1]); nearValue(f->pos.z,ref[2]);
    nearValue(f->focus.x-f->pos.x,ref[3]); nearValue(f->focus.y-f->pos.y,ref[4]);
    nearValue(f->focus.z-f->pos.z,ref[5]);
    assert(isfinite(f->roll) && isfinite(f->pitch) && isfinite(f->pos.yaw));
}

static void videoEffects(void) {
    unsigned n=count();
    for (unsigned i=0; i<n; ++i) {
        float m[4]; int flags[5];
        readBytes(m,sizeof(m)); readBytes(flags,sizeof(flags));
        cinemaVideo((int)i);
        const CinemaFrame *f=cinemaTick(0);
        assert(f->effect==(int)i && !f->active);
        for (int j=0; j<3; ++j) nearValue(f->modulation[j],m[j]);
        nearValue(f->saturation,m[3]);
        assert(f->scan==flags[0] && f->clairvoyance==flags[1] && f->forceSight==flags[2]);
        assert(f->full==flags[3] && f->fury==flags[4]);
    }
    cinemaVideo(-1);
    nearValue(cinemaTick(0)->tint[3],0);
}

static void gitShots(void) {
    TalkInfo info={0};
    cinemaBegin(&info);
    for (unsigned areas=count(); areas; --areas) {
        for (unsigned i=count(); i; --i) {
            WorldCamera camera;
            float expected[7];
            readBytes(&camera,sizeof(camera)); readBytes(expected,sizeof(expected));
            world.cameras=&camera; world.cameraCount=1;
            cinemaCamera((int)camera.id);
            const CinemaFrame *f=cinemaTick(0);
            pose(f,expected); nearValue(f->fov,expected[6]);
            ++totalShots;
        }
    }
    cinemaEnd();
    world.cameras=NULL; world.cameraCount=0;
}

static void dialogues(void) {
    for (;;) {
        char ref[17]={0};
        readBytes(world.module,12); readBytes(ref,16);
        world.cameraCount=count();
        unsigned cues=count(), length=count();
        if (!length) break;
        world.cameras=malloc(world.cameraCount*sizeof(WorldCamera));
        readBytes(world.cameras,world.cameraCount*sizeof(WorldCamera));
        float *seconds=malloc(cues*sizeof(float));
        readBytes(seconds,cues*sizeof(float));
        Talk *t=talk_open(input,length,(TalkHooks){0},NULL);
        assert(t);
        const TalkInfo *info=talk_info(t);
        cinemaBegin(info);
        cinemaSeed(ref);
        unsigned j=0;
        for (unsigned i=0; i<info->entry_count+info->reply_count; ++i) {
            TalkNode n;
            bool reply=i>=info->entry_count;
            assert(talk_node(t,reply,reply ? i-info->entry_count : i,&n));
            float left=cinemaNode(&n,reply ? W_EXILE : W_FIRST,reply ? W_FIRST : W_EXILE);
            const CinemaFrame *f=cinemaTick(0);
            assert(f->active && f->fov>0 && f->fov<180 && isfinite(f->pos.x) && isfinite(f->pos.yaw));
            if (n.camera_angle==4) {
                assert(j<cues);
                if (seconds[j]<0) ++missingMoving;
                else { nearValue(left,seconds[j]); ++moving; }
                ++j;
            } else if (n.camera_angle==6) {
                unsigned k=0;
                while (k<world.cameraCount && world.cameras[k].id!=(unsigned)n.camera_id) ++k;
                if (k==world.cameraCount) ++missingStatic;
                else {
                    const WorldCamera *c=world.cameras+k;
                    nearValue(f->pos.x,c->pos.x); nearValue(f->pos.y,c->pos.y); nearValue(f->pos.z,c->pos.z);
                    nearValue(f->pos.yaw,c->pos.yaw); nearValue(f->pitch,c->pitch); nearValue(f->fov,c->fov);
                    if (!world.module[0]) ++globalStatic;
                    ++staticNodes;
                }
            }
            if (n.camera_effect>=0 && n.camera_angle!=5) {
                assert(f->effect==n.camera_effect);
                ++effects;
            }
            if (n.fade_type) {
                for (int k=0; k<3; ++k) nearValue(f->fade[k],fminf(1,n.fade_color[k]));
                ++fades;
            }
            ++nodes;
        }
        assert(j==cues);
        cinemaEnd();
        talk_close(t);
        free(seconds); free(world.cameras); world.cameras=NULL;
        ++graphs;
    }
}

static void flights(void) {
    for (;;) {
        char name[20]; float length;
        readBytes(world.module,12); readBytes(name,sizeof(name));
        unsigned number=count(); readBytes(&length,sizeof(length));
        unsigned n=count();
        if (!n) break;
        TalkInfo info={.camera_model=name};
        TalkNode node={.camera_id=-1,.camera_angle=4,.camera_anim=1199+(int)number,
                       .camera_effect=-1,.wait_flags=1};
        cinemaBegin(&info);
        nearValue(cinemaNode(&node,W_FIRST,W_EXILE),length);
        assert(cinemaWaiting());
        float last=0;
        for (unsigned i=0; i<n; ++i) {
            float point[10]; readBytes(point,sizeof(point));
            const CinemaFrame *f=cinemaTick(point[0]-last);
            pose(f,point+1);
            nearValue(f->up.x,point[7]); nearValue(f->up.y,point[8]); nearValue(f->up.z,point[9]);
            if (i==n/3 || i==n/2 || i==2*n/3) {
                node.camera_anim=(i==n/3 ? 1199 : i==n/2 ? 999 : 1399)+(int)number;
                nearValue(cinemaNode(&node,W_FIRST,W_EXILE),fmaxf(0,length-point[0]));
                pose(cinemaTick(0),point+1);
            }
            last=point[0];
            ++samples;
        }
        cinemaTick(0.01f);
        assert(!cinemaWaiting());
        node.camera_anim=1199+(int)number;
        node.camera_fov=41;
        nearValue(cinemaNode(&node,W_FIRST,W_EXILE),length);
        nearValue(cinemaTick(0)->fov,41);
        cinemaEnd();
        ++clips;
    }
}

static bool clearSide(WorldPos from, WorldPos to) {
    return from.y<=0 && to.y<=0;
}

static void framing(void) {
    TalkInfo info={.entry_count=4,.reply_count=1};
    TalkNode n={.camera_id=-1,.camera_effect=-1,.camera_angle=1};
    cinemaBegin(&info);
    cinemaSight(clearSide);
    cinemaNode(&n,W_FIRST,W_EXILE);
    const CinemaFrame *f=cinemaTick(0);
    nearValue(f->focus.x,1.8f); nearValue(f->pos.y,-0.25f);
    nearValue(f->focus.z,0.836375f-0.04f); // T3's body hook, not a human eye height
    actors[W_FIRST].pos.x=3;
    nearValue(cinemaTick(0)->focus.x,2.8f);
    n.reply=true;
    cinemaChoices(&n);
    nearValue(cinemaTick(0)->focus.x,0.2f);
    assert(cinemaTick(0)->pos.y<0);
    n.reply=false; n.camera_angle=5;
    cinemaNode(&n,W_FIRST,W_EXILE);
    nearValue(cinemaTick(0)->focus.x,0.2f);
    n.camera_angle=3; n.target_height=0.25f; n.camera_height=0.5f;
    cinemaNode(&n,W_FIRST,W_EXILE);
    f=cinemaTick(0);
    nearValue(f->focus.x,1.5f); nearValue(f->pos.y,-4.5f);
    actors[W_FIRST+1]=actors[W_FIRST];
    actors[W_FIRST+1].pos.x=5;
    cinemaNode(&n,W_FIRST+1,W_EXILE);
    nearValue(cinemaTick(0)->focus.x,2.5f);
    cinemaNode(&n,W_EXILE,W_FIRST+1);
    nearValue(cinemaTick(0)->pos.y,-7.5f);
    cinemaSight(NULL);
    WorldCamera fixed={.id=73,.pos={2,3,4,0},.fov=62};
    world.cameras=&fixed; world.cameraCount=1;
    n=(TalkNode){.camera_angle=6,.camera_id=73,.camera_effect=-1};
    cinemaNode(&n,W_FIRST,W_EXILE);
    assert(cinemaTick(0)->fov==62);
    n=(TalkNode){.reply=true,.camera_angle=1,.camera_effect=-1};
    cinemaChoices(&n);
    nearValue(cinemaTick(0)->focus.x,0.2f);
    world.cameras=NULL; world.cameraCount=0;
    cinemaEnd();
    assert(!cinemaTick(0)->active);
}

static void transitions(void) {
    TalkInfo info={0};
    TalkNode n={.camera_effect=-1,.fade_type=4,.fade_delay=1,.fade_length=2,
                .fade_color={0.3f,1.01f,0.8f},.wait_flags=8};
    cinemaBegin(&info);
    cinemaNode(&n,W_FIRST,W_EXILE);
    nearValue(cinemaTick(0.5f)->fade[3],0);
    nearValue(cinemaTick(1.5f)->fade[3],0.5f);
    assert(cinemaWaiting());
    nearValue(cinemaTick(1)->fade[3],1);
    assert(!cinemaWaiting());
    n.fade_type=3;
    cinemaNode(&n,W_FIRST,W_EXILE);
    nearValue(cinemaTick(1)->fade[3],1);
    nearValue(cinemaTick(1)->fade[3],0.5f);
    cinemaEnd();
    nearValue(cinemaTick(0)->fade[3],0);
    cinemaFade(true,0,1,1,0,0);
    cinemaHold(true);
    nearValue(cinemaTick(0.5f)->fade[3],0.5f);
    cinemaLoad(); cinemaBegin(&info);
    cinemaNode(&n,W_FIRST,W_EXILE);
    nearValue(cinemaTick(4)->fade[3],1);
    cinemaFade(false,0.5f,1,0,0,0);
    nearValue(cinemaTick(1)->fade[3],0.5f);
    cinemaEnd();
    nearValue(cinemaTick(1)->fade[3],0);
    cinemaHold(false);
    nearValue(cinemaTick(5)->fade[3],1);
    cinemaBegin(&info);
    nearValue(cinemaTick(1)->fade[3],0);
    cinemaEnd();
}

int main(int argc, char **argv) {
    assert(argc==2);
    input=fopen(argv[1],"rb");
    FILE *bank=fopen(argv[1],"rb");
    assert(input && bank);
    uint32_t length=count();
    assert(!fseek(input,length,SEEK_CUR));
    assert(!fseek(bank,4,SEEK_SET));
    assert(!cinemaOpen(bank,length-1));
    assert(!fseek(bank,4,SEEK_SET));
    assert(cinemaOpen(bank,length));
    world.objects=actors; world.count=W_FIRST+2; world.leader=W_EXILE;
    actors[W_FIRST].type=actors[W_EXILE].type=W_CREATURE;
    actors[W_FIRST].appearance=actors[W_EXILE].appearance=2;
    actors[W_FIRST].pos.x=2;
    videoEffects(); gitShots(); dialogues(); flights(); framing(); transitions();
    printf("%u graphs / %u nodes: %u GIT cameras, %u resolved placed cues (%u global in compatible GIT), "
           "%u absent placed cues; %u takes / %u samples, %u resolved animated cues, %u absent; "
           "%u fades / %u lens cues\n",graphs,nodes,totalShots,staticNodes,globalStatic,missingStatic,
           clips,samples,moving,missingMoving,fades,effects);
    cinemaClose();
    fclose(input); fclose(bank);
    return 0;
}
