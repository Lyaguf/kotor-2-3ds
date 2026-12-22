#include "engine.h"
#include <stdlib.h>

_Static_assert(sizeof(WorldObject)==1324+sizeof(CombatObject),"world blueprint ABI");
static uint32_t templateKind(uint32_t type) {
    switch (type) {
        case W_CREATURE:return 2027;
        case W_ITEM:return 2025;
        case W_TRIGGER:return 2032;
        case W_DOOR:return 2042;
        case W_PLACEABLE:return 2044;
        case W_WAYPOINT:return 2058;
        case W_ENCOUNTER:return 2040;
        case W_STORE:return 2051;
        case W_SOUND:return 2035;
        default:return 0;
    }
}

uint32_t worldFind(const char *tag,unsigned occurrence,uint32_t types) {
    if (!tag || !*tag) return W_INVALID;
    for (uint32_t i=1;i<world.count;++i) {
        WorldObject *o=worldGet(i);
        if (!o || (o->flags&WF_HIDDEN && i>=W_EXILE && i<W_FIRST) || (types && !(o->type&types))) continue;
        if (!strcasecmp(o->tag,tag) && !occurrence--) return i;
    }
    return W_INVALID;
}

void worldLoadInventory(uint32_t owner,const WorldItem *items,uint32_t n) {
    WorldObject *o=worldGet(owner);
    if (!o || o->type==W_ENCOUNTER || o->type==W_SOUND || o->type==W_ITEM) return;
    for (uint32_t j=0;j<n;++j) {
        uint32_t id=worldSpawn(items[j].ref,W_ITEM,o->pos,owner,items[j].count&0x7fffffffu);
        WorldObject *item=worldGet(id);
        if (!item) continue;
        item->combat.noDrop=items[j].count>>31;
        if (items[j].slot==-2) item->member.flags|=MF_INFINITE;
        else item->slot=items[j].slot;
    }
}

uint32_t worldSpawn(const char *ref,uint32_t type,WorldPos pos,uint32_t owner,int count) {
    if (!ref || !*ref || count<=0) return W_INVALID;
    uint32_t kind=templateKind(type);
    const PlotResource *r=plotFind(kind,world.module,ref);
    if (!r) {
        // Reused areas inherit the same blueprint scope as their scripts.
        const WorldObject *source=worldGet(W_AREA);
        if (source && strcasecmp(source->ref,world.module)) r=plotFind(kind,source->ref,ref);
    }
    FILE *f=plotRead(r);
    if (!f) {
        if (hooks.trace) hooks.trace("absent blueprint",ref,type);
        return W_INVALID;
    }
    if (world.count>=W_LIMIT) { worldFault("too many objects",ref,type); return W_INVALID; }
    uint32_t n=0,id=world.count;
    WorldObject *o=world.objects+id;
    if (!fread(&n,4,1,f) || n>W_LIMIT || r->size!=4+sizeof(*o)+n*sizeof(WorldItem) || !fread(o,sizeof(*o),1,f) || o->type!=type) {
        worldFault("bad template",ref,type); return W_INVALID;
    }
    WorldItem *items=NULL;
    if (n) {
        items=malloc(n*sizeof(*items));
        if (!items || fread(items,sizeof(*items),n,f)!=n) { free(items); worldFault("template contents",ref,n); return W_INVALID; }
    }
    ++world.count;
    o->pos=pos; o->owner=owner;
    if (type==W_ITEM) o->stack=(o->stack ? o->stack : 1)*count;
    if (n) {
        if (type==W_SOUND || type==W_ENCOUNTER) {
            WorldItem *newItems=realloc(world.contents,(world.contentCount+n)*sizeof(WorldItem));
            if (!newItems) { --world.count; free(items); return W_INVALID; }
            world.contents=newItems;
            o->contents=world.contentCount;
            memcpy(world.contents+o->contents,items,n*sizeof(*items));
            world.contentCount+=n;
        } else {
            worldLoadInventory(id,items,n);
            o->contents=o->items=0;
        }
        free(items);
    }
    if (type==W_CREATURE) worldEvent(id,WE_SPAWN,worldPC());
    return id;
}

void worldDestroy(uint32_t id) {
    WorldObject *o=worldGet(id);
    if (!o || id<W_EXILE) return;
    clearCommands(id,true);
    if (id<W_FIRST) { o->flags|=WF_HIDDEN; return; }
    if (o->type==W_ITEM && o->owner) membersLose(id);
    if (!worldGet(id)) return;
    o->flags|=WF_DESTROYED;
    effectsClear(id);
    for (uint32_t i=W_FIRST;i<world.count;++i) {
        WorldObject *item=worldGet(i);
        if (item && item->owner==id) worldDestroy(i);
    }
}

float worldDistance(WorldPos a,WorldPos b) {
    float x=b.x-a.x,y=b.y-a.y,z=b.z-a.z;
    return sqrtf(x*x+y*y+z*z);
}
bool worldInside(const WorldObject *o,WorldPos p) {
    if (!o || o->points<3 || o->polygon>world.vertexCount || o->points>world.vertexCount-o->polygon) return false;
    bool inside=false;
    const WorldPoint *v=world.vertices+o->polygon;
    float min=v[0].z,max=min;
    for (unsigned i=0,j=o->points-1;i<o->points;j=i++) {
        if (v[i].z<min) min=v[i].z;
        if (v[i].z>max) max=v[i].z;
        if ((v[i].y>p.y)!=(v[j].y>p.y) && p.x<(v[j].x-v[i].x)*(p.y-v[i].y)/(v[j].y-v[i].y)+v[i].x) inside=!inside;
    }
    return inside && p.z>=min-2 && p.z<=max+3;
}
int worldReputation(uint32_t a,uint32_t b) {
    WorldObject *x=worldGet(a),*y=worldGet(b);
    if (!x || !y) return -1;
    if (a==b || (membersInParty(a) && membersInParty(b))) return 100;
    return (unsigned)x->faction<32 && (unsigned)y->faction<32 ? game.reputation[x->faction][y->faction] : 50;
}
// Perception scripts can issue attack orders well beyond the automatic
// encounter radius. Gate before turning, posting combat, or firing OnAttacked.
bool worldCanEngage(uint32_t attacker,uint32_t target) {
    WorldObject *a=worldGet(attacker), *b=worldGet(target);
    if (!a || !b) return false;
    if (a->type!=W_CREATURE || b->type!=W_CREATURE || area.actors[attacker].fake || area.actors[target].fake ||
        partySide(attacker)==partySide(target) || (worldReputation(attacker,target)>10 && worldReputation(target,attacker)>10))
        return true;
    // The party can deliberately take a long shot. Its victim can return fire.
    if (!partySide(attacker) && area.actors[target].attack!=attacker &&
        area.actors[attacker].attack!=target && worldDistance(a->pos,b->pos)>=ENCOUNTER_RANGE) return false;
    return worldCombatSight(a->pos,b->pos);
}
void worldAttack(uint32_t attacker,uint32_t target) {
    WorldObject *a=worldGet(attacker), *b=worldGet(target);
    if (!a || !b || attacker==target || (a->flags|b->flags)&(WF_DEAD|WF_HIDDEN)) return;
    if (area.actors[attacker].attack==target && world.combat) return;
    if (!worldCanEngage(attacker,target)) return;
    area.actors[attacker].attack=target;
    world.lastAttacker=attacker;
    if (a->type==W_CREATURE) a->pos.yaw=bearing(a->pos,b->pos);
    if (!world.combat) {
        world.combat=true;
        worldRequest((Request){.kind=REQ_COMBAT,.actor=attacker,.target=target});
    }
    // A lock's OnMeleeAttacked can check GetLastWeaponUsed. Dispatch it
    // at impact, when the actual striking hand is known, not on approach.
    if (b->type==W_DOOR && (b->flags&WF_LOCKED) && worldBashable(b)) {
        // Shipped UTDs can start with CurrentHP three times their HP.
        if (b->hp>b->maxHP) b->maxHP=b->hp;
    } else worldEvent(target,WE_ATTACK,attacker);
}

bool worldMove(uint32_t actor,WorldPos *at,WorldPos to,float distance) {
    if (hooks.move) return hooks.move(actor,at,to,distance);
    float length=worldDistance(*at,to);
    if (length<=distance) { *at=to; return true; }
    float f=distance/length;
    at->x+=(to.x-at->x)*f; at->y+=(to.y-at->y)*f; at->z+=(to.z-at->z)*f;
    return true;
}
// Scripted movement (including jumps) can activate cutscenes with a party
// member or bystander as GetEnteringObject. The leader is tracked separately
// in proximity(), including when the player walks or changes party leader.
void worldCrossings(uint32_t actor,WorldPos before) {
    WorldObject *o=worldGet(actor);
    if (!o || actor==worldPC() || o->type!=W_CREATURE || o->flags&(WF_HIDDEN|WF_DEAD)) return;
    WorldPos after=o->pos;
    if (after.x==before.x && after.y==before.y && after.z==before.z) return;
    uint32_t count=world.count;
    for (uint32_t i=W_FIRST;i<count;++i) {
        WorldObject *t=worldGet(i);
        if (!t || t->type!=W_TRIGGER || !t->points || (!*t->scripts[WE_ENTER] && !*t->scripts[WE_EXIT])) continue;
        bool inside=worldInside(t,after);
        if (inside!=worldInside(t,before)) worldEvent(i,inside ? WE_ENTER : WE_EXIT,actor);
        if (!worldGet(actor)) break;
    }
}
void worldWalk(uint32_t actor,WorldPos dest,float distance) {
    WorldObject *o=worldGet(actor);
    if (!o) return;
    if (!area.actors[actor].orientLocked) o->pos.yaw=bearing(o->pos,dest);
    dest.yaw=o->pos.yaw;
    WorldPos before=o->pos;
    if (!worldMove(actor,&o->pos,dest,distance)) worldEvent(actor,WE_BLOCKED,area.actors[actor].blocker);
    else worldCrossings(actor,before);
}
void worldLock(uint32_t id,bool locked) {
    WorldObject *o=worldGet(id);
    if (!o || locked==!!(o->flags&WF_LOCKED)) return;
    flag(o,WF_LOCKED,locked);
    worldEvent(id,locked ? WE_LOCK : WE_UNLOCK,worldPC());
}
void worldDoorState(uint32_t id,bool opened,uint32_t source) {
    WorldObject *o=worldGet(id);
    if (!o || !!(o->flags&WF_OPEN)==opened) return;
    world.lastUsed=source;
    flag(o,WF_OPEN,opened);
    worldEvent(id,opened ? WE_OPEN : WE_CLOSE,source);
}
void worldDoor(uint32_t id,bool opened) {
    WorldObject *o=worldGet(id);
    if (!o || !!(o->flags&WF_OPEN)==opened) return;
    world.lastUsed=worldPC();
    if (opened && (o->flags&WF_LOCKED)) {
        uint32_t item=W_INVALID;
        for (uint32_t i=W_FIRST;i<world.count && *o->key;++i) {
            WorldObject *key=worldGet(i);
            if (key && key->type==W_ITEM && membersInParty(key->owner) && (!strcasecmp(key->tag,o->key) || !strcasecmp(key->ref,o->key))) { item=i; break; }
        }
        if (item==W_INVALID) {
            if (!worldEvent(id,WE_FAIL,worldPC())) worldMessage("Locked");
            return;
        }
        if (o->flags&WF_CONSUME_KEY) worldDestroy(item);
        worldLock(id,false);
    }
    worldDoorState(id,opened,worldPC());
}
bool worldPick(uint32_t id,uint32_t actor,int skill,int bonus) {
    WorldObject *o=worldGet(id);
    if (!o || !(o->flags&WF_LOCKED)) return false;
    int rank=membersSkill(actor,skill);
    if (!(o->flags&WF_KEY) && rank>0 && rank+bonus+(world.combat ? (int)worldRandom(20)+1 : 20)>=o->dc)
        worldLock(id,false);
    else worldEvent(id,WE_FAIL,actor);
    return !(o->flags&WF_LOCKED);
}
void worldUnlock(uint32_t id,uint32_t actor,int skill) {
    worldPick(id,actor,skill,0);
}
void worldBurn(uint32_t id) {
    WorldObject *o=worldGet(id);
    if (!o || !(o->flags&WF_TRAP)) return;
    if (!worldEvent(id,WE_TRAP,worldPC())) effectsDamage(id,worldPC(),(int)worldRandom(6)+1,0,0);
    flag(o,WF_TRAP,false);
}
bool worldBashable(const WorldObject *obj) {
    // A key-required container without a key tag can use OnDamaged to
    // implement a bash-only lock. Never bypass named keys or plot protection.
    return !(obj->flags&(WF_PLOT|WF_MIN_HP)) && !*obj->key &&
        (!(obj->flags&WF_KEY) || (obj->type==W_PLACEABLE && *obj->scripts[WE_DAMAGE]));
}
// traps.2da groups strong/devastating kits separately. The two rockfalls
// have their own scripts and are not ground mines.
int worldMineEffect(int trap) {
    static const uint16_t effects[]={
        3004,3004,3004, 3003,3003,3003, 3010,3010,3010, 3006,3006,3006, 0,0,
        3007,3007,3007, 3004,3004, 3003,3003, 3010,3010, 3006,3006, 3007,3007
    };
    return (unsigned)trap<COUNT(effects) ? effects[trap] : 0;
}
static bool trapKnown(const WorldObject *o) {
    return (o->flags&WF_PERCEIVED) || membersInParty(o->owner) || membersSkill(worldPC(),3)+20>=o->level;
}
bool worldMineVisible(const WorldObject *o) {
    return o->type==W_TRIGGER && (o->flags&WF_TRAP) && !(o->flags&(WF_DESTROYED|WF_HIDDEN)) &&
        worldMineEffect(o->trap) && trapKnown(o);
}
static int lockBlast(const WorldObject *obj,const WorldObject *it) {
    if (!obj || obj->flags&WF_NO_BLAST || !it || it->type!=W_ITEM || it->baseItem!=58 || it->slot>=0 || !membersInParty(it->owner)) return 0;
    for (unsigned i=0;i<plotCount(P_TRAPS);++i) {
        int effect=worldMineEffect(i);
        if (effect!=3003 && effect!=3010 && effect!=3007) continue;
        const PlotRow *r=plotRow(P_TRAPS,i);
        if (r && !strcasecmp(it->ref,r->trap.kit)) return effect;
    }
    return 0;
}
bool worldExplosive(const WorldObject *obj,const WorldObject *it) { return lockBlast(obj,it)!=0; }
bool worldBlast(uint32_t actor,uint32_t target,uint32_t item) {
    WorldObject *obj=worldGet(target),*it=worldGet(item);
    int effect=lockBlast(obj,it);
    if (!effect || !(obj->flags&WF_LOCKED) || membersSkill(actor,1)<1) return false;
    WorldPos charge=obj->pos;
    charge.z+=obj->type==W_DOOR ? .85f : .45f;
    if (obj->type==W_DOOR) {
        WorldPos p=position(actor);
        float c=cosf(charge.yaw*RAD),s=sinf(charge.yaw*RAD);
        float side=copysignf(DOOR_CLEARANCE+.05f,(p.x-charge.x)*c+(p.y-charge.y)*s);
        charge.x+=side*c; charge.y+=side*s;
    }
    worldAction(actor,300,target,obj->pos,1,33);
    membersConsume(item,1);
    worldVisual(target,charge,effect,0);
    worldVisual(target,obj->pos,6002,.6f);
    worldLock(target,false);
    if (!worldBusy()) worldUse(target);
    return true;
}
// Closed GIT doors can cross an otherwise continuous WOK. Test both sides of
// the leaf so a creature spawned at a transition marker can still move away.
uint32_t worldBlocking(WorldPos a,WorldPos b) {
    for (uint32_t i=W_FIRST;i<world.count;++i) {
        WorldObject *o=worldGet(i);
        if (!o || o->type!=W_DOOR || o->flags&WF_HIDDEN) continue;
        // Reject segments outside the leaf's bounds before doing rotation
        // and animation checks for every sight ray in the area.
        const float reach=1.55f+2*DOOR_CLEARANCE;
        if ((a.x<o->pos.x-reach && b.x<o->pos.x-reach) ||
            (a.x>o->pos.x+reach && b.x>o->pos.x+reach) ||
            (a.y<o->pos.y-reach && b.y<o->pos.y-reach) ||
            (a.y>o->pos.y+reach && b.y>o->pos.y+reach)) continue;
        if ((o->flags&WF_OPEN) && (!hooks.doorOpening || !hooks.doorOpening(i))) continue;
        float c=cosf(o->pos.yaw*RAD),s=sinf(o->pos.yaw*RAD);
        float x=a.x-o->pos.x,y=a.y-o->pos.y,dx=b.x-a.x,dy=b.y-a.y;
        float d=x*c+y*s,delta=dx*c+dy*s;
        if (d*delta>=0 || (fabsf(d+delta)>DOOR_CLEARANCE && d*(d+delta)>0)) continue;
        // Clip the whole segment to the thickness of the door. A diagonal
        // ray can cut through a jamb but miss the leaf at its centre plane.
        float side=copysignf(DOOR_CLEARANCE,d);
        float enter=fmaxf(0,(side-d)/delta),exit=fminf(1,(-side-d)/delta);
        float lateral=x*s-y*c,along=dx*s-dy*c;
        float u=lateral+enter*along,v=lateral+exit*along,width=1.55f+DOOR_CLEARANCE;
        if ((u>=width && v>=width) || (u<=-width && v<=-width)) continue;
        float t=fminf(1,-d/delta);
        if (fabsf(o->pos.z-(a.z+t*(b.z-a.z)))<=2.2f) return i;
    }
    return 0;
}

static float interactDistance(uint32_t id) {
    const WorldObject *o=worldGet(id);
    if (!o || (o->owner && o->type!=W_TRIGGER) || o->flags&(WF_HIDDEN|WF_UNSELECTABLE) || id==worldPC()) return INFINITY;
    // SpawnAvailableNPC puts crew on deck without adding them to the
    // travelling party. Unspawned roster members are already WF_HIDDEN.
    if (id<W_FIRST && (id<W_NPC || id>=W_PUP || (!*o->talk && !*o->scripts[WE_DIALOG])))
        return INFINITY;
    if (o->type==W_CREATURE && (o->flags&WF_DEAD) && !(o->flags&(WF_USABLE|WF_SELECT_DEAD))) return INFINITY;
    if (o->type==W_PLACEABLE && !(o->flags&(WF_USABLE|WF_INVENTORY|WF_TRAP)) && !*o->talk && !*o->scripts[WE_USE]) return INFINITY;
    if (o->type==W_DOOR && (o->flags&WF_OPEN) && !*o->destination && !*o->scripts[WE_CLICK]) return INFINITY;
    if (o->type==W_TRIGGER) {
        if (!(o->flags&WF_TRAP) || !trapKnown(o)) return INFINITY;
    } else if (!(o->type&(W_DOOR|W_PLACEABLE|W_STORE|W_CREATURE|W_ITEM))) return INFINITY;
    WorldPos p=position(worldPC());
    float d=worldDistance(p,o->pos);
    if (d>3.1f || fabsf(p.z-o->pos.z)>1.9f) return INFINITY;
    if (o->type!=W_DOOR && worldBlocking(p,o->pos)) return INFINITY;
    return d-.55f*cosf((p.yaw-bearing(p,o->pos))*RAD);
}

uint32_t worldTarget(uint32_t selected,bool next) {
    if (!next && selected && isfinite(interactDistance(selected))) return selected;
    float best=INFINITY;
    uint32_t result=0;
    for (uint32_t k=0;k<world.count;++k) {
        uint32_t id=next ? (selected+1+k)%world.count : k;
        float d=interactDistance(id);
        if (!isfinite(d)) continue;
        if (next) return id;
        // Nearby objects take priority over followers, not stationary crew.
        if (id<W_FIRST && membersInParty(id)) d+=5;
        if (d<best) { result=id; best=d; }
    }
    return result;
}

void worldUse(uint32_t target) {
    WorldObject *o=worldGet(target), *player=worldGet(worldPC());
    if (!o || !player || target==worldPC()) return;
    game.interaction=target; world.lastUsed=worldPC();
    player->pos.yaw=bearing(player->pos,o->pos);
    if (o->type==W_CREATURE && !(o->flags&WF_DEAD)) {
        if (worldReputation(target,worldPC())<=10) { worldAttack(worldPC(),target); return; }
        if (!worldProne(o) && !area.actors[target].noOrient && !area.actors[target].orientLocked)
            o->pos.yaw=bearing(o->pos,player->pos);
        world.lastSpeaker=worldPC();
        if (!worldEvent(target,WE_DIALOG,worldPC())) worldBegin(target,worldPC(),o->talk,0);
        return;
    }
    if (o->type==W_ITEM) { membersTransfer(target,worldPC()); return; }
    if (o->type==W_STORE) { worldRequest((Request){.kind=REQ_STORE,.actor=target,.target=worldPC()}); return; }
    if (o->type==W_TRIGGER && (o->flags&WF_TRAP)) {
        worldRequest((Request){.kind=REQ_UNLOCK,.actor=target});
        return;
    }
    if (o->flags&WF_LOCKED && !(o->flags&WF_OPEN)) {
        if (o->type==W_DOOR && worldEvent(target,WE_CLICK,worldPC())) return;
        if (((o->flags&WF_KEY) || *o->key) && !worldBashable(o)) {
            if (!(o->flags&WF_NO_BLAST) && !*o->key) {
                for (uint32_t j=W_FIRST;j<world.count;++j) if (worldExplosive(o,worldGet(j))) {
                    worldRequest((Request){.kind=REQ_UNLOCK,.actor=target});
                    return;
                }
            }
            worldDoor(target,true);
            if (!(o->flags&WF_OPEN) || worldBusy()) return;
        } else {
            worldRequest((Request){.kind=REQ_UNLOCK,.actor=target});
            return;
        }
    }
    if (!worldGet(target)) return;
    if (o->flags&WF_TRAP) worldBurn(target);
    if (o->type==W_DOOR) {
        if (worldEvent(target,WE_CLICK,worldPC())) return;
        if (!(o->flags&WF_OPEN)) worldDoor(target,true);
        if ((o->flags&WF_OPEN) && *o->destination && !worldBusy()) worldTransition(o->destination,o->waypoint);
        return;
    }
    if (worldEvent(target,WE_USE,worldPC()) || worldEvent(target,WE_CLICK,worldPC())) return;
    if (o->flags&(WF_INVENTORY|WF_DEAD) || o->items) {
        worldDoor(target,true);
        worldRequest((Request){.kind=REQ_CONTAINER,.actor=target});
    } else if (*o->talk) worldBegin(target,worldPC(),o->talk,0);
    else if (*o->destination) worldTransition(o->destination,o->waypoint);
}

static void encounter(uint32_t id,WorldObject *o) {
    if (!(o->flags&WF_USABLE) || o->contents>world.contentCount || o->items>world.contentCount-o->contents) return;
    flag(o,WF_USABLE,false);
    for (uint32_t i=0;i<o->items && (o->level<=0 || i<(uint32_t)o->level);++i) {
        const WorldItem *item=world.contents+o->contents+i;
        WorldPos p=o->pos;
        if ((uint32_t)item->slot<world.vertexCount) {
            WorldPoint v=world.vertices[item->slot]; p=(WorldPos){v.x,v.y,v.z,0};
        }
        uint32_t creature=worldSpawn(item->ref,W_CREATURE,p,0,1);
        if (worldGet(creature)) area.actors[creature].encounter=id;
    }
}

static void remains(uint32_t id,WorldObject *o) {
    for (unsigned j=0;j<commandCount;++j)
        if (commands[j].actor==id && commands[j].parallel && commands[j].closure) return;
    uint32_t bag=0;
    for (uint32_t j=W_FIRST;j<world.count;++j) {
        WorldObject *it=worldGet(j);
        if (!it || it->owner!=id || it->type!=W_ITEM || it->combat.noDrop) continue;
        if (!bag) {
            bag=worldSpawn("plc_bag01",W_PLACEABLE,o->pos,0,1);
            WorldObject *loot=worldGet(bag);
            if (!loot) return;
            loot->flags=WF_INVENTORY|WF_USABLE;
            COPY(loot->name,"Remains");
        }
        it->owner=bag;
        it->slot=-1;
    }
    worldDestroy(id);
}

static bool startingConversation(uint32_t actor) {
    for (unsigned j=0;j<commandCount;++j)
        if (commands[j].actor==actor && commands[j].action==204) return true;
    return false;
}

static void proximity(void) {
    uint32_t leader=worldPC();
    WorldPos p=position(leader);
    uint32_t n=world.count;
    for (uint32_t i=W_FIRST;i<n;++i) {
        WorldObject *o=worldGet(i);
        if (!o || o->flags&WF_DEAD) continue;
        if (o->type==W_TRIGGER || o->type==W_ENCOUNTER) {
            if (o->type==W_TRIGGER && o->owner && !o->points && (o->flags&WF_TRAP)) {
                for (uint32_t j=W_EXILE;j<n;++j) {
                    WorldObject *victim=worldGet(j);
                    if (victim && victim->type==W_CREATURE && !(victim->flags&(WF_HIDDEN|WF_DEAD)) &&
                        worldReputation(o->owner,j)<=10 && worldDistance(victim->pos,o->pos)<1.1f) {
                        worldEvent(i,WE_TRAP,j);
                        flag(o,WF_TRAP,false);
                        break;
                    }
                }
                continue;
            }
            bool inside=worldInside(o,p);
            if (inside==!!(o->flags&WF_INSIDE)) continue;
            flag(o,WF_INSIDE,inside);
            if (!inside) { worldEvent(i,WE_EXIT,leader); continue; }
            if (o->flags&WF_TRAP) worldBurn(i);
            // OnEntered can activate a dormant encounter for this crossing.
            worldEvent(i,WE_ENTER,leader);
            if (o->type==W_ENCOUNTER && worldGet(i)) encounter(i,o);
            if (*o->destination && !worldBusy()) worldTransition(o->destination,o->waypoint);
        } else if (o->type==W_CREATURE && !(o->flags&WF_HIDDEN)) {
            float d=worldDistance(o->pos,p);
            bool seen=d<18 && (!hooks.sight || hooks.sight(o->pos,p));
            if (seen!=!!(o->flags&WF_PERCEIVED)) {
                flag(o,WF_PERCEIVED,seen);
                worldEvent(i,WE_NOTICE,leader);
            }
            if (seen && d<ENCOUNTER_RANGE && !world.combat && !worldBusy() && worldReputation(i,leader)<=10 && !area.actors[i].fake)
                worldAttack(i,leader);
        }
        if (worldBusy()) return;
    }
}

void worldTick(float dt) {
    if (dt<=0 || !world.objects || world.paused) return;
    world.clock+=dt;
    game.controls-=dt; game.noticeTime-=dt;
    tickCommands(dt);
    effectsTick(dt);
    if (effectsNeedsCollection()) {
        for (unsigned i=0;i<commandCount;++i) if (commands[i].closure) effectsMark(commands[i].closure);
        effectsCollect();
    }
    if (worldBusy()) return;
    proximity();
    if (worldBusy()) return;
    area.heartbeat-=dt;
    if (area.heartbeat<=0) {
        area.heartbeat=6;
        // This is an engine event, not an ARE heartbeat. The shipped script
        // checks the point totals, alignment and Jedi count and sets the
        // one-shot flag. TSLRCM replaces the second movie with a playable map.
        if (world.members.player==W_EXILE && !world.combat && !worldFrozen() &&
            !(world.available&(1u<<9)) && !worldNumber("000_Event_Movie") && !worldNumber("003_cutscene_mode")) {
            worldScript("k_align_movie",W_MODULE,0,NULL);
            if (worldBusy()) return;
        }
        uint32_t n=world.count;
        for (uint32_t i=1;i<n;++i) {
            WorldObject *o=worldGet(i);
            if (!o || o->flags&WF_HIDDEN || o->owner) continue;
            if (o->flags&WF_DEAD) {
                // Locked fights query fallen squadmates by tag before
                // releasing the area. Elsewhere, scripts wait for remains
                // even while unrelated enemies still have combat targets.
                if (!(world.unescapable && world.combat) && i>=W_FIRST && o->type==W_CREATURE &&
                    !(o->flags&WF_PERSIST_BODY) && !membersInParty(i))
                    remains(i,o);
                continue;
            }
            if (o->type==W_SOUND && (o->flags&WF_USABLE) && hooks.audio && worldDistance(o->pos,position(worldPC()))<o->dc) {
                const char *ref=o->items ? world.contents[o->contents+worldRandom(o->items)].ref : o->talk;
                hooks.audio(413,o->level,ref);
            }
            // The area's heartbeat can put a conversation on a companion's
            // queue. Don't let idle party AI clear it before the next tick.
            if (membersInParty(i) && startingConversation(i)) continue;
            worldEvent(i,WE_HEARTBEAT,worldPC());
        }
    }
}
