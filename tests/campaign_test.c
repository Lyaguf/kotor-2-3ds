#include "engine.h"
#include "director.h"
#include "creation.h"
#include "cinema.h"
#undef NDEBUG
#include <assert.h>
#include <stdlib.h>
#include "creation_rules.h"

static bool verbose;
static unsigned failures, absent, events, entered, replies, played;
static void record(const char *kind,const char *ref,int value) {
    if (!strcmp(kind,"entry")) ++entered;
    if (!strcmp(kind,"reply")) ++replies;
    if (!strcmp(kind,"script")) ++events;
    if (!strcmp(kind,"script fault") || !strcmp(kind,"unhandled action") || !strcmp(kind,"absent script") || !strcmp(kind,"command limit")) {
        if (!strcmp(kind,"absent script")) ++absent;
        else ++failures;
        fprintf(stderr,"%s: %s %s %d\n",world.module,kind,ref,value);
    }
    if (verbose && strcmp(kind,"script") && strcmp(kind,"absent blueprint")) printf("%s: %s %s %d\n",world.module,kind,ref,value);
}
static void reset(void) {
    directorClose();
    worldInit((WorldHooks){.trace=record},12345);
    cinemaReset(); cinemaLoad();
}
static void state(void) {
    WorldObject *pc=worldGet(worldPC());
    printf("%s: %s (%u) hp %d/%d xyz %.2f %.2f %.2f clock %.1f cmds %u pending %u restricted %d combat %d error %s\n",world.module,
        pc ? pc->name : "absent",worldPC(),pc ? pc->hp : 0,pc ? pc->maxHP : 0,pc ? pc->pos.x : 0,pc ? pc->pos.y : 0,pc ? pc->pos.z : 0,
        world.clock,commandCount,game.pending,world.restricted,world.combat,worldError());
}
static void update(void) {
    worldTick(.05f); cinemaTick(.05f);
    Request r;
    if (!conversation && worldPoll(&r)) {
        if (r.kind==REQ_DIALOG) { assert(directorBegin(&r,(Performance){0})); ++played; }
        if (r.kind==REQ_MODULE) { cinemaLoad(); assert(worldEnter(r.name,r.other,false)); }
    }
}
static void line(void) {
    const TalkNode *n=talk_current(conversation);
    if (n) printf("%s %u %s: %.180s\n",n->reply ? "reply" : "entry",n->index,n->speaker,n->text);
    for (unsigned i=0;i<talk_count(conversation);++i) printf("%u: %.140s\n",i,talk_choice(conversation,i)->text);
}
static int drive(int frames,const char *choices) {
    unsigned n=0;
    for (int j=0;j<frames;++j) {
        update();
        if (!conversation) continue;
        int choice=-1;
        if (talk_state(conversation)==TALK_CHOICES) {
            if (!choices[n]) { if (verbose) line(); return n; }
            choice=choices[n++]-'0';
            assert((unsigned)choice<talk_count(conversation));
        }
        TalkState s=directorAdvance(50,true,choice);
        assert(s!=TALK_ERROR);
        if (s==TALK_DONE || s==TALK_ABORTED) directorClose();
    }
    return n;
}
static void roundtrip(void) {
    FILE *f=tmpfile(); assert(f);
    WorldObject player=*worldGet(worldPC());
    int n=game.questCount;
    unsigned actions=commandCount;
    char module[12]; COPY(module,world.module);
    assert(worldSave(f));
    long length=ftell(f); assert(length>0);
    rewind(f); reset();
    assert(worldRestore(f)); assert(ftell(f)==length); fclose(f);
    assert(!strcmp(world.module,module) && game.questCount==n && worldPC() && worldGet(worldPC()));
    assert(worldGet(worldPC())->hp==player.hp && !strcmp(worldGet(worldPC())->tag,player.tag));
    assert(commandCount>=actions);
}
static void customStart(bool skip,bool female) {
    reset();
    WorldObject *pc=worldGet(W_EXILE);
    Creation build;
    creationQuick(&build,female ? 2 : 0);
    assert(creationChange(&build,false,0,-1));
    assert(creationChange(&build,false,female ? 3 : 5,1) && creationAttributes(&build)==0);
    assert(creationChange(&build,true,7,-1));
    assert(creationApply(&build,pc));
    pc->gender=female;
    pc->appearance=female ? 125 : 170;
    COPY(pc->name,"Tal Ren");
    assert(directorStart(skip));
}
static void exile(bool female) {
    const WorldObject *pc=worldGet(W_EXILE);
    assert(pc && pc->gender==female && pc->appearance==(female ? 125 : 170));
    assert(pc->classes[0]==(female ? 4 : 3) && pc->stats[0]==(female ? 9 : 13));
    assert(pc->skills[7]==3 && pc->reserved==1);
    int feat=female ? 113 : 84;
    assert(pc->feats[feat/32]&(1u<<(feat%32)));
    char name[96];
    worldFormat(name,sizeof(name),"Hello <FullName>");
    assert(!strcmp(name,"Hello Tal Ren"));
    assert(worldNumber("000_PLAYER_GENDER")==!female);
    int result;
    assert(worldScript("c_isfemale",W_EXILE,0,&result) && result==female);
    assert(worldScript("c_ismale",W_EXILE,0,&result) && result==!female);
}
static void intro(bool female) {
    customStart(false,female);
    exile(female);
    Request r;
    assert(worldPoll(&r) && r.kind==REQ_MOVIE && !strcasecmp(r.name,"permov01"));
    drive(600,"");
    assert(worldPC()==W_NPC+8 && worldNumber("001EBO_BEEN_T3_M4")==1);
    if (!conversation) state();
    assert(conversation && talk_state(conversation)==TALK_CHOICES && talk_count(conversation)>=2);
    int skip=-1;
    for (unsigned i=0;i<talk_count(conversation);++i) {
        const TalkNode *n=talk_choice(conversation,i);
        if (strstr(n->text,"skip") || strstr(n->text,"Skip")) skip=i;
    }
    assert(skip>=0);
    char c[]={(char)('0'+skip),0};
    drive(500,c);
    if (strcasecmp(world.module,"101per")) state();
    assert(!strcasecmp(world.module,"101per") && worldPC()==W_EXILE && worldNumber("001EBO_End"));
    exile(female);
    customStart(true,female);
    drive(500,"");
    assert(!strcasecmp(world.module,"101per") && worldPC()==W_EXILE && worldNumber("001EBO_End"));
    assert(worldStage("RecentHistory")==10);
    exile(female);
    roundtrip(); exile(female);
    if (verbose) state();
}
static void awakening(void) {
    reset(); assert(directorStart(true));
    unsigned prone=0;
    for (unsigned frame=0;frame<1400;++frame) {
        update();
        if (!conversation) continue;
        const TalkNode *n=talk_current(conversation);
        if (n && !strcasecmp(game.dialogue,"101awake")) {
            uint32_t floor=worldFind("WP_wakeup_donnie",0,W_WAYPOINT);
            assert(worldGet(floor));
            if (worldDistance(position(W_EXILE),position(floor))<.1f) {
                // A zero-time entry moves the player between cameras. Even
                // the first frame on the floor needs the prone pose.
                if (n->index==17) {
                    assert(world.objects[W_EXILE].animation==1013 && prone>=300);
                    directorClose();
                    return;
                }
                assert(world.objects[W_EXILE].animation==1412);
                ++prone;
            }
        }
        TalkState state=directorAdvance(50,false,-1);
        assert(state!=TALK_ERROR);
        if (state==TALK_DONE || state==TALK_ABORTED) directorClose();
    }
    assert(!"Peragus wake-up never reached the rise from the floor");
}
static void revisit(void) {
    reset(); assert(worldEnter("001ebo","",false));
    roundtrip();
    drive(400,"");
    assert(conversation && talk_state(conversation)==TALK_CHOICES);
    directorClose();
    uint32_t door=worldFind("star_dorm",0,W_DOOR);
    assert(worldGet(door));
    worldSetLocal(door,26,false,471);
    worldSetLocal(worldPC(),23,false,771);
    uint32_t pc=worldPC();
    worldSetNumber("001EBO_Rumble",0);
    assert(worldEnter("002ebo","",false));
    roundtrip();
    assert(worldEnter("001ebo","From_002EBO",false));
    assert(worldLocal(worldFind("star_dorm",0,W_DOOR),26,false)==471);
    assert(worldLocal(pc,23,false)==771);
    roundtrip();
}
static void contact(void) {
    reset();
    assert(worldEnter("207tel","",false));
    drive(100,"");
    uint32_t id=worldFind("207_Falt",0,W_CREATURE);
    assert(worldGet(id));
    worldUse(id);
    Request request;
    assert(worldPoll(&request) && request.kind==REQ_DIALOG && request.actor==id);
    assert(!strcasecmp(request.name,"207falt") && request.target==worldPC());
    assert(directorBegin(&request,(Performance){0}));
    drive(100,"");
    assert(conversation && talk_state(conversation)==TALK_CHOICES);
    directorClose();
}
static void inventory(void) {
    uint32_t total=0,modules=0,scripts=0,dialogs=0;
    const PlotResource *list=plotDirectory(&total);
    for (uint32_t j=0;j<total;++j) {
        const PlotResource *r=list+j;
        if (r->type==2010) {
            FILE *f=plotRead(r); void *data=malloc(r->size);
            assert(f && data && fread(data,r->size,1,f));
            NcsResult res;
            assert(ncs_validate(&(NcsHost){.signature=plotSignature},data,r->size,&res));
            free(data); ++scripts;
        } else if (r->type==2029) {
            Talk *t=talk_open(plotRead(r),r->size,(TalkHooks){0},NULL);
            assert(t); talk_close(t); ++dialogs;
        } else if (r->type==2) {
            reset();
            if (verbose) printf("Enter %s\n",r->module);
            assert(worldEnter(r->module,"",false));
            assert(worldGet(W_MODULE) && worldGet(W_AREA) && worldGet(worldPC()));
            ++modules;
            if (!directorGuns(r->module) && !directorRace(r->module)) drive(140,"");
            if (*worldError()) fprintf(stderr,"%s\n",worldError());
        }
    }
    printf("%u modules entered, %u scripts decoded, %u dialogues loaded; %u script invocations, %u dialogues started, %u entries, %u replies, %u missing script calls, %u runtime failures\n",modules,scripts,dialogs,events,played,entered,replies,absent,failures);
    assert(!failures);
}
int main(int argc,char **argv) {
    assert(argc>=3);
    setvbuf(stdout,NULL,_IONBF,0);
    FILE *f=fopen(argv[1],"rb"); assert(f && plotLoad(f));
    creationRulesTest();
    uint32_t size; assert(fread(&size,4,1,f) && cinemaOpen(f,size));
    verbose=argc>3;
    if (!strcmp(argv[2],"check")) { intro(false); intro(true); awakening(); revisit(); contact(); puts("Opening, skip, saves and NPC interactions passed"); }
    else if (!strcmp(argv[2],"areas")) inventory();
    else {
        reset();
        if (!strcmp(argv[2],"new")) assert(directorStart(false));
        else if (!strcmp(argv[2],"skip")) assert(directorStart(true));
        else assert(worldEnter(argv[2],"",false));
        for (int i=3;i<argc;++i) {
            char *arg=argv[i];
            if (*arg=='@') {
                uint32_t id=worldFind(arg+1,0,0);
                assert(worldGet(id)); worldUse(id);
            } else if (*arg=='?') {
                for (uint32_t j=W_EXILE;j<world.count;++j) {
                    WorldObject *o=worldGet(j); if (o && !o->owner) printf("%u %s/%s type %u flags %x (%.1f,%.1f,%.1f) %s %s %s %s\n",j,o->tag,o->ref,o->type,o->flags,o->pos.x,o->pos.y,o->pos.z,o->talk,o->scripts[WE_ENTER],o->scripts[WE_USE],o->scripts[WE_DIALOG]);
                }
            } else drive(600,arg);
            state();
        }
    }
    directorClose(); worldExit(); cinemaClose(); plotFree(); fclose(f); return 0;
}
