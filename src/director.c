#include "director.h"
#include "engine.h"
#include "cinema.h"

Talk *conversation;
static Request scene;
static Performance performance;
static bool skipRequested, finishingActions;
static uint16_t staged[W_LIMIT];
static unsigned stagedCount;

bool directorStart(bool skipPrologue) {
    // a_bet3m4 copies the customized Exile before switching control to the droid.
    if (!worldEnter("001ebo","",false)) return false;
    if (!skipPrologue) return true;
    // Use the prologue's own Skip reply, including the handoff from T3-M4,
    // tutorial cleanup, restored movie and original 101PER arrival script.
    game.pending=0;
    clearCommands(0,true);
    game.scriptObject=worldFind("Prologue",0,0);
    if (!worldGet(game.scriptObject)) game.scriptObject=W_AREA;
    bool ok=worldTalkScript(NULL,"a_end_001",(const int32_t[]){1,0,0,0,0},"",false);
    game.scriptObject=0;
    return ok;
}

// Treatment completes a side quest, not the prologue. Follow the ship's
// journal independently: the player may have repaired it before using the bed.
const char *directorRepairHint(void) {
    if (strcmp(world.module,"001ebo") && strcmp(world.module,"002ebo")) return NULL;
    if (worldStage("tutorial_heal_pc")!=90) return NULL;
    bool outside=!strcmp(world.module,"002ebo");
    switch (worldStage("tutorial_fix_ebo")) {
        case 0: case 10: return "Find the engine room";
        case 20: return outside ? "Search the proton missile" : "Take the lift outside";
        case 30: {
            if (outside) return "Return inside the ship";
            const WorldObject *door=worldGet(worldFind("engine_door",0,W_DOOR));
            return door && (door->flags&WF_LOCKED) ? "Mine the engine door" : "Check the hyperdrive";
        }
        case 40: return "Repair the hyperdrive";
        case 50: case 60: case 65: return "Reconnect the port engine";
        case 70: return "Galaxy map: Peragus";
        default: return NULL;
    }
}

static uint32_t participant(const char *tag,uint32_t fallback) {
    if (!*tag) return fallback;
    if (!strcasecmp(tag,"OWNER")) return scene.actor;
    if (!strcasecmp(tag,"PLAYER") || !strcasecmp(tag,"PC")) return worldPC();
    uint32_t id=worldFind(tag,0,0);
    return id==W_INVALID ? fallback : id;
}
static bool present(void *ctx,const char *speaker) {
    (void)ctx;
    return participant(speaker,W_INVALID)!=W_INVALID;
}
static uint32_t performer(const TalkAnimation *a) {
    // Missing named extras must not transfer their pose to the speaker.
    if (!*a->participant || !strcasecmp(a->participant,"SPEAKER")) return world.speaker;
    if (!strcasecmp(a->participant,"LISTENER")) return world.listener;
    return participant(a->participant,W_INVALID);
}

// A use-computer loop is a contact animation. The preceding movement can
// stop short of its waypoint, and an invisible console's origin is usually
// above the deck. Approach the panel in XY without bypassing the walkmesh.
static void consolePose(uint32_t id) {
    WorldObject *actor=worldGet(id),*panel=worldGet(world.listener);
    if (!actor || actor->type!=W_CREATURE || !panel || panel->type!=W_PLACEABLE ||
        area.actors[id].orientLocked || area.actors[id].noOrient) return;
    WorldPos to=panel->pos;
    to.z=actor->pos.z;
    float d=worldDistance(actor->pos,to);
    if (d>5 || d<.01f) return;
    if (d>.65f) {
        WorldPos contact=to;
        contact.x+=(actor->pos.x-to.x)*(.65f/d);
        contact.y+=(actor->pos.y-to.y)*(.65f/d);
        worldMove(id,&actor->pos,contact,d);
    }
    actor->pos.yaw=bearing(actor->pos,to);
}
static void stage(const TalkNode *n) {
    // Preserve the actual actor IDs, even when a script changes PLAYER or
    // replaces an NPC between nodes. Move renewed cues past the old prefix.
    unsigned old=stagedCount;
    if (n) for (unsigned j=0;j<n->animation_count;++j) {
        const TalkAnimation *a=n->animations+j;
        uint32_t id=performer(a);
        if (!worldGet(id)) continue;
        unsigned i=0;
        while (i<stagedCount && staged[i]!=id) ++i;
        if (i==stagedCount) staged[stagedCount++]=id;
        else if (i<old) {
            staged[i]=staged[--old];
            staged[old]=id;
        }
        // Some stunt actors are spawned after the conversation opens. An
        // empty participant names OWNER (101kreia), not an absent actor.
        if (performance.stunt && a->animation>=1000 && a->animation<1800) {
            const TalkInfo *info=talk_info(conversation);
            for (unsigned k=0;k<info->stunt_count;++k) {
                const TalkStunt *s=info->stunts+k;
                uint32_t actor=*s->participant ? participant(s->participant,W_INVALID) : scene.actor;
                if (actor==id) performance.stunt(id,s->model);
            }
        }
        if (a->animation==10121 || a->animation==10125) consolePose(id);
        worldAction(id,300,0,position(id),0,a->animation);
    }
    // Zero-time links can run staging scripts between two shots. Do not
    // expose idle for a single frame (e.g. 101Awake's move to the floor).
    if (n && !n->duration_ms && !n->wait_flags) return;
    while (old) {
        uint32_t id=staged[--old];
        WorldObject *o=worldGet(id);
        // A stunt can finish metres from the live actor. Keep its landing
        // through reaction shots until a new order or the scene handoff.
        if (n && o && talk_info(conversation)->stunt_count && o->animation>=1000 && o->animation<1800) continue;
        staged[old]=staged[--stagedCount];
        if (o && o->animation>=1000) worldAction(id,300,0,o->pos,0,-1);
        if (o && performance.stunt && talk_info(conversation)->stunt_count) performance.stunt(id,NULL);
    }
}

static void face(uint32_t id,WorldObject *o,WorldPos other) {
    const ActorState *actor=area.actors+id;
    if (o->type==W_CREATURE && !worldProne(o) && !actor->noOrient && !actor->orientLocked &&
        (o->pos.x!=other.x || o->pos.y!=other.y)) o->pos.yaw=bearing(o->pos,other);
}

static void perform(void *ctx,const TalkNode *n) {
    (void)ctx;
    skipRequested=finishingActions=false;
    world.lastSpeaker=world.speaker;
    world.speaker=participant(n->speaker,n->reply ? scene.target : scene.actor);
    world.listener=participant(n->listener,world.speaker==scene.target ? scene.actor : scene.target);
    WorldObject *s=worldGet(world.speaker), *l=worldGet(world.listener);
    if (s && l && s!=l && !talk_info(conversation)->animated_cut &&
        (n->duration_ms || (!n->reply && *n->text)) && n->camera_angle<4) {
        face(world.speaker,s,l->pos);
        face(world.listener,l,s->pos);
    }
    if (hooks.trace) hooks.trace(n->reply ? "reply" : "entry",scene.name,n->index);
    cinemaNode(n,world.speaker,world.listener);
    if (performance.line) talk_voice_ms(conversation,performance.line(talk_info(conversation),n));
    stage(n);
    if (n->plot_index>=0 && n->plot_xp_percentage>0) {
        const PlotRow *r=plotRow(P_XP,n->plot_index);
        if (r) worldReward(lroundf(r->value*n->plot_xp_percentage),0);
    }
}
static void quest(void *ctx,const char *name,int32_t stage) { (void)ctx; worldJournal(name,stage,false); }
static bool waiting(void *ctx,const TalkNode *n) {
    (void)ctx;
    if (cinemaWaiting()) return true;
    if ((n->wait_flags&4) && performance.playing && !world.paused) {
        for (unsigned i=0;i<n->animation_count;++i) {
            const TalkAnimation *a=n->animations+i;
            if (performance.playing(performer(a),a->animation)) return true;
        }
    }
    if (n->wait_flags&2) for (unsigned i=0;i<commandCount;++i) {
        const Command *q=commands+i;
        if (!q->parallel && (q->actor==world.speaker || q->actor==world.listener)) return true;
    }
    return false;
}

bool directorBegin(const Request *r,Performance api) {
    const PlotResource *dlg=plotFind(2029,world.module,r->name);
    FILE *f=plotRead(dlg);
    if (!f || conversation) { worldFault("dialogue unavailable",r->name,r->actor); return false; }
    scene=*r; performance=api;
    conversation=talk_open(f,dlg->size,(TalkHooks){worldTalkScript,perform,quest,waiting,present},NULL);
    if (!conversation) { worldFault("invalid dialogue",r->name,dlg->size); return false; }
    game.scriptObject=r->actor;
    COPY(game.dialogue,r->name);
    world.speaker=r->actor; world.listener=r->target;
    world.inDialog=true;
    const TalkInfo *info=talk_info(conversation);
    cinemaBegin(info); cinemaSeed(r->name);
    if (api.track && *info->ambient_track) api.track(info->ambient_track);
    return talk_begin(conversation)!=TALK_ERROR;
}
bool directorMovie(Request *r) {
    return game.pending && game.requests[0].kind==REQ_MOVIE && worldPoll(r);
}
// Leave time for the shot's delayed actions, including a walk to a mark
// issued by the last callback. Never hold the shot past its normal duration.
static bool canSkip(const TalkNode *n) {
    if (n->delay==UINT32_MAX && (n->reply || !*n->text || world.speaker!=game.scriptObject)) return true;
    uint32_t elapsed=talk_elapsed_ms(conversation);
    if (elapsed>=n->duration_ms) return true;
    float left=(n->duration_ms-elapsed)*.001f;
    for (unsigned i=0;i<commandCount;++i) {
        const Command *q=commands+i;
        if (q->actor!=game.scriptObject) continue;
        if (q->action==7 && q->remaining<=left) {
            finishingActions=true;
            return false;
        }
        if (finishingActions && q->action==22 && worldGet(q->target) && world.objects[q->target].type==W_WAYPOINT)
            return false;
    }
    if (!finishingActions) return true;
    finishingActions=false;
    return false;
}
TalkState directorAdvance(uint32_t ms,bool skip,int choice) {
    if (!conversation) return TALK_DONE;
    TalkState before=talk_state(conversation);
    if (worldConversationPaused()) return before;
    if (before==TALK_PLAYING && skip && talk_info(conversation)->skippable && !talk_current(conversation)->unskippable)
        skipRequested=true;
    TalkState state=choice>=0 ? talk_choose(conversation,choice) :
        talk_tick(conversation,ms,before==TALK_PLAYING && skipRequested && canSkip(talk_current(conversation)));
    // An instantaneous staging entry can move an actor and cut the camera
    // before the destination pose on the next entry. Present them together,
    // but consume at most one extra link so a zero-time cycle still yields.
    if (state==TALK_PLAYING && talk_info(conversation)->animated_cut && !game.pending && !worldConversationPaused()) {
        const TalkNode *n=talk_current(conversation);
        if (!n->reply && !n->duration_ms && !n->wait_flags && !n->animation_count)
            state=talk_tick(conversation,0,false);
    }
    if (state==TALK_CHOICES && before!=state) {
        // A zero-time link is no longer transient once it opens the reply
        // list. Don't keep playing the last shot's loop while facing the PC.
        const TalkNode *n=talk_current(conversation);
        if (!n->duration_ms && !n->wait_flags && !n->animation_count && !talk_info(conversation)->stunt_count) {
            stage(NULL);
            WorldObject *s=worldGet(world.speaker),*l=worldGet(world.listener);
            if (s && l && !talk_info(conversation)->animated_cut) {
                face(world.speaker,s,l->pos);
                face(world.listener,l,s->pos);
            }
        }
        cinemaChoices(talk_choice(conversation,0));
    }
    if (state==TALK_ERROR) worldFault("dialogue traversal",scene.name,0);
    return state;
}
void directorClose(void) {
    if (!conversation) return;
    const TalkInfo *info=talk_info(conversation);
    stage(NULL);
    if (performance.track && *info->ambient_track) performance.track(NULL);
    cinemaEnd();
    talk_close(conversation); conversation=NULL;
    game.scriptObject=0;
    worldTalkEnd(scene.actor);
    if (!strcasecmp(scene.name,"106percut") && !strcasecmp(world.module,"107per") && !worldNumber("107PER_MG_FINISHED"))
        worldRequest((Request){.kind=REQ_TURRET});
}

void directorPlanet(int id) {
    if (!worldSelectable(id)) return;
    world.planet=id;
    worldScript("k_sup_galaxymap",worldPC(),0,NULL);
}
bool directorRace(const char *module) {
    return !strcasecmp(module,"211tel") || !strcasecmp(module,"371nar") || !strcasecmp(module,"510ond");
}
bool directorGuns(const char *module) { return !strcasecmp(module,"421dxn") || !strcasecmp(module,"505ond"); }
void directorTurret(const TurretResult *r) {
    if (r->dialog && *r->dialog) {
        worldSetNumber("107PER_MG_LEFT",0); worldSetNumber("107PER_MG_DEAD",r->kills);
        worldSetNumber("107PER_MG_EBON",r->boarded); worldSetNumber("107PER_MG_FINISHED",1);
        uint32_t atton=worldFind("Atton",0,W_CREATURE);
        worldBegin(worldGet(atton) ? atton : W_AREA,worldPC(),r->dialog,0);
    } else {
        char key[64];
        snprintf(key,sizeof(key),"%s_Total_Enemies",r->module); worldSetNumber(key,r->total);
        snprintf(key,sizeof(key),"%s_Dead_Enemies",r->module); worldSetNumber(key,r->kills);
        snprintf(key,sizeof(key),"%s_Turret_Done",r->module); worldSetBoolean(key,false);
        if (!strcasecmp(r->module,"421dxn")) worldSetNumber("401DXN_STARTED",4);
        worldReward(r->xp,0);
        worldTransition(r->destination,r->waypoint);
    }
}
void directorPazaak(const Request *r,const PazaakResult *out) {
    world.credits+=out->creditDelta;
    world.pazaak=out->result;
    memcpy(game.chosen,out->chosen,sizeof(game.chosen));
    if (*r->name) worldScript(r->name,r->actor,0,NULL);
}
