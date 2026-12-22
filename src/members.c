#include "members.h"
#include "effects.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum { NPC_COUNT = W_PUP-W_NPC, PUP_COUNT = W_FIRST-W_PUP, CLASS_COUNT=17,
       LEVEL_CAP=50, FEAT_COUNT=384, SLOT_BODY=1, RIGHT=4, LEFT=5, ALT_RIGHT=18, ALT_LEFT=19,
       CREDITS=57, CHEMICALS=95, COMPONENTS=96 };

typedef struct {
    uint8_t hitDie, forceDie, saves[LEVEL_CAP][3], grant[FEAT_COUNT];
} ClassRule;
typedef struct {
    char signature[4];
    int32_t xp[LEVEL_CAP];
    uint32_t playable;
    uint8_t influence[NPC_COUNT], share[15], padding, ability[8], untrained[8];
    ClassRule classes[CLASS_COUNT];
} MemberRules;
_Static_assert(sizeof(MemberObject)==80, "member asset layout");
_Static_assert(sizeof(MemberRules)==252+536*CLASS_COUNT, "member rules layout");
static MemberRules rules;
// RemoveAvailableNPC changes the roster immediately, but the actor can still
// own a running conversation, speak, move and execute its last reply.
static uint32_t dismissed;

// A script can enumerate two inventories concurrently, or remove the current item.
static uint32_t inventoryCursor[W_LIMIT], pcCursor;
typedef struct { uint32_t item, from, to; int kind; } InventoryEvent;
static InventoryEvent event;

bool membersLoad(const void *p, size_t size) {
    if (!p || size!=sizeof rules || memcmp(p,"MBR1",4)) return false;
    memcpy(&rules,p,size);
    return true;
}

static int clamp(int64_t n, int lo, int hi) {
    return n<lo ? lo : n>hi ? hi : (int)n;
}

static WorldObject *typed(uint32_t id, unsigned types) {
    WorldObject *o=worldGet(id);
    return o && (o->type&types) ? o : NULL;
}

static WorldObject *creature(uint32_t id) { return typed(id,W_CREATURE); }
static WorldObject *item(uint32_t id) { return typed(id,W_ITEM); }
static bool npcIndex(int n) { return (unsigned)n<NPC_COUNT; }
static bool pupIndex(int n) { return (unsigned)n<PUP_COUNT; }
static bool available(int n) { return npcIndex(n) && (world.available & (1u<<n)); }
static bool bit(const uint32_t *bits, int n) { return (bits[n/32] & (1u<<(n%32)))!=0; }
static int modifier(int score) { return score/2-5; }

void membersInit(void) {
    dismissed=0;
    world.members=(MemberState){ .player=W_EXILE, .lastEquipped=W_INVALID, .levelling=W_INVALID };
    world.available=world.selectable=0;
    world.credits=0;
    world.solo=false;
    world.partySize=1;
    memset(world.party,0,sizeof world.party);
    world.party[0]=world.leader=W_EXILE;
    memset(world.puppets,0,sizeof world.puppets);
    memset(world.puppetOwner,0,sizeof world.puppetOwner);
    for (int n=0;n<NPC_COUNT;n++) world.influence[n]=rules.influence[n];
    for (uint32_t i=W_NPC;i<W_FIRST;i++) world.objects[i]=(WorldObject){0};
    WorldObject *pc=creature(W_EXILE);
    if (pc) { pc->npc=-1; pc->flags=(pc->flags|WF_INVENTORY)&~WF_HIDDEN; }
    memset(inventoryCursor,0,sizeof inventoryCursor);
    event=(InventoryEvent){0};
    pcCursor=0;
}

static int partyIndex(uint32_t id) {
    for (uint32_t i=0;i<world.partySize;i++) if (world.party[i]==id) return (int)i;
    return -1;
}

bool membersInParty(uint32_t id) { return partyIndex(id)>=0; }

static bool setLeader(uint32_t id) {
    int index=partyIndex(id);
    if (index<0 || !creature(id)) return false;
    world.party[index]=world.party[0];
    world.party[0]=world.leader=id;
    return true;
}

static void moveItems(uint32_t from, uint32_t to) {
    for (uint32_t i=W_FIRST;i<world.count;i++) {
        WorldObject *it=item(i);
        if (it && it->owner==from) it->owner=to;
    }
}

static void retireSource(uint32_t id) {
    uint32_t *source=&world.members.source[id-W_NPC];
    WorldObject *o=creature(*source);
    if (o && *source>=W_FIRST && o->npc==(int)(id-W_NPC)) {
        moveItems(*source,id);
        o->flags|=WF_DESTROYED;
    }
    *source=0;
}

// Registration takes a snapshot but leaves the area object addressable until
// promotion. Recruitment scripts still use it for GetLocation and DestroyObject.
static bool registerObject(uint32_t id, uint32_t source, bool byTemplate, bool replace) {
    WorldObject *o=creature(source);
    int n=(int)id-W_NPC;
    if (!o || (creature(id) && !replace && !(dismissed & (1u<<n)))) return false;
    if (id!=source) {
        // A spawned puppet can graduate into a playable NPC (Remote).
        bool puppet=source>=W_PUP && source<W_FIRST && npcIndex(n);
        if (source<W_FIRST && !puppet) return false;
        if (creature(id)) {
            retireSource(id);
            for (uint32_t i=W_FIRST;i<world.count;i++) {
                WorldObject *it=item(i);
                if (it && it->owner==id) it->flags|=WF_DESTROYED;
            }
        }
        if (!puppet) o->npc=n;
        world.objects[id]=*o;
        worldCopyLocals(source,id);
        moveItems(source,id);
        world.members.source[n]=puppet ? 0 : source;
        if (byTemplate) retireSource(id);
    }
    WorldObject *member=&world.objects[id];
    dismissed&=~(1u<<n);
    member->npc=n;
    member->flags|=WF_INVENTORY;
    if (!membersInParty(id)) member->flags|=WF_HIDDEN;
    if (npcIndex(n)) {
        if (!available(n)) {
            world.influence[n]=rules.influence[n];
            world.selectable|=1u<<n;
        }
        world.available|=1u<<n;
        world.members.nativeAlignment[n]=member->alignment;
        // UTC files describe trained levels, but do not carry the matching
        // experience total. Some Jedi templates also have empty Force pools.
        if (member->level>0 && member->level<=LEVEL_CAP && member->xp<rules.xp[member->level-1])
            member->xp=rules.xp[member->level-1];
        if (!member->maxFP) {
            for (int j=0;j<3;j++) {
                int type=member->classes[j];
                if (!member->levels[j] || (unsigned)type>=CLASS_COUNT) continue;
                int die=rules.classes[type].forceDie;
                if (die) member->maxFP+=member->levels[j]*clamp(die+modifier(member->stats[4])+modifier(member->stats[5]),1,INT_MAX);
            }
            if (bit(member->feats,116)) member->maxFP+=40;
            member->fp=member->maxFP;
        }
        WorldObject *pc=creature(W_EXILE);
        if (pc && member->xp<pc->xp*(int64_t)rules.share[n]/100)
            member->xp=(int)(pc->xp*(int64_t)rules.share[n]/100);
    }
    return true;
}

static bool registerTemplate(uint32_t id, const char *ref) {
    if (!ref || !*ref || (creature(id) && !(dismissed&(1u<<(id-W_NPC))))) return false;
    uint32_t source=worldSpawn(ref,W_CREATURE,(WorldPos){0},0,1);
    return registerObject(id,source,true,false);
}

static uint32_t spawnMember(uint32_t id, WorldPos pos) {
    WorldObject *o=creature(id);
    if (!o) return W_INVALID;
    retireSource(id);
    o->flags&=~WF_HIDDEN;
    o->pos=pos;
    worldEvent(id,WE_SPAWN,id);
    return id;
}

static void syncPuppets(uint32_t owner, bool active) {
    for (int p=0;p<PUP_COUNT;p++) {
        if (world.puppetOwner[p]!=owner) continue;
        uint32_t id=W_PUP+p;
        WorldObject *o=creature(id);
        if (!o) continue;
        if (!active) {
            if (world.puppets[p]==id) o->flags|=WF_HIDDEN;
            world.puppets[p]=0;
        } else if (world.puppets[p]!=id) {
            world.puppets[p]=id;
            spawnMember(id,world.objects[owner].pos);
        }
    }
}

static bool addParty(uint32_t id) {
    WorldObject *o=creature(id);
    if (!o || membersInParty(id) || world.partySize>=W_PARTY) return false;
    world.party[world.partySize++]=id;
    o->flags&=~WF_HIDDEN;
    syncPuppets(id,true);
    return true;
}

static bool removeParty(uint32_t id, bool sendHome) {
    int index=partyIndex(id);
    if (index<0 || id==world.members.player) return false;
    if (id==world.leader) {
        setLeader(world.members.player);
        index=partyIndex(id);
    }
    for (uint32_t i=(uint32_t)index+1;i<world.partySize;i++) world.party[i-1]=world.party[i];
    world.party[--world.partySize]=0;
    if (sendHome) world.objects[id].flags|=WF_HIDDEN;
    syncPuppets(id,false);
    return true;
}

bool membersJoin(int n) {
    if (!available(n) || world.partySize>=W_PARTY || membersInParty(W_NPC+n)) return false;
    uint32_t id=W_NPC+n;
    if (world.objects[id].flags&WF_HIDDEN) spawnMember(id,world.objects[world.leader].pos);
    return addParty(id);
}

bool membersLeave(int n) { return npcIndex(n) && removeParty(W_NPC+n,true); }

static bool joinObject(int n, uint32_t source) {
    if (!npcIndex(n) || !creature(source) || world.partySize>=W_PARTY) return false;
    uint32_t id=W_NPC+n;
    if (membersInParty(id)) return false;
    if (source!=id && source!=world.members.source[n] && !registerObject(id,source,false,true)) return false;
    if (!available(n)) return false;
    if (source!=id) world.objects[id].pos=world.objects[source].pos;
    retireSource(id);
    return addParty(id);
}

static bool switchPlayer(int n) {
    if (n!=-1 && !available(n)) return false;
    uint32_t id=n==-1 ? W_EXILE : (uint32_t)(W_NPC+n);
    uint32_t old=world.members.player;
    if (!creature(id)) return false;
    if (id==old) return setLeader(id);
    WorldPos pos=world.objects[old].pos;
    if (membersInParty(id)) removeParty(id,false);
    setLeader(old);
    syncPuppets(old,false);
    world.objects[old].flags|=WF_HIDDEN;
    world.members.player=world.party[0]=world.leader=id;
    if (id==W_EXILE) {
        world.objects[id].pos=pos;
        world.objects[id].flags&=~WF_HIDDEN;
    } else spawnMember(id,pos);
    syncPuppets(id,true);
    return true;
}

static void releaseMember(int n) {
    uint32_t id=W_NPC+n;
    // Do not leak an outgoing temporary character's equipment into a later
    // recruit who reuses this slot (3C-FD/Mira, B-4D4/Bao-Dur).
    uint32_t original=world.members.source[n];
    if (creature(original) && world.objects[original].npc==n) {
        moveItems(id,original);
        world.objects[original].npc=-1;
    } else {
        for (uint32_t i=W_FIRST;i<world.count;i++) {
            WorldObject *it=item(i);
            if (it && it->owner==id) it->flags|=WF_DESTROYED;
        }
    }
    world.members.source[n]=0;
    world.objects[id]=(WorldObject){0};
}

void membersTalkEnd(void) {
    for (int n=0;dismissed;++n) if (dismissed&(1u<<n)) {
        dismissed&=~(1u<<n);
        releaseMember(n);
    }
}

static bool removeAvailable(int n) {
    if (!available(n)) return false;
    uint32_t id=W_NPC+n;
    bool onStage=world.inDialog && !(world.objects[id].flags&WF_HIDDEN);
    if (id==world.members.player) switchPlayer(-1);
    removeParty(id,!onStage);
    for (int p=0;p<PUP_COUNT;p++) if (world.puppetOwner[p]==id) {
        syncPuppets(id,false);
        world.puppetOwner[p]=0;
    }
    world.available&=~(1u<<n);
    world.selectable&=~(1u<<n);
    if (onStage) dismissed|=1u<<n;
    else releaseMember(n);
    return true;
}

static void rebuildParty(void) {
    world.available=0;
    for (int n=0;n<NPC_COUNT;n++) {
        WorldObject *o=creature(W_NPC+n);
        if (o && !(dismissed&(1u<<n))) { o->npc=n; world.available|=1u<<n; }
    }
    world.selectable&=world.available;
    for (int p=0;p<PUP_COUNT;p++) {
        uint32_t owner=world.puppetOwner[p];
        if (owner) syncPuppets(owner,membersInParty(owner));
    }
    setLeader(world.leader);
}

static bool hasInventory(const WorldObject *o) {
    return o && (o->type==W_CREATURE || o->type==W_STORE ||
        ((o->type==W_ITEM || o->type==W_PLACEABLE) && (o->flags&WF_INVENTORY)));
}

static bool owned(const WorldObject *it, uint32_t owner) {
    return it->owner==owner || (it->slot<0 && membersInParty(owner) && membersInParty(it->owner));
}

static uint32_t nextItem(uint32_t owner, bool first) {
    if (!hasInventory(worldGet(owner))) return W_INVALID;
    uint32_t *cursor=&inventoryCursor[owner];
    if (first) *cursor=W_FIRST;
    while (*cursor && *cursor<world.count) {
        uint32_t id=(*cursor)++;
        WorldObject *it=item(id);
        if (it && owned(it,owner)) return id;
    }
    *cursor=0;
    return W_INVALID;
}

static uint32_t itemByTag(uint32_t owner, const char *tag) {
    if (!hasInventory(worldGet(owner)) || !tag || !*tag) return W_INVALID;
    for (uint32_t i=W_FIRST;i<world.count;i++) {
        WorldObject *it=item(i);
        if (it && owned(it,owner) && !strcasecmp(tag,it->tag)) return i;
    }
    return W_INVALID;
}

uint32_t membersSlot(uint32_t owner, int slot) {
    if (!creature(owner) || (unsigned)slot>ALT_LEFT) return W_INVALID;
    for (uint32_t i=W_FIRST;i<world.count;i++) {
        WorldObject *it=item(i);
        if (it && it->owner==owner && it->slot==slot) return i;
    }
    return W_INVALID;
}

static bool active(const WorldObject *it, uint32_t owner) {
    return it && it->owner==owner && it->slot>=0 && it->slot<ALT_RIGHT;
}

bool membersFeat(uint32_t id, int feat) {
    WorldObject *o=creature(id);
    if (!o || (unsigned)feat>=FEAT_COUNT) return false;
    if (bit(o->feats,feat)) return true;
    for (uint32_t i=W_FIRST;i<world.count;i++) {
        WorldObject *it=item(i);
        if (active(it,id) && bit(it->feats,feat)) return true;
    }
    return false;
}

int membersAbility(uint32_t id, int stat) {
    WorldObject *o=creature(id);
    if (!o || (unsigned)stat>=6) return 0;
    int score=o->stats[stat]+effectsModifier(id,FX_ABILITY,stat,W_INVALID);
    for (uint32_t i=W_FIRST;i<world.count;i++) {
        WorldObject *it=item(i);
        if (active(it,id)) score+=it->member.stats[stat];
    }
    return clamp(score,1,INT16_MAX);
}

static int abilityMod(uint32_t id, int stat) {
    int score=membersAbility(id,stat);
    return score ? modifier(score) : 0;
}

int membersSkill(uint32_t id, int skill) {
    WorldObject *o=creature(id);
    if (!o || (unsigned)skill>=8) return -1;
    int rank=o->skills[skill];
    if (!rank && !rules.untrained[skill]) return 0;
    int ability=rules.ability[skill];
    rank+=effectsModifier(id,FX_SKILL,skill,W_INVALID);
    int score=o->stats[ability]+effectsModifier(id,FX_ABILITY,ability,W_INVALID);
    bool empathy=skill==3 || skill==4 || skill==7;
    bool caution=skill==1 || skill==2;
    int basic=empathy ? 10 : caution ? 7 : 12;
    int improved=empathy ? 121 : caution ? 117 : 119;
    uint32_t feats=o->feats[basic/32], advanced=o->feats[improved/32];
    for (uint32_t i=W_FIRST;i<world.count;i++) {
        WorldObject *it=item(i);
        if (!active(it,id)) continue;
        rank+=it->member.skills[skill];
        score+=it->member.stats[ability];
        feats|=it->feats[basic/32];
        advanced|=it->feats[improved/32];
    }
    if (o->skills[skill] || empathy)
        rank+=bit(&advanced,(improved+1)%32) ? 3 : bit(&advanced,improved%32) ? 2 : bit(&feats,basic%32);
    return rank+modifier(clamp(score,1,INT16_MAX));
}

static int32_t *wallet(uint32_t id) {
    WorldObject *o=creature(id);
    if (!o) return NULL;
    return membersInParty(id) ? &world.credits : &o->member.gold;
}

static void giveGold(uint32_t id, int amount) {
    int32_t *gold=wallet(id);
    if (gold && amount>0) *gold=clamp((int64_t)*gold+amount,0,INT_MAX);
}

static void inventoryEvents(uint32_t id, uint32_t from, uint32_t to) {
    InventoryEvent previous=event;
    uint32_t last=world.lastItem;
    event=(InventoryEvent){id,from,to,1};
    world.lastItem=id;
    if (from && worldGet(from)) {
        worldEvent(from,WE_DISTURB,to ? to : W_INVALID);
        if (membersInParty(from) && !membersInParty(to)) worldEvent(W_MODULE,WE_LOSE,from);
    }
    event.kind=0;
    if (to && worldGet(to)) {
        // A container's heartbeat populating its own loot is not a visitor
        // disturbing it. Theft and quest hooks run on actual transfers.
        if (from || world.objects[to].type!=W_PLACEABLE)
            worldEvent(to,WE_DISTURB,from ? from : W_INVALID);
        if (membersInParty(to) && !membersInParty(from)) worldEvent(W_MODULE,WE_ACQUIRE,to);
    }
    world.lastItem=last;
    event=previous;
}

void membersConsume(uint32_t id,unsigned count) {
    WorldObject *it=item(id);
    if (!it || !count) return;
    if (it->stack<=count) worldDestroy(id);
    else {
        it->stack-=count;
        inventoryEvents(id,it->owner,0);
    }
}

void membersLose(uint32_t id) {
    WorldObject *it=item(id);
    if (!it || !it->owner) return;
    uint32_t from=it->owner;
    it->owner=0;
    it->slot=-1;
    inventoryEvents(id,from,0);
}

static uint32_t putItem(uint32_t id, uint32_t from, uint32_t to) {
    WorldObject *it=item(id);
    it->owner=to;
    it->slot=-1;
    it->member.flags&=~MF_INFINITE;
    if (!to) {
        if (worldGet(from)) it->pos=world.objects[from].pos;
        it->flags&=~WF_HIDDEN;
    } else if (it->baseItem==CREDITS && creature(to)) {
        giveGold(to,it->stack);
        inventoryEvents(id,from,to);
        it->flags|=WF_DESTROYED;
        return id;
    } else if (!it->member.slots && it->member.maxStack>1 && !(it->flags&WF_INVENTORY)) {
        // Keep unique equipped/upgradeable objects separate. Consumables with
        // equal templates form the stack used by GetItemPossessedBy scripts.
        for (uint32_t i=W_FIRST;i<world.count;i++) {
            WorldObject *other=item(i);
            if (!other || i==id || other->slot>=0 || !owned(other,to) ||
                (other->member.flags&MF_INFINITE) || other->stack+it->stack>it->member.maxStack ||
                strcasecmp(it->ref,other->ref) || strcasecmp(it->tag,other->tag)) continue;
            other->stack+=it->stack;
            it->flags|=WF_DESTROYED;
            id=i;
            break;
        }
    }
    inventoryEvents(id,from,to);
    return id;
}

static void unequip(uint32_t owner, int slot);

bool membersTransfer(uint32_t id, uint32_t owner) {
    WorldObject *it=item(id);
    if (!it || id==owner || (owner && !hasInventory(worldGet(owner)))) return false;
    for (WorldObject *parent=item(owner);parent;parent=item(parent->owner))
        if (parent->owner==id) return false;
    if (it->owner!=owner) putItem(id,it->owner,owner);
    else if (it->slot>=0) unequip(owner,it->slot);
    return true;
}

static uint32_t createItem(const char *ref, uint32_t owner, int stack, bool quiet) {
    WorldObject *o=worldGet(owner);
    if (!hasInventory(o) || !ref || !*ref || stack<1) return W_INVALID;
    if (membersInParty(owner)) owner=world.members.player;
    uint32_t id=worldSpawn(ref,W_ITEM,o->pos,owner,1);
    WorldObject *it=item(id);
    if (!it) return W_INVALID;
    if (stack!=1) it->stack=clamp(stack,1,it->member.maxStack ? it->member.maxStack : UINT16_MAX);
    if (!quiet && membersInParty(owner) && *it->name) worldMessage(it->name);
    return putItem(id,0,owner);
}

static bool equippable(uint32_t owner, WorldObject *it, int slot) {
    WorldObject *o=creature(owner);
    if (!o || !it || !owned(it,owner) || (unsigned)slot>ALT_LEFT) return false;
    int flags=it->member.flags;
    if ((flags&MF_BLOCKED) || ((flags&MF_HUMAN) && o->race!=6) || ((flags&MF_DROID) && o->race!=5)) return false;
    int baseSlot=slot>=ALT_RIGHT ? slot-ALT_RIGHT+RIGHT : slot;
    if (!(it->member.slots&(1u<<baseSlot))) return false;
    if (it->member.reqFeat>=0 && !membersFeat(owner,it->member.reqFeat)) return false;
    if (baseSlot==LEFT) {
        WorldObject *main=item(membersSlot(owner,slot-1));
        if ((flags&MF_TWO_HANDED) || (main && ((main->member.flags&MF_TWO_HANDED) ||
            ((flags^main->member.flags)&MF_RANGED)))) return false;
    }
    return true;
}

static void unequip(uint32_t owner, int slot) {
    WorldObject *it=item(membersSlot(owner,slot));
    if (it) { it->slot=-1; if (membersInParty(owner)) it->owner=world.members.player; }
}

bool membersEquip(uint32_t owner, uint32_t id, int slot) {
    WorldObject *it=item(id);
    if (!equippable(owner,it,slot)) return false;
    if (it->stack>1) {
        uint32_t rest=worldSpawn(it->ref,W_ITEM,it->pos,it->owner,1);
        if (!item(rest)) return false;
        world.objects[rest]=*it;
        world.objects[rest].stack--;
        world.objects[rest].slot=-1;
        it->stack=1;
    }
    unequip(owner,slot);
    if (slot==RIGHT || slot==ALT_RIGHT) {
        WorldObject *off=item(membersSlot(owner,slot+1));
        if (off && ((it->member.flags&MF_TWO_HANDED) || ((it->member.flags^off->member.flags)&MF_RANGED)))
            unequip(owner,slot+1);
    }
    it->owner=owner;
    it->slot=slot;
    world.members.lastEquipped=id;
    return true;
}

static void bestEquipment(uint32_t owner, int slot, bool ranged) {
    int best=0;
    uint32_t choice=W_INVALID;
    for (uint32_t i=W_FIRST;i<world.count;i++) {
        WorldObject *it=item(i);
        if (!it || (it->slot>=0 && it->slot!=slot)) continue;
        int score=slot==SLOT_BODY ? it->member.ac : it->member.damage;
        if (score<=0) continue;
        if (slot!=SLOT_BODY && !!(it->member.flags&MF_RANGED)==ranged) score+=INT16_MAX;
        if (score>best && equippable(owner,it,slot)) { best=score; choice=i; }
    }
    if (choice!=W_INVALID) membersEquip(owner,choice,slot);
}

int membersPrice(uint32_t store, uint32_t id, bool buying, int bonus) {
    WorldObject *shop=typed(store,W_STORE), *it=item(id);
    if (!shop || !it || !(shop->member.flags&(buying ? MF_SELLS : MF_BUYS))) return -1;
    if (buying ? it->owner!=store : (!membersInParty(it->owner) || it->slot>=0 || (it->flags&WF_PLOT))) return -1;
    int64_t rate=(buying ? shop->member.markup : shop->member.markdown)+(int64_t)bonus;
    if (rate<0) rate=0;
    return clamp(rate*it->cost/100,0,INT_MAX);
}

bool membersTrade(uint32_t store, uint32_t id, bool buying, int bonus, int quantity) {
    int unit=membersPrice(store,id,buying,bonus);
    if (unit<0 || quantity<1) return false;
    WorldObject *it=item(id);
    bool unlimited=buying && (it->slot==-2 || (it->member.flags&MF_INFINITE));
    if ((!unlimited && (uint32_t)quantity>it->stack) || (it->member.maxStack && quantity>it->member.maxStack)) return false;
    int64_t total=(int64_t)unit*quantity;
    if (total>(buying ? world.credits : INT_MAX-world.credits)) return false;
    uint32_t from=it->owner, to=buying ? world.members.player : store;
    if (!hasInventory(worldGet(to))) return false;
    if (unlimited || (uint32_t)quantity<it->stack) {
        id=worldSpawn(it->ref,W_ITEM,it->pos,from,1);
        if (!item(id)) return false;
        world.objects[id]=*it;
        world.objects[id].stack=quantity;
        if (!unlimited) it->stack-=quantity;
    }
    world.credits+=(int)(buying ? -total : total);
    putItem(id,from,to);
    return true;
}

static void addXP(WorldObject *o, int64_t amount) {
    if (o) o->xp=clamp(o->xp+amount,0,INT_MAX);
}

void membersXP(int xp) {
    int bonus=rules.share[13]+((int)world.partySize-1)*rules.share[14];
    WorldObject *kreia=creature(W_NPC+6);
    if (kreia && membersInParty(W_NPC+6) && bit(kreia->feats,202))
        bonus+=kreia->level>=13 ? 7 : kreia->level>=7 ? 5 : 3;
    int64_t award=(int64_t)xp*bonus/100;
    addXP(creature(world.members.player),award);
    for (int n=0;n<NPC_COUNT;n++) {
        uint32_t id=W_NPC+n;
        if (available(n) && id!=world.members.player)
            addXP(creature(id),membersInParty(id) ? award : award*rules.share[n]/100);
    }
}

int membersNextXP(uint32_t id) {
    WorldObject *o=creature(id);
    return o && (unsigned)o->level<LEVEL_CAP ? rules.xp[o->level] : -1;
}

static int forceLevels(const WorldObject *o) {
    int levels=0;
    for (int j=0;j<3;j++) if ((unsigned)o->classes[j]<CLASS_COUNT && rules.classes[o->classes[j]].forceDie)
        levels+=o->levels[j];
    return levels;
}

static void adjustPool(WorldObject *o, bool force, int64_t delta) {
    int32_t *max=force ? &o->maxFP : &o->maxHP, *current=force ? &o->fp : &o->hp;
    int prior=*max;
    *max=clamp(prior+delta,force ? 0 : 1,INT_MAX);
    if (force || *current>0) *current=clamp((int64_t)*current+*max-prior,force ? 0 : 1,*max);
}

static int toughness(const WorldObject *o) {
    return bit(o->feats,84)+bit(o->feats,124)+(bit(o->feats,225) ? 4 : bit(o->feats,224) ? 3 : bit(o->feats,95) ? 2 : 0);
}

static void grantFeat(WorldObject *o, int feat) {
    if (bit(o->feats,feat)) return;
    int before=toughness(o);
    o->feats[feat/32]|=1u<<(feat%32);
    if (feat==116) adjustPool(o,true,40);
    int delta=toughness(o)-before;
    if (delta) adjustPool(o,false,delta*o->level);
}

void membersGrantFeat(uint32_t id, int feat) {
    WorldObject *o=creature(id);
    if (o && (unsigned)feat<FEAT_COUNT) grantFeat(o,feat);
}

static void advanceClass(uint32_t id, int index, int type) {
    WorldObject *o=creature(id);
    const ClassRule *c=&rules.classes[type];
    int prior=o->levels[index];
    if (o->level>=LEVEL_CAP || (unsigned)prior>=LEVEL_CAP) return;
    o->classes[index]=type;
    o->levels[index]++;
    o->level++;
    if (id==W_EXILE) worldSetNumber("G_PC_LEVEL",o->level);
    for (int s=0;s<3;s++) o->saves[s]+=c->saves[prior][s]-(prior ? c->saves[prior-1][s] : 0);
    adjustPool(o,false,clamp(c->hitDie+modifier(o->stats[2])+toughness(o),1,INT_MAX));
    if (c->forceDie) adjustPool(o,true,clamp(c->forceDie+modifier(o->stats[4])+modifier(o->stats[5]),1,INT_MAX));
    for (int f=0;f<FEAT_COUNT;f++) if (c->grant[f]==prior+1) grantFeat(o,f);
    uint32_t previous=world.members.levelling;
    world.members.levelling=id;
    worldEvent(W_MODULE,WE_LEVEL,id);
    world.members.levelling=previous;
}

bool membersLevelUp(uint32_t id) {
    WorldObject *o=creature(id);
    int xp=membersNextXP(id);
    if (xp<0 || o->xp<xp) return false;
    for (int j=2;j>=0;j--) if (o->levels[j]>0 && (unsigned)o->classes[j]<CLASS_COUNT) {
        advanceClass(id,j,o->classes[j]);
        return true;
    }
    return false;
}

static void multiClass(uint32_t id, int type) {
    WorldObject *o=creature(id);
    if (!o || (unsigned)type>=CLASS_COUNT) return;
    for (int j=0;j<3;j++) {
        if (!o->levels[j]) { advanceClass(id,j,type); return; }
        if (o->classes[j]==type) return;
    }
}

static void influenceAlignment(int n) {
    WorldObject *o=creature(W_NPC+n), *pc=creature(W_EXILE);
    if (!o || !pc || world.influence[n]<0 || n==6) return;
    int signedWeight=2*world.influence[n]-100;
    int target=signedWeight>=0 ? pc->alignment : 100-pc->alignment;
    int weight=signedWeight>=0 ? signedWeight : -signedWeight;
    o->alignment=(world.members.nativeAlignment[n]*(100-weight)+target*weight)/100;
}

static void shiftAlignment(uint32_t id, int64_t shift, bool companions) {
    WorldObject *o=creature(id);
    if (!o) return;
    int before=o->alignment;
    o->alignment=clamp(before+shift,0,100);
    if (id==W_EXILE && o->alignment!=before) {
        const char *total=o->alignment>before ? "G_PC_Light_Total" : "G_PC_Dark_Total";
        worldSetNumber(total,worldNumber(total)+abs(o->alignment-before));
        worldSetNumber("G_PC_Align_Val",o->alignment);
    }
    if (id==W_EXILE && companions) {
        for (int n=0;n<NPC_COUNT;n++) if (available(n)) influenceAlignment(n);
    } else if (id>=W_NPC && id<W_PUP) world.members.nativeAlignment[id-W_NPC]=o->alignment;
}

void membersAlignment(int shift) { shiftAlignment(W_EXILE,shift,true); }

static int countBase(int base) {
    int count=0;
    for (uint32_t i=W_FIRST;i<world.count;i++) {
        WorldObject *it=item(i);
        if (it && it->baseItem==(unsigned)base && membersInParty(it->owner)) count=clamp((int64_t)count+it->stack,0,INT_MAX);
    }
    return count;
}

static uint32_t nextPC(bool first) {
    if (first) { pcCursor=0; return world.members.player; }
    while (pcCursor<world.partySize) {
        uint32_t id=world.party[pcCursor++];
        if (id!=world.members.player) return id;
    }
    return W_INVALID;
}

// A recruited actor can stay on the ship until first joining the active
// party. Its registered copy owns the portable stats, not the area snapshot.
static WorldObject *registeredCopy(uint32_t source) {
    WorldObject *o=creature(source);
    if (!o || source<W_FIRST || !npcIndex(o->npc) || world.members.source[o->npc]!=source) return NULL;
    return creature(W_NPC+o->npc);
}
static void adjustAttribute(WorldObject *o,int n,int amount) {
    if (!o || (unsigned)n>=6) return;
    int old=modifier(o->stats[n]);
    o->stats[n]=clamp((int64_t)o->stats[n]+amount,1,INT16_MAX);
    int delta=modifier(o->stats[n])-old;
    if (n==2) adjustPool(o,false,delta*o->level);
    else if (n>=4) adjustPool(o,true,delta*forceLevels(o));
}

// The VM passes arguments in declaration order. Earlier shipped scripts omit
// some trailing optional arguments, notably AdjustAlignment's fourth boolean.
bool membersAction(uint32_t self, uint16_t id, const NcsValue *a, uint8_t argc, NcsValue *out) {
    #define INT(v) do { out->type='i'; out->i=(v); return true; } while (0)
    #define OBJ(v) do { out->type='o'; out->o=(v); return true; } while (0)
    #define O(k) ((k)<argc ? a[k].o : self)
    #define I(k) ((k)<argc ? a[k].i : 0)
    WorldObject *o, *it;
    int n;
    switch (id) {
    case 11: INT(switchPlayer(I(0)));
    case 13: n=I(0); INT(n==-1 ? setLeader(world.members.player) : npcIndex(n) && setLeader(W_NPC+n));
    case 29: it=item(O(0)); OBJ(it && it->owner ? it->owner : W_INVALID);
    case 30: OBJ(itemByTag(O(0),a[1].s));
    case 31: OBJ(createItem(a[0].s,O(1),argc>2 ? I(2) : 1,I(3)));
    case 32: membersEquip(self,O(0),I(1)); break;
    case 33: it=item(O(0)); if (it && it->owner==self && it->slot>=0) unequip(self,it->slot); break;
    case 34: it=item(O(0)); if (it && !it->owner) membersTransfer(O(0),self); break;
    case 35: it=item(O(0)); if (it && owned(it,self)) membersTransfer(O(0),0); break;
    case 49: case 50: o=worldGet(O(0)); INT(!o ? 0 : id==49 ? o->hp : o->maxHP);
    case 52: OBJ(item(world.members.lastEquipped) ? world.members.lastEquipped : W_INVALID);
    case 55: case 56: o=creature(O(0)); INT(!o ? 0 : id==55 ? o->fp : o->maxFP);
    case 107: o=creature(O(0)); INT(o ? o->race : 8);
    case 125: o=creature(O(0)); INT(o ? o->alignment : -1);
    case 126: INT(world.partySize);
    case 127: o=creature(O(0)); INT(!o ? -1 : o->alignment>=60 ? 2 : o->alignment<=40 ? 3 : 1);
    case 135: it=item(O(0)); if (it && owned(it,self)) membersTransfer(O(0),O(1)); break;
    case 136: it=item(O(0)); if (it && owned(it,O(1))) membersTransfer(O(0),self); break;
    case 138: case 475: it=item(O(0)); INT(it ? it->stack : 0);
    case 139: INT(membersAbility(O(0),I(1)));
    case 150: it=item(O(0)); if (it) it->stack=clamp(I(1),1,it->member.maxStack ? it->member.maxStack : UINT16_MAX); break;
    case 155: OBJ(membersSlot(O(1),I(0)));
    case 166: o=creature(O(0)); INT(o ? o->level : 0);
    case 201:
        o=creature(O(0));
        if (o) {
            int64_t shift=I(2);
            if (I(1)==3) shift=-shift;
            else if (I(1)==1) shift=clamp(50-o->alignment,-clamp(shift,0,100),clamp(shift,0,100));
            else if (I(1)!=2) break;
            shiftAlignment(O(0),shift,!I(3));
        }
        break;
    case 217: INT(membersInParty(O(0)));
    case 266: case 333:
        it=item(O(0)); n=id==266 ? MF_BLOCKED : MF_IDENTIFIED;
        if (it) it->member.flags=I(1) ? it->member.flags|n : it->member.flags&~n;
        break;
    case 271: membersTransfer(O(0),O(1)); break;
    case 282: OBJ(event.to ? event.item : W_INVALID);
    case 283: OBJ(event.to && event.from ? event.from : W_INVALID);
    case 285: INT(membersFeat(O(1),I(0)));
    case 286: // GetHasSkill checks usability, not ranks purchased at level-up.
        o=creature(O(1)); n=I(0);
        if (!o || (unsigned)n>=8) INT(0);
        // skills.2da excludes droids from Stealth, Persuade and Treat Injury.
        if (o->race==5 && (n==2 || n==4 || n==7)) INT(0);
        INT(rules.untrained[n] || o->skills[n]>0);
    case 292: OBJ(event.from ? event.item : W_INVALID);
    case 293: OBJ(event.from ? event.from : W_INVALID);
    case 311: it=item(O(0)); INT(it ? it->cost : 0);
    case 312: o=creature(O(0)); INT(o && (unsigned)o->race<32 && (rules.playable&(1u<<o->race)));
    case 315: INT(membersSkill(O(1),I(0)));
    case 322: giveGold(O(0),I(1)); break;
    case 331: INT(abilityMod(O(1),I(0)));
    case 332: it=item(O(0)); INT(it && (it->member.flags&MF_IDENTIFIED));
    case 339: case 340: OBJ(nextItem(O(0),id==339));
    case 341: case 342:
        o=creature(O(1)); n=I(0);
        if (!o || n<1 || n>3 || !o->levels[n-1]) INT(id==341 ? 255 : 0);
        INT(id==341 ? o->classes[n-1] : o->levels[n-1]);
    case 343:
        o=creature(O(1));
        if (o) for (int j=0;j<3;j++) if (o->classes[j]==I(0)) INT(o->levels[j]);
        INT(0);
    case 352: INT(event.kind);
    case 353: OBJ(event.item ? event.item : W_INVALID);
    case 358: o=creature(O(0)); INT(o ? o->gender : 4);
    case 377: case 783: case 784:
        o=creature(O(1)); n=I(0);
        if (!o || (unsigned)n>=FEAT_COUNT) INT(0);
        if (id==783) INT(bit(o->feats,n));
        INT(bit(o->spells,n) && (id==784 || o->fp>=worldSpellCost(O(1),n)));
    case 389: multiClass(O(1),I(0)); break;
    case 393:
        if (O(0)==world.members.player) membersXP(I(1));
        else addXP(creature(O(0)),I(1));
        break;
    case 394: o=creature(O(0)); if (o) o->xp=clamp(I(1),0,INT_MAX); break;
    case 395: o=creature(O(0)); INT(o ? o->xp : 0);
    case 397: it=item(O(0)); INT(it ? it->baseItem : 256);
    case 398: it=item(O(0)); INT(it && (unsigned)I(1)<128 && bit(it->member.properties,I(1)));
    case 399: case 400: bestEquipment(self,id==399 && I(1) ? LEFT : RIGHT,id==400); break;
    case 401: it=item(O(0)); INT(it ? it->member.ac : 0);
    case 404: bestEquipment(self,SLOT_BODY,false); break;
    case 418: { int32_t *gold=wallet(O(0)); INT(gold ? *gold : 0); }
    case 444: {
        int32_t *gold=wallet(O(1));
        if (gold && I(0)>0) {
            n=clamp(I(0),0,*gold);
            *gold-=n;
            if (!I(2)) giveGold(self,n);
        }
        break;
    }
    case 462: INT(world.solo);
    case 464: INT(world.members.stealthMax);
    case 468: world.members.stealthMax=clamp(I(0),0,INT_MAX); break;
    case 474: INT(world.members.stealthXP);
    case 478: world.members.stealthXP=clamp(I(0),0,world.members.stealthMax); break;
    case 479: o=creature(O(0)); INT(o ? o->size : 0);
    case 480:
        if (world.members.stealthEnabled && creature(O(0))) {
            if (O(0)==world.members.player) membersXP(world.members.stealthXP);
            else addXP(creature(O(0)),world.members.stealthXP);
            world.members.stealthXP=clamp((int64_t)world.members.stealthXP-world.members.stealthDecrement,0,world.members.stealthMax);
        }
        break;
    case 481: INT(world.members.stealthEnabled);
    case 482: world.members.stealthEnabled=!!I(0); break;
    case 491: case 492: case 493:
        o=typed(O(0),W_CREATURE|W_PLACEABLE|W_DOOR);
        INT(o ? o->saves[id==491 ? 0 : id==492 ? 2 : 1] : 0);
    case 494: o=creature(O(0)); out->type='f'; out->f=o ? o->member.challenge : 0.0f; return true;
    case 497: case 798: o=creature(O(0)); INT(o ? o->subrace : 0);
    case 498: INT(world.members.stealthDecrement);
    case 499: world.members.stealthDecrement=clamp(I(0),0,INT_MAX); break;
    case 511: it=item(O(0)); INT(it && (it->member.flags&MF_RANGED));
    case 542: OBJ(world.members.levelling);
    case 548: case 549: OBJ(nextPC(id==548));
    case 570: INT(hasInventory(worldGet(O(0))));
    case 572: if (membersInParty(O(1))) addParty(O(0)); break;
    case 573: removeParty(O(0),false); break;
    case 574: INT(joinObject(I(0),O(1)));
    case 575: INT(npcIndex(I(0)) && removeParty(W_NPC+I(0),false));
    case 576: INT(membersInParty(O(0)));
    case 577: OBJ((unsigned)I(0)<world.partySize ? world.party[I(0)] : W_INVALID);
    case 694: INT(npcIndex(I(0)) && registerObject(W_NPC+I(0),O(1),false,false));
    case 695: INT(removeAvailable(I(0)));
    case 696: INT(available(I(0)));
    case 697: INT(npcIndex(I(0)) && registerTemplate(W_NPC+I(0),a[1].s));
    case 698: OBJ(available(I(0)) ? spawnMember(W_NPC+I(0),worldPosition(O(1))) : W_INVALID);
    case 699: INT(npcIndex(I(0)) && membersInParty(W_NPC+I(0)));
    case 704: INT(world.members.partyAI);
    case 705: o=creature(O(0)); INT(o ? o->ai : 0);
    case 706: world.members.partyAI=I(0); break;
    case 707: o=creature(O(0)); if (o) o->ai=I(1); break;
    case 708:
        if (npcIndex(I(0))) {
            if (I(1)) world.selectable|=1u<<I(0);
            else world.selectable&=~(1u<<I(0));
        }
        break;
    case 709:
        if (!available(I(0))) INT(-1);
        if (membersInParty(W_NPC+I(0))) INT(1);
        INT(world.selectable&(1u<<I(0)) ? 0 : -1);
    case 714: membersXP(clamp((int64_t)worldPlotXP(a[0].s)*I(1)/100,0,INT_MAX)); break;
    case 715: o=worldGet(O(0)); INT(o && (o->flags&WF_MIN_HP));
    case 716:
        o=worldGet(O(0));
        if (o) o->flags=I(1) ? o->flags|WF_MIN_HP : o->flags&~WF_MIN_HP;
        break;
    case 734:
        if (available(I(0))) {
            uint32_t source=world.members.source[I(0)];
            if (creature(source) && world.objects[source].npc==I(0)) {
                world.objects[W_NPC+I(0)]=world.objects[source];
                world.objects[W_NPC+I(0)].flags|=WF_HIDDEN;
                worldCopyLocals(source,W_NPC+I(0));
                moveItems(source,W_NPC+I(0));
            }
        }
        break;
    case 747:
        for (uint32_t i=W_FIRST;i<world.count;i++) {
            it=item(i);
            if (it && (!strcasecmp(it->tag,a[0].s) || !strcasecmp(it->ref,a[0].s))) {
                double price=(double)it->cost*a[1].f;
                it->cost=price>INT_MAX ? INT_MAX : price>0 ? (uint32_t)price : 0;
            }
        }
        break;
    case 750: o=creature(O(0)); if (o) shiftAlignment(O(0),(int64_t)I(1)-o->alignment,false); break;
    case 753: world.solo=!!I(0); break;
    case 758:
        o=worldGet(O(0));
        if (o) { o->maxHP=clamp(I(1),1,INT_MAX); if (o->hp>o->maxHP) o->hp=o->maxHP; }
        break;
    case 766: OBJ(worldSpawn(a[0].s,W_ITEM,worldPosition(O(1)),0,1));
    case 767: case 873: case 874:
        n=I(0);
        if (id==874 ? pupIndex(n) : npcIndex(n)) {
            uint32_t target=(id==874 ? W_PUP : W_NPC)+n;
            if (O(1)!=target && registerObject(target,O(1),false,true) && id==767) {
                retireSource(target);
                world.objects[target].flags&=~WF_HIDDEN;
            }
        }
        break;
    case 771: case 772: INT(countBase(COMPONENTS));
    case 774: case 775: INT(countBase(CHEMICALS));
    case 786: membersGrantFeat(O(1),I(0)); break;
    case 787:
        o=creature(O(1)); n=I(0);
        if (o && (unsigned)n<FEAT_COUNT) o->spells[n/32]|=1u<<(n%32);
        break;
    case 795: INT(available(I(0)) ? world.influence[I(0)] : 0);
    case 796: case 797:
        n=I(0);
        if (available(n) && world.influence[n]>=0) {
            world.influence[n]=clamp((id==796 ? 0 : (int64_t)world.influence[n])+I(1),0,100);
            influenceAlignment(n);
        }
        break;
    case 801: case 802:
        o=creature(O(0));
        if (o) {
            int previous=o->member.bonusFP;
            o->member.bonusFP=clamp((id==801 ? 0 : (int64_t)previous)+I(1),0,INT_MAX);
            adjustPool(o,true,(int64_t)o->member.bonusFP-previous);
        }
        break;
    case 803: o=creature(O(0)); out->i=o ? o->member.bonusFP : 0; break; // declared void by TSL
    case 828: case 829: case 830:
        o=creature(O(0)); n=id==828 ? 1 : id==829 ? 0 : 2;
        if (o) o->saves[n]=clamp((int64_t)o->saves[n]+I(1),INT16_MIN,INT16_MAX);
        o=registeredCopy(O(0));
        if (o) o->saves[n]=clamp((int64_t)o->saves[n]+I(1),INT16_MIN,INT16_MAX);
        break;
    case 833:
        adjustAttribute(creature(O(0)),I(1),I(2));
        adjustAttribute(registeredCopy(O(0)),I(1),I(2));
        break;
    case 836: INT(pupIndex(I(0)) && registerTemplate(W_PUP+I(0),a[1].s));
    case 837: INT(pupIndex(I(0)) && registerObject(W_PUP+I(0),O(1),false,false));
    case 838:
        n=I(0);
        if (!pupIndex(n) || !creature(W_PUP+n) || !available(I(1))) INT(0);
        world.puppetOwner[n]=W_NPC+I(1);
        syncPuppets(world.puppetOwner[n],membersInParty(world.puppetOwner[n]));
        INT(1);
    case 839:
        n=I(0);
        if (!pupIndex(n)) OBJ(W_INVALID);
        // SpawnAvailablePUP stages the actor independently. AddPartyPuppet
        // is the separate operation that attaches it to its owner in play.
        world.puppets[n]=0;
        OBJ(spawnMember(W_PUP+n,worldPosition(O(1))));
    case 840:
        n=I(0);
        if (!pupIndex(n) || O(1)!=(uint32_t)(W_PUP+n) || !creature(O(1)) || !membersInParty(world.puppetOwner[n])) INT(0);
        world.puppets[n]=O(1);
        world.objects[O(1)].flags&=~WF_HIDDEN;
        INT(1);
    case 841: case 842:
        if (O(0)>=W_PUP && O(0)<W_FIRST && world.puppets[O(0)-W_PUP]==O(0)) {
            if (id==842) INT(1);
            uint32_t owner=world.puppetOwner[O(0)-W_PUP];
            OBJ(membersInParty(owner) ? owner : W_INVALID);
        }
        if (id==842) INT(0);
        OBJ(W_INVALID);
    case 844: INT(O(0)==world.leader && !world.loading);
    case 845: OBJ(world.leader ? world.leader : W_INVALID);
    case 846: INT(membersLeave(I(0)));
    case 853:
        for (uint32_t i=W_FIRST;i<world.count;i++) {
            it=item(i);
            if (!it || it->owner!=self) continue;
            if (it->slot==RIGHT || it->slot==LEFT) it->slot+=ALT_RIGHT-RIGHT;
            else if (it->slot==ALT_RIGHT || it->slot==ALT_LEFT) it->slot-=ALT_RIGHT-RIGHT;
        }
        break;
    case 869:
        o=creature(O(0)); n=I(1);
        if (o && (unsigned)n<8) o->skills[n]=clamp((int64_t)o->skills[n]+I(2),0,INT16_MAX);
        o=registeredCopy(O(0));
        if (o && (unsigned)n<8) o->skills[n]=clamp((int64_t)o->skills[n]+I(2),0,INT16_MAX);
        break;
    case 870: o=creature(O(1)); n=I(0); INT(o && (unsigned)n<8 ? o->skills[n] : -1);
    case 875: INT(O(0)==W_EXILE);
    case 876: rebuildParty(); break;
    default: return false;
    }
    out->type='x';
    return true;
    #undef O
    #undef I
    #undef INT
    #undef OBJ
}
