#include "paths.h"
#include <ctype.h>

bool restored;
const char *archivePath;
Request interaction;
FILE *fixture(const char *suffix,uint32_t *size) {
    char path[2048];
    const char *ext=strrchr(archivePath,'.');
    assert(ext && (size_t)(ext-archivePath)+strlen(suffix)<sizeof(path));
    snprintf(path,sizeof(path),"%.*s%s",(int)(ext-archivePath),archivePath,suffix);
    FILE *f=fopen(path,"rb");
    assert(f && !fseek(f,0,SEEK_END) && ftell(f)>0);
    *size=(uint32_t)ftell(f);
    rewind(f);
    return f;
}
static bool trace;
static unsigned objectives;
static char last[64];
static void record(const char *kind,const char *ref,int value) {
    if (!strcmp(kind,"script fault") || !strcmp(kind,"unhandled action") || !strcmp(kind,"command limit")) {
        fprintf(stderr,"%s / %s: %s %s %d\n",world.module,last,kind,ref,value); abort();
    }
    if (trace && !strcmp(kind,"script")) printf("script %s (%d)\n",ref,value);
    if (!strcmp(kind,"script")) COPY(last,ref);
    if (!strcmp(kind,"journal") || !strcmp(kind,"module") || !strcmp(kind,"request") ||
        (trace && (!strcmp(kind,"entry") || !strcmp(kind,"reply") || !strcmp(kind,"global") || !strcmp(kind,"message"))))
        printf("%s: %s %s %d\n",world.module,kind,ref,value);
}
void inspectScene(void) {
    printf("%s / %s clock %.2f%s%s\n",world.module,worldGet(worldPC()) ? world.objects[worldPC()].name : "missing player",world.clock,world.combat ? " combat" : "",worldError());
    if (!conversation) {
        uint32_t last=area.actors[worldPC()].lastHostile;
        if (worldGet(last)) printf("Last hostile: %u %s health %d faction %d\n",(unsigned)last,world.objects[last].tag,
                                  (int)world.objects[last].hp,(int)world.objects[last].faction);
        for (unsigned j=0;j<commandCount;++j) {
            Command *c=commands+j;
            printf("actor %u action %u target %u time %.2f %s\n",(unsigned)c->actor,c->action,(unsigned)c->target,c->remaining,c->text);
        }
        return;
    }
    const TalkNode *n=talk_current(conversation);
    if (n) printf("%s %u %s: %.250s\n",n->reply ? "reply" : "entry",(unsigned)n->index,n->speaker,n->text);
    for (unsigned j=0;j<talk_count(conversation);++j) printf("%u: %.250s\n",j,talk_choice(conversation,j)->text);
}
void warp(const char *module,const char *wp) {
    directorClose(); cinemaLoad();
    assert(worldEnter(module,wp ? wp : "",false));
}
static void reset(void) {
    directorClose(); worldInit((WorldHooks){.trace=record},12345); cinemaReset();
}
void fresh(const char *module) {
    reset(); warp(module,"");
}
void prologue(bool female) {
    reset(); cinemaLoad();
    world.objects[W_EXILE].gender=female;
    world.objects[W_EXILE].appearance=female ? 92 : 137;
    assert(directorStart(false));
}
uint32_t byTag(const char *tag) {
    uint32_t id=worldFind(tag,0,0);
    if (!worldGet(id)) { inspectScene(); fprintf(stderr,"Unknown tag %s\n",tag); abort(); }
    return id;
}
static bool progress(void) {
    worldTick(.05f); cinemaTick(.05f);
    if (conversation) {
        TalkState state=directorAdvance(50,true,-1);
        assert(state!=TALK_ERROR);
        if (state==TALK_DONE || state==TALK_ABORTED) directorClose();
    }
    Request r;
    if (!conversation && worldPoll(&r)) {
        if (r.kind==REQ_DIALOG) assert(directorBegin(&r,(Performance){0}));
        if (r.kind==REQ_MODULE) warp(r.name,r.other);
        if (r.kind!=REQ_DIALOG && r.kind!=REQ_MOVIE && r.kind!=REQ_MODULE && r.kind!=REQ_AUTOSAVE)
            interaction=r;
        // The game stops ticking while the destination or party picker
        // is up. Don't let a heartbeat interrupt a pending departure.
        if (r.kind==REQ_PLANETS || (r.kind==REQ_PARTY && *r.name)) return true;
        // Presentation, combat and minigame requests are not auto-won here.
        if (r.kind==REQ_CONTAINER || r.kind==REQ_STORE || r.kind==REQ_UNLOCK || r.kind==REQ_PAZAAK || r.kind==REQ_PARTY || r.kind==REQ_TURRET)
            printf("interactive request %d target %u actor %u\n",r.kind,(unsigned)r.target,(unsigned)r.actor);
    }
    while (conversation && directorMovie(&r))
        if (trace) printf("%s: film %s during %s\n",world.module,r.name,game.dialogue);
    return false;
}
void waitFrames(unsigned frames) { while (frames--) progress(); }
void settle(void) {
    unsigned idle=0;
    // The restored Harbinger arrival spans two areas, followed by the
    // unskippable exterior docking sequence on return to 104PER.
    for (int j=0;j<12000;++j) {
        if (conversation && talk_state(conversation)==TALK_CHOICES) return;
        if (progress()) return;
        if (worldBusy()) idle=0;
        else if (++idle>=32) return;
    }
    inspectScene(); fprintf(stderr,"Scene timed out\n"); abort();
}
bool checkTargets;

static bool selectTarget(uint32_t id) {
    uint32_t first=worldTarget(0,false),selected=first;
    if (!first) return false;
    do {
        if (selected==id) return true;
        selected=worldTarget(selected,true);
    } while (selected && selected!=first);
    return false;
}

void useObject(uint32_t id) {
    if (checkTargets && !selectTarget(id)) {
        // The default approach can be on the wrong side of a closed door.
        WorldPos p=position(id);
        for (int j=0;j<12;++j) {
            world.objects[worldPC()].pos=(WorldPos){p.x+cosf(j*30*RAD),p.y+sinf(j*30*RAD),p.z,0};
            if (selectTarget(id)) break;
        }
        if (!selectTarget(id)) {
            fprintf(stderr,"%s: cannot target %s (%u) from the HUD\n",world.module,world.objects[id].tag,(unsigned)id);
            abort();
        }
    }
    if (checkTargets && trace) printf("%s: selected %s %u\n",world.module,world.objects[id].tag,(unsigned)id);
    worldUse(id); settle();
}

static void interactWith(uint32_t id) {
    assert(!conversation);
    WorldPos p=position(id); p.x-=.6f;
    world.objects[worldPC()].pos=p;
    interaction=(Request){0};
    useObject(id);
}
void useTag(const char *tag) { interactWith(byTag(tag)); }
static void approach(const WorldObject *o) {
    WorldPos p=o->pos;
    if (o->points) {
        p=(WorldPos){0};
        for (unsigned i=0;i<o->points;++i) {
            WorldPoint v=world.vertices[o->polygon+i]; p.x+=v.x; p.y+=v.y; p.z+=v.z;
        }
        p.x/=o->points; p.y/=o->points; p.z/=o->points;
    }
    world.objects[worldPC()].pos=p; settle();
}
void stepAt(const char *tag) { approach(worldGet(byTag(tag))); }

void engageSquad(void) {
    // A cutscene can end beyond aggro range or on the other side of a door.
    // Killing from there skips combat and removes remains before the last kill.
    uint32_t door=worldBlocking(position(worldPC()),position(byTag("HK503")));
    if (door) {
        useObject(door);
        assert(world.objects[door].flags&WF_OPEN);
    }
    if (!world.combat) stepAt("HK503");
    assert(world.combat);
}

// 202TEL has static panels with the same tag as the Cantina door, and
// 231TEL has an unlinked copy of the transition. Use the actual instance.
void crossTo(const char *next) {
    assert(!conversation);
    for (uint32_t i=W_FIRST;i<world.count;++i) {
        WorldObject *o=worldGet(i);
        if (!o || strcasecmp(o->destination,next)) continue;
        if (o->type==W_TRIGGER) approach(o);
        else {
            assert(o->type==W_DOOR);
            interactWith(i);
        }
        if (!strcasecmp(world.module,next)) return;
        break;
    }
    inspectScene();
    fprintf(stderr,"Cannot cross from %s to %s\n",world.module,next);
    abort();
}
void choose(int index) {
    if (!conversation || (unsigned)index>=talk_count(conversation)) { inspectScene(); fprintf(stderr,"No reply %d\n",index); abort(); }
    TalkState next=directorAdvance(0,false,index);
    assert(next!=TALK_ERROR);
    if (next==TALK_DONE || next==TALK_ABORTED) directorClose();
    settle();
}
void chooseText(const char *fragment) {
    if (conversation) for (unsigned j=0;j<talk_count(conversation);++j) {
        const char *s=talk_choice(conversation,j)->text;
        for (;*s;++s) if (!strncasecmp(s,fragment,strlen(fragment))) { choose(j); return; }
    }
    inspectScene(); fprintf(stderr,"No reply matching %s\n",fragment); abort();
}
void startTalk(const char *owner,const char *ref) {
    // Direct DLG entry is for isolated cases, never the linked campaign.
    assert(!checkTargets && !conversation);
    worldBegin(owner ? byTag(owner) : worldPC(),worldPC(),ref,0); settle();
}
void expectStage(const char *tag,int stage) {
    if (worldStage(tag)!=stage) {
        inspectScene(); fprintf(stderr,"%s: expected %d, got %d\n",tag,stage,worldStage(tag)); abort();
    }
    printf("Verified %s %d\n",tag,stage); ++objectives;
}
int main(int argc,char **argv) {
    assert(argc>=3); setvbuf(stdout,NULL,_IONBF,0);
    restored=!strcmp(argv[2],"restored"); trace=argc>3;
    archivePath=argv[1];
    FILE *f=fopen(argv[1],"rb"); assert(f && plotLoad(f));
    uint32_t n; assert(fread(&n,4,1,f) && cinemaOpen(f,n));
    cases();
    directorClose(); worldExit(); cinemaClose(); plotFree(); fclose(f);
    printf("%u objective assertions passed\n",objectives); return 0;
}
