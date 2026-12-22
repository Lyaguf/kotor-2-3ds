#include "engine.h"

Command commands[2048];
unsigned commandCount;
static bool ticking;

Command *queueCommand(uint32_t actor,uint16_t action) {
    if (!worldGet(actor)) return NULL;
    if (commandCount>=COUNT(commands)) { worldFault("command limit","",action); return NULL; }
    Command *q=commands+commandCount++;
    *q=(Command){.actor=actor,.action=action,.rate=1,.remaining=-1};
    return q;
}
static void compact(void) {
    unsigned next=0;
    for (unsigned i=0;i<commandCount;++i) {
        if (!commands[i].actor) { if (commands[i].closure) ncs_release(commands[i].closure); continue; }
        if (next!=i) commands[next]=commands[i];
        ++next;
    }
    commandCount=next;
}
void clearCommands(uint32_t actor,bool delayed) {
    for (unsigned i=0;i<commandCount;++i) {
        Command *q=commands+i;
        if ((!actor || q->actor==actor) && (delayed || !q->parallel)) q->actor=0;
    }
    if (actor<W_LIMIT) {
        ActorState *state=area.actors+actor;
        state->action=0; state->follow=state->attack=0; state->run=false;
    }
    if (!ticking) compact();
}

// The last reply can queue another scene on the same actor. Dispatch it
// before end-of-dialogue AI clears the queue to return home. Never jump
// ahead of a movement, wait or other sequential action.
void handoffConversation(uint32_t actor) {
    if (!actor) return;
    for (unsigned i=0;i<commandCount;++i) {
        Command *q=commands+i;
        if (q->actor!=actor || q->parallel) continue;
        if (q->action==204) {
            worldBegin(actor,q->target,q->text,q->param);
            q->actor=0;
            if (!ticking) compact();
        }
        break;
    }
}

static void animate(uint32_t actor,int animation,float rate,float duration) {
    WorldObject *o=worldGet(actor);
    if (!o) return;
    o->animation=animation;
    if (hooks.animate) hooks.animate(actor,animation,rate,duration);
}
void worldAction(uint32_t actor,uint16_t action,uint32_t target,WorldPos pos,float seconds,int param) {
    if (action==300) { animate(actor,param,1,seconds); return; }
    Command *q=queueCommand(actor,action);
    if (!q) return;
    q->target=target; q->param=param; q->remaining=seconds; q->pos=pos;
    if (action==241) q->parallel=true;
}

static bool move(Command *q,WorldObject *o,float dt) {
    WorldPos to=q->pos;
    bool first=!q->started;
    if (q->action==20 && first) {
        float theta=worldRandom(360)*RAD;
        q->pos=to=o->pos;
        to.x+=4*cosf(theta); to.y+=4*sinf(theta); q->pos=to;
    }
    if (q->target) {
        if (!worldGet(q->target)) return true;
        to=position(q->target);
        if (q->action==23) {
            float d=worldDistance(o->pos,to);
            if (d>=q->range) return true;
            float theta=bearing(to,o->pos)*RAD;
            to.x+=cosf(theta)*q->range; to.y+=sinf(theta)*q->range;
        }
    }
    float length=worldDistance(o->pos,to), range=q->action==23 ? 0 : q->range;
    if (length<=range+0.07f) return true;
    if (first && q->remaining<0) q->remaining=4+length*1.5f;
    q->remaining-=dt;
    if (q->remaining<=0) { worldEvent(q->actor,WE_BLOCKED,area.actors[q->actor].blocker); return true; }
    float step=(q->run ? 5.4f : 2.2f)*dt;
    float mult=1.0f+effectsModifier(q->actor,FX_MOVEMENT,-1,0)*0.01f;
    step=fminf(step*fmaxf(0,mult),length-range);
    if (step>0 && !effectsDebilitated(q->actor)) worldWalk(q->actor,to,step);
    area.actors[q->actor].run=q->run;
    return false;
}

static bool perform(Command *q,float dt) {
    uint32_t id=q->actor;
    WorldObject *o=worldGet(id);
    if (!o) return true;
    switch (q->action) {
        case 7: case 294:
            if (q->remaining>0 && (q->remaining-=dt)>0) return false;
            if (q->closure) worldResume(id,q->closure);
            break;
        case 20: case 21: case 22: case 23: case 382: case 383: return move(q,o,dt);
        case 37: worldAttack(id,q->target); break;
        case 40:
            if (!q->started) animate(id,q->param,q->rate,q->remaining);
            return (q->remaining-=dt)<=0;
        // Explicit script orders, unlike player use, can open locked airlocks
        // without changing their locked state or recursively firing OnFail.
        case 43: case 44: worldDoorState(q->target,q->action==43,id); break;
        case 48: case 234: case 501: case 502:
            if (!q->started) {
                if (q->action==48 && !worldCanEngage(id,q->target)) break;
                q->remaining=effectsCommand(id,q->action,q->target,q->pos,q->param);
            }
            return (q->remaining-=dt)<=0;
        case 167: case 730: case 843:
            area.actors[id].follow=q->target;
            area.actors[id].radius=q->range;
            break;
        case 196: case 214:{
            if (q->action==196 && !worldGet(q->target)) break;
            WorldPos before=o->pos;
            o->pos=q->action==196 ? position(q->target) : q->pos;
            worldCrossings(id,before);
            break;
        }
        case 202: return (q->remaining-=dt)<=0;
        case 204: worldBegin(id,q->target,q->text,q->param); break;
        case 205: case 206: game.conversationPaused=q->action==205; break;
        case 240: case 700: worldSpeak(id,worldText(q->param),q->volume); break;
        case 379: o->faction=9; area.actors[id].attack=0; o->flags&=~WF_HOSTILE; break;
        case 483: case 484: worldLock(q->target,q->action==484); break;
        default: worldFault("unscheduled action",o->tag,q->action); break;
    }
    return true;
}
void tickCommands(float dt) {
    static uint8_t blocked[W_LIMIT];
    memset(blocked,0,world.count);
    ticking=true;
    unsigned n=commandCount, destroyFrom=n;
    for (unsigned i=0;i<n;++i) {
        Command *q=&commands[i];
        uint32_t id=q->actor;
        if (!id || (blocked[id] && !q->parallel)) continue;
        if (!q->parallel) area.actors[id].action=q->action;
        if (q->action==241) {
            if ((q->remaining-=dt)<=0 && i<destroyFrom) destroyFrom=i;
            continue;
        }
        bool done=perform(q,dt);
        q->started=true;
        if (done || !q->actor) {
            q->actor=0;
            if (!q->parallel) { area.actors[id].action=0; area.actors[id].run=false; }
        } else if (!q->parallel) blocked[id]=1;
    }
    // DestroyObject cancels the owner's queue. Finish all callbacks due
    // now first (including a_atrissis's departure), then remove actors
    // before a pending area change snapshots this map.
    for (unsigned i=destroyFrom;i<commandCount;++i) {
        Command *q=commands+i;
        if (q->actor && q->action==241 && q->remaining<=0) {
            q->actor=0;
            worldDestroy(q->target);
        }
    }
    ticking=false;
    compact();
    for (uint32_t i=W_EXILE;i<world.count;++i) {
        ActorState *s=area.actors+i;
        if (!s->follow || blocked[i] || !worldGet(i) || !worldGet(s->follow)) continue;
        WorldPos dest=position(s->follow);
        if (worldDistance(position(i),dest)>s->radius+0.2f) worldWalk(i,dest,dt*4.5f);
    }
}
