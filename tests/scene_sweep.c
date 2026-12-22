// Host-only dialogue entry and automatic playback sweep. Staging areas
// need the originating scene selector. No choices, skips or minigame results.
#include "engine.h"
#include "director.h"
#include "cinema.h"
#include <stdlib.h>

enum Phase { LOAD, ROOT, FOLLOW, CLEANUP, PHASES };
static const char *const phases[]={"module-entry","scene","follow-on","cleanup"};
enum Result { CHOICE, END, GATED, TIMEOUT, FAILED, RESULTS };
static const char *const results[]={"choice","end","gated","timeout","failed"};
enum Issue { SCRIPT, BLUEPRINT, RESOURCE, VM, ENGINE, PRESENTATION, ISSUES };
static const char *const issues[]={"missing-script","missing-blueprint","missing-resource","VM","engine","presentation"};
static struct {
    unsigned records, owners, tags, fallback, results[RESULTS], clean[RESULTS], affected[ISSUES], dirty;
    unsigned events[PHASES][ISSUES], entries, replies, scripts, cameras, fades, animations, stunts;
    unsigned modules, dialogs, gated, movies, interactive, followChoices, followTimeouts, idleTimeouts, followFailures;
    unsigned returned;
} total;
static struct {
    const PlotResource *root;
    enum Phase phase;
    unsigned issues, rootIssues, frames;
    bool obscured;
    char lastScript[64];
} run;
static bool verbose;

static void issue(enum Issue kind,const char *detail,const char *ref,int value) {
    ++total.events[run.phase][kind];
    const TalkNode *n=conversation ? talk_current(conversation) : NULL;
    fprintf(stderr,"%s/%s %s %s/%s %s %d last-script=%s: %s %s %s (%d)\n",
        run.root->module,run.root->name,phases[run.phase],world.module,game.dialogue,
        n ? (n->reply ? "reply" : "entry") : "off-node",n ? (int)n->index : -1,
        run.lastScript,issues[kind],detail,ref,value);
    run.issues|=1u<<kind;
    if (run.phase==LOAD || run.phase==ROOT) run.rootIssues|=1u<<kind;
}
static void record(const char *kind,const char *ref,int value) {
    if (!strcmp(kind,"absent script")) issue(SCRIPT,kind,ref,value);
    else if (!strcmp(kind,"absent blueprint")) issue(BLUEPRINT,kind,ref,value);
    else if (!strcmp(kind,"missing module") || !strcmp(kind,"dialogue unavailable")) issue(RESOURCE,kind,ref,value);
    else if (!strcmp(kind,"script fault") || !strcmp(kind,"unhandled action") || !strcmp(kind,"nested script limit")) issue(VM,kind,ref,value);
    else if (!strcmp(kind,"script")) { ++total.scripts; COPY(run.lastScript,ref); }
    else if (!strcmp(kind,"entry")) ++total.entries;
    else if (!strcmp(kind,"reply")) ++total.replies;
    else if (!strcmp(kind,"request") || !strcmp(kind,"module") || !strcmp(kind,"journal") ||
             !strcmp(kind,"global") || !strcmp(kind,"xp") || !strcmp(kind,"alignment") ||
             !strcmp(kind,"print") || !strcmp(kind,"message")) return;
    else issue(ENGINE,kind,ref,value); // Other worldFault diagnostics, including command limits.
}
static void animate(uint32_t actor,int animation,float rate,float duration) {
    ++total.animations;
    if (!worldGet(actor) || !isfinite(rate) || !isfinite(duration)) issue(PRESENTATION,"animation","",animation);
}
static void stunt(uint32_t actor,const char *model) {
    if (model) {
        ++total.stunts;
        if (!worldGet(actor) || !*model) issue(PRESENTATION,"stunt",model,actor);
    }
}
// Script effects use the same dispatch as journey.c; dialogue effects go through director.c.
static void visual(int id,const NcsValue *a) {
    switch (id) {
        case 461: cinemaCamera(a[0].i); break;
        case 508: cinemaVideo(a[0].i); break;
        case 510: cinemaVideo(-1); break;
        case 719: case 720: cinemaFade(id==720,a[0].f,a[1].f,a[2].f,a[3].f,a[4].f); break;
        case 738: {
            uint32_t actor=worldFind(a[0].s,0,W_PLACEABLE);
            if (worldGet(actor)) animate(actor,a[1].i,1,0);
            break;
        }
        case 760: case 769: cinemaHold(id==769); break;
    }
}
static bool finitePos(WorldPos p) { return isfinite(p.x) && isfinite(p.y) && isfinite(p.z) && isfinite(p.yaw); }
static void frame(void) {
    ++run.frames;
    worldTick(.05f);
    const CinemaFrame *f=cinemaTick(.05f);
    if (!f->active && conversation && talk_current(conversation))
        issue(PRESENTATION,"inactive camera",game.dialogue,run.frames);
    if (f->active) {
        ++total.cameras;
        if (!finitePos(f->pos) || !finitePos(f->focus) || !isfinite(f->up.x) || !isfinite(f->up.y) ||
            !isfinite(f->up.z) || !isfinite(f->pitch) || !isfinite(f->roll) || !(f->fov>0 && f->fov<180))
            issue(PRESENTATION,"camera",game.dialogue,run.frames);
    }
    if (f->fade[3]>0) ++total.fades;
    run.obscured=f->fade[3]>=.99f;
    for (unsigned i=0;i<4;++i) if (!(f->fade[i]>=0 && f->fade[i]<=1 && f->tint[i]>=0 && f->tint[i]<=1))
        issue(PRESENTATION,"fade/tint",game.dialogue,i);
}

// Prefer an actual script request over an object's default conversation. Command
// 204 is ActionStartConversation; worldBegin exchanges actor and target for PC use.
static uint32_t owner(const char *ref,Request *start) {
    for (unsigned i=0;i<game.pending;++i) {
        const Request *r=game.requests+i;
        if (r->kind==REQ_DIALOG && !strcasecmp(r->name,ref) && worldGet(r->actor)) return r->actor;
    }
    for (unsigned i=0;i<commandCount;++i) {
        const Command *q=commands+i;
        if (q->action!=204 || strcasecmp(q->text,ref) || !worldGet(q->actor)) continue;
        if (start) {
            start->a=q->param;
            if (q->actor!=worldPC() && worldGet(q->target)) start->target=q->target;
        }
        return q->actor==worldPC() && worldGet(q->target) ? q->target : q->actor;
    }
    for (uint32_t i=W_MODULE;i<world.count;++i) {
        const WorldObject *o=worldGet(i);
        if (o && o->type!=W_SOUND && !strcasecmp(o->talk,ref)) return i;
    }
    return W_INVALID;
}
static Request start(const char *ref) {
    Request r={.kind=REQ_DIALOG,.target=worldPC()};
    r.actor=owner(ref,&r);
    COPY(r.name,ref);
    if (worldGet(r.actor)) ++total.owners;
    else {
        // The global demo has no placed owner. Its radio actor and camera
        // scripts live in the mine, as in the two quests_records branches.
        r.actor=worldFind(!strcasecmp(ref,"attondem") ? "Atton" : ref,0,W_CREATURE|W_PLACEABLE|W_DOOR|W_TRIGGER);
        if (worldGet(r.actor)) ++total.tags;
        else { r.actor=worldPC(); ++total.fallback; }
    }
    // Promote the exact pending start rather than playing it twice. Other
    // requests retain their order and are handled only after the root ends.
    for (unsigned i=0;i<game.pending;++i) {
        Request *q=game.requests+i;
        if (q->kind==REQ_DIALOG && q->actor==r.actor && !strcasecmp(q->name,ref)) {
            r=*q;
            memmove(q,q+1,(--game.pending-i)*sizeof(*q));
            break;
        }
    }
    return r;
}
static bool enter(const char *module,const char *wp) {
    cinemaLoad();
    return worldEnter(module,wp,false) && worldGet(W_MODULE) && worldGet(W_AREA) && worldGet(worldPC());
}
static enum Result timeout(void) {
    const TalkNode *n=conversation ? talk_current(conversation) : NULL;
    fprintf(stderr,"%s/%s %s timeout: %s/%s %s %u elapsed=%u duration=%u wait=%u camera=%d paused=%d commands=%u pending=%u\n",
        run.root->module,run.root->name,phases[run.phase],world.module,game.dialogue,
        n ? (n->reply ? "reply" : "entry") : "idle",n ? n->index : 0,conversation ? talk_elapsed_ms(conversation) : 0,
        n ? n->duration_ms : 0,n ? n->wait_flags : 0,cinemaWaiting(),worldConversationPaused(),commandCount,game.pending);
    if (!conversation && !game.pending && commandCount) {
        ++total.idleTimeouts;
        fprintf(stderr,"  restricted=%u controls=%.2f paused=%u obscured=%u dialog=%u party=%u,%u,%u\n",
                world.restricted,game.controls,world.paused,run.obscured,world.inDialog,
                world.party[0],world.party[1],world.party[2]);
        for (unsigned i=0;i<commandCount;++i) {
            const Command *q=commands+i;
            fprintf(stderr,"  actor=%u action=%u remaining=%.2f %s\n",q->actor,q->action,q->remaining,q->text);
        }
    }
    return TIMEOUT;
}
static bool begin(const Request *r) {
    return directorBegin(r,(Performance){.stunt=stunt}); // Keep packed VO and subtitle durations.
}
static bool controlReturned(void) {
    if (worldFrozen() || worldBusy() || cinemaWaiting() || run.obscured) return false;
    for (unsigned i=0;i<commandCount;++i) {
        const Command *q=commands+i;
        // Heartbeats can schedule parallel ambient effects on companions
        // every six seconds. Only an action on the leader blocks movement.
        if (q->action==204 || (!q->parallel && q->actor==worldPC())) return false;
    }
    return true;
}
static enum Result drive(void) {
    Request r;
    unsigned playable=0, longest=0;
    // Ten simulated minutes per isolated run, including any queued scene chain.
    while (run.frames<12000) {
        if (conversation) {
            while (directorMovie(&r)) ++total.movies;
            const TalkNode *n=talk_current(conversation);
            const TalkInfo *info=talk_info(conversation);
            bool confirm=n && !n->reply && *n->text && !info->animated_cut && !*info->camera_model &&
                         talk_elapsed_ms(conversation)>=n->duration_ms;
            TalkState s=directorAdvance(50,confirm,-1);
            if (s==TALK_ERROR || s==TALK_ABORTED) return FAILED;
            if (s==TALK_DONE) {
                directorClose();
                if (run.phase==ROOT) run.phase=FOLLOW;
            }
        }
        frame();
        if (conversation) {
            if (talk_state(conversation)==TALK_CHOICES) return talk_count(conversation) ? CHOICE : FAILED;
            continue;
        }
        if (!worldPoll(&r)) {
            if (!commandCount) return END;
            // Patrols and background AI can enqueue new commands forever.
            // Observe 90 seconds of uninterrupted player control (longer
            // than the 76-second Harbinger arrival timer) before
            // reporting a handoff, separate from a drained scene queue.
            if (!controlReturned()) {
                if (playable>longest) longest=playable;
                playable=0;
            }
            else if (++playable>=1800) { ++total.returned; return END; }
            continue;
        }
        playable=0;
        if (verbose) printf("  %s request %d %s %s\n",world.module,r.kind,r.name,r.other);
        switch (r.kind) {
            case REQ_DIALOG:
                ++total.dialogs;
                if (!begin(&r)) return FAILED;
                if (talk_state(conversation)==TALK_DONE) ++total.gated;
                break;
            case REQ_MODULE:
                ++total.modules;
                if (!enter(r.name,r.other)) return FAILED;
                if (run.phase==LOAD && !strcasecmp(world.module,run.root->module)) return END;
                if (directorRace(world.module) || directorGuns(world.module)) { ++total.interactive; return END; }
                break;
            case REQ_MOVIE: ++total.movies; break; // Presentation requests, not decoded films.
            case REQ_MESSAGE: case REQ_TUTORIAL: case REQ_AUTOSAVE: break;
            case REQ_END: return END;
            default: ++total.interactive; return END; // No invented combat/UI outcomes.
        }
    }
    fprintf(stderr,"continuous control %.2f seconds; longest %.2f seconds\n",playable*.05,longest*.05);
    return timeout();
}

static bool prepare(const char *module) {
    const char *name=run.root->name;
    // Several scenes share a single studio map. Loading the set with its
    // default selector would also start an unrelated movie behind the root.
    if (!strcasecmp(module,"853nih")) {
        if (!strcasecmp(name,"nihilus") && plotFind(2010,"650dan","k_650enter")) {
            if (!enter("207tel","")) return false;
            membersAlignment(25);
            if (!worldScript("k_align_movie",W_MODULE,0,NULL)) return false;
            return drive()==END && !strcasecmp(world.module,module);
        }
        if (!strcasecmp(name,"nihtobin")) {
            if (plotFind(2010,"650dan","k_650enter"))
                return enter("650dan","") && drive()==END && !strcasecmp(world.module,module);
            worldSetNumber("853NIH_CUTSCENE",1);
        } else if (!strcasecmp(name,"sioncut")) worldSetNumber("853NIH_CUTSCENE",2);
    }
    if (!strcasecmp(module,"907mal")) {
        if (!strcasecmp(name,"krecut1")) worldSetNumber("907MAL_CUTSCENE",2);
        else if (!strcasecmp(name,"907krepart")) worldSetNumber("907MAL_CUTSCENE",4);
        else if (!strcasecmp(name,"sioncut1")) worldSetNumber("907MAL_CUTSCENE",1);
        else if (!strcasecmp(name,"904sion") || !strcasecmp(name,"904kreia")) {
            // These are follow-ons rather than map entry points. Load the
            // set without replaying its introduction; krecut1 separately
            // exercises its actual chain through 904sion and into 901MAL.
            cinemaLoad();
            return worldEnter(module,"",true) && worldGet(worldPC());
        }
    }
    if (!strcasecmp(module,"902mal") && (!strcasecmp(name,"hk47hk") || !strcasecmp(name,"sensorfi")))
        worldSetNumber("907MAL_CUTSCENE",4); // a_flank_cs, before control passes to Remote
    if (!enter(module,"")) return false;
    // Restored k_650enter sends the player to the Ravager for NihTobin.
    // Only on return does the area script place the surviving council. Do not
    // interrupt the interlude with a council scene, or manufacture the masters.
    if (!strcasecmp(module,"650dan") && plotFind(2010,module,"k_650enter")) {
        if (drive()!=END || strcasecmp(world.module,module)) return false;
        const char *const council[]={"Vrook","Kavar","ZezKaiEll"};
        for (unsigned i=0;i<COUNT(council);++i) if (!worldGet(worldFind(council[i],0,W_CREATURE))) {
            issue(ENGINE,"missing council actor",council[i],0);
            return false;
        }
    }
    return true;
}

// Global DLGs have no module in PLT2. Remember real owners encountered in the
// scoped sweep, then re-enter those areas from scratch for the global records.
static void sweep(const PlotResource *dlg,const char *module,const PlotResource *globals,const char **areas,unsigned n) {
    run.root=dlg; run.phase=LOAD; run.issues=run.rootIssues=run.frames=0; run.lastScript[0]=0;
    ++total.records;
    worldInit((WorldHooks){.trace=record,.visual=visual,.animate=animate},12345);
    cinemaReset();
    enum Result result=FAILED;
    if (prepare(module) && plotFind(2029,world.module,dlg->name)==dlg) {
        for (unsigned i=0;i<n;++i) if (!areas[i] && plotFind(2029,module,globals[i].name)==globals+i && worldGet(owner(globals[i].name,NULL)))
            areas[i]=module;
        Request r=start(dlg->name);
        if (verbose) printf("%s/%s in %s owner=%u:%s\n",dlg->module,dlg->name,module,r.actor,worldGet(r.actor)->tag);
        run.phase=ROOT;
        if (begin(&r)) result=talk_state(conversation)==TALK_DONE ? GATED : drive();
    }
    enum Result root=run.phase==FOLLOW ? END : result;
    ++total.results[root];
    if (!run.rootIssues) ++total.clean[root];
    if (run.phase==FOLLOW) {
        total.followChoices+=result==CHOICE;
        total.followTimeouts+=result==TIMEOUT;
        total.followFailures+=result==FAILED;
    }
    if (result==FAILED) fprintf(stderr,"%s/%s %s failed: %s\n",dlg->module,dlg->name,phases[run.phase],worldError());
    if (verbose || root==GATED) printf("%s/%s %s %s=%s %.2fs\n",dlg->module,dlg->name,results[root],phases[run.phase],results[result],run.frames*.05);
    run.phase=CLEANUP;
    directorClose();
    if (run.issues) ++total.dirty;
    for (unsigned i=0;i<ISSUES;++i) if (run.issues&(1u<<i)) ++total.affected[i];
}
int main(int argc,char **argv) {
    if (argc<3 || argc>4 || (argc==4 && strcmp(argv[3],"--trace"))) {
        fprintf(stderr,"usage: %s archive.plt expected-dialogues [--trace]\n",argv[0]); return 2;
    }
    verbose=argc==4;
    uint32_t size,count;
    FILE *f=fopen(argv[1],"rb");
    if (!f || !plotLoad(f) || !fread(&size,4,1,f) || !cinemaOpen(f,size)) {
        fprintf(stderr,"Cannot load plot and cinema: %s\n",argv[1]); return 2;
    }
    const PlotResource *list=plotDirectory(&count),*globals=NULL;
    unsigned n=0;
    for (uint32_t i=0;i<count;++i) if (list[i].type==2029 && !*list[i].module) {
        if (!globals) globals=list+i;
        ++n;
    }
    const char **areas=calloc(n,sizeof(*areas));
    if (n && !areas) return 2;
    const char *last="";
    for (uint32_t i=0;i<count;++i) {
        const PlotResource *r=list+i;
        if (r->type!=2029 || !*r->module) continue;
        sweep(r,r->module,globals,areas,strcmp(last,r->module) ? n : 0);
        last=r->module;
    }
    for (unsigned i=0;i<n;++i) {
        const char *module=!strcasecmp(globals[i].name,"attondem") ? "102per" : "003ebo";
        sweep(globals+i,areas[i] ? areas[i] : module,NULL,NULL,0);
    }
    free(areas);
    worldExit(); cinemaClose(); plotFree(); fclose(f);
    printf("%s: %u records (%u global), owners=%u tag-match=%u PC-fallback=%u\n",argv[1],total.records,n,total.owners,total.tags,total.fallback);
    printf("root:");
    for (unsigned i=0;i<RESULTS;++i) printf(" %s=%u",results[i],total.results[i]);
    printf("\nroot without load/scene diagnostics:");
    for (unsigned i=0;i<RESULTS;++i) printf(" %s=%u",results[i],total.clean[i]);
    printf("\nqueued: dialogs=%u gated=%u choices=%u modules=%u movie-requests=%u interactive-stops=%u timeouts=%u (idle with commands=%u) failures=%u\n",
        total.dialogs,total.gated,total.followChoices,total.modules,total.movies,total.interactive,total.followTimeouts,total.idleTimeouts,total.followFailures);
    printf("entries=%u replies=%u scripts=%u camera-frames=%u fade-frames=%u animations=%u stunts=%u\n",
        total.entries,total.replies,total.scripts,total.cameras,total.fades,total.animations,total.stunts);
    printf("player control returned with ambient commands=%u\n",total.returned);
    printf("records with diagnostics=%u; overlapping affected records and event counts:\n",total.dirty);
    for (unsigned i=0;i<ISSUES;++i) {
        printf("%s records=%u",issues[i],total.affected[i]);
        for (unsigned p=0;p<PHASES;++p) printf(" %s=%u",phases[p],total.events[p][i]);
        puts("");
    }
    char *end;
    unsigned long expected=strtoul(argv[2],&end,10);
    if (*end || !expected || expected!=total.records) { fprintf(stderr,"Expected %s dialogue records\n",argv[2]); return 1; }
    return total.dirty || total.results[FAILED] || total.results[TIMEOUT] || total.followFailures || total.followTimeouts;
}
