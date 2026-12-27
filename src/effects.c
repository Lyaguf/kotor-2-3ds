#include "effects.h"
#include "members.h"
#include "plot.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

// The engine's effect type and the constructor ACTION are not interchangeable:
// several cutscene variants share a type but ignore the ordinary immunities.
static const uint16_t types[] = {
    [51]=74, [78]=78+1000, [79]=79+1000, [80]=38, [81]=1, [82]=14,
    [115]=46, [117]=50, [118]=40, [119]=7, [120]=42, [130]=11, [133]=133,
    [134]=134, [148]=27, [149]=73, [153]=77, [154]=30, [156]=156, [157]=24,
    [158]=25, [159]=159, [161]=29, [164]=3, [165]=48, [171]=20, [180]=75,
    [207]=21, [212]=52, [224]=224, [250]=31, [252]=78, [269]=134, [270]=36,
    [273]=15, [275]=44, [314]=9, [351]=54, [372]=372, [373]=373, [387]=387,
    [391]=29, [392]=134, [402]=75, [420]=75, [446]=39, [447]=41, [448]=43,
    [449]=45, [450]=47, [451]=49, [452]=51, [453]=55, [454]=53, [457]=56,
    [458]=72, [459]=60, [460]=59, [463]=62, [465]=64, [466]=65, [467]=66,
    [469]=469, [470]=470, [471]=25, [472]=68, [473]=69, [477]=71, [485]=485,
    [487]=487, [675]=675, [676]=676, [702]=76, [703]=703, [754]=25, [755]=27,
    [756]=29, [770]=770, [777]=777, [778]=67, [779]=779, [780]=780, [781]=781,
    [809]=79, [823]=823, [848]=80, [849]=849, [852]=81
};
#define COUNT(a) (sizeof(a)/sizeof((a)[0]))
static int minInt(int a,int b) { return a<b ? a:b; }
static int maxInt(int a,int b) { return a>b ? a:b; }
static int clamp(int x,int lo,int hi) { return minInt(maxInt(x,lo),hi); }
static int die(int sides) { return 1+(int)worldRandom((uint32_t)sides); }
static int bonus(int score) { return score/2-5; }

typedef struct {
    uint16_t category, formMask, castMS;
    int8_t level, userType;
    uint8_t cr, animation;
} Talent;
typedef struct { int16_t dc,seconds,period,penaltyTime,hp,fp,ability[6]; } Poison;
typedef struct { int16_t damage,vulnerability,resistance,amount,permanent,visual,variants[4][2]; } Shield;
typedef struct { float radius,width,length; char scripts[3][20]; } Area;
typedef struct {
    float hpTime,hpRest,hpCombat,conMod,skillMod,fpTime,fpRest,fpCombat,wisMod,roomMod;
} Regen;
static struct {
    Talent talents[3][384];
    EffectSpell spells[384];
    uint8_t forceAdjust[11][2];
    uint32_t count[3], poisonCount, shieldCount, areaCount;
    Poison poisons[64];
    Shield shields[128];
    Area areas[64];
    Regen regen;
    uint32_t immunity[COUNT(types)];
} rules;

static bool rows(FILE *f,void *data,size_t size,uint32_t capacity,uint32_t *count) {
    return fread(count,4,1,f)==1 && *count<=capacity && fread(data,size,*count,f)==*count;
}
#define READ_ROWS(f,table,n) rows(f,table,sizeof((table)[0]),COUNT(table),&(n))
bool effectsLoad(FILE *f) {
    char magic[4];
    if(fread(magic,1,4,f)!=4 || memcmp(magic,"FXT1",4)) return false;
    for(int i=0;i<3;i++) if(!READ_ROWS(f,rules.talents[i],rules.count[i])) return false;
    uint32_t n;
    if(fread(rules.spells,sizeof(EffectSpell),rules.count[0],f)!=rules.count[0] ||
       fread(rules.forceAdjust,sizeof(rules.forceAdjust),1,f)!=1 ||
       !READ_ROWS(f,rules.poisons,rules.poisonCount) || !READ_ROWS(f,rules.shields,rules.shieldCount) ||
       !READ_ROWS(f,rules.areas,rules.areaCount) || fread(&rules.regen,sizeof(Regen),1,f)!=1 ||
       !(rules.regen.hpTime>0 && rules.regen.fpTime>0) || fread(&n,4,1,f)!=1 || n>COUNT(types)) return false;
    for(unsigned i=0;i<rules.count[0];i++) if(rules.spells[i].side>2) return false;
    for(unsigned i=0;i<rules.poisonCount;i++) if(rules.poisons[i].period<=0) return false;
    memset(rules.immunity,0,sizeof(rules.immunity));
    while(n--) {
        uint32_t id,mask;
        if(fread(&id,4,1,f)!=1 || fread(&mask,4,1,f)!=1 || id>=COUNT(types)) return false;
        rules.immunity[id]=mask;
    }
    return true;
}

// A script value is an immutable description. Links form a DAG; applying the
// same description to multiple objects creates independent, grouped instances.
// Paged slots keep pointers stable across recursive damage/event/impact scripts.
enum { PAGE_SIZE=128, PAGES=512, LINK=199, TEMP=1, PERMANENT=2, MAX_DEPTH=96 };
typedef struct {
    uint16_t action;
    int16_t spell,feat,icon;
    uint32_t creator;
    int32_t p[4];
    float interval;
    uint8_t subtype,alignment,trap,depth;
    int16_t race;
} Description;
typedef struct {
    Description d;
    uint32_t handle, target, next, group;
    float remaining, elapsed;
    int32_t balance, previous;
    uint8_t duration,marked;
    WorldPos pos;
    char scripts[3][20];
} Effect;
typedef struct {
    uint32_t head,cursor,target,heal;
    int16_t lastSpell,lastFeat,form,success;
    float hpFraction,fpFraction;
    WorldPos location;
} Actor;
typedef struct {
    uint32_t caster,target,item;
    int spell,meta,cost,feat;
    WorldPos pos;
} Casting;
typedef struct AreaState {
    uint32_t handle, inside[W_LIMIT/32];
    struct AreaState *next;
} AreaState;
static Effect *pages[PAGES];
static AreaState *areas;
static Actor actors[W_LIMIT];
static Casting casting;
static bool keepStealth;
static struct {
    uint32_t size,freeHead,group,damageType,created,stops;
    bool noRegen;
} pool;

static Effect *slot(uint32_t index) { return &pages[index/PAGE_SIZE][index%PAGE_SIZE]; }
static Effect *get(uint32_t handle) {
    uint32_t index=handle&65535;
    if(!index || index>=pool.size) return NULL;
    Effect *e=slot(index);
    return e->handle==handle && e->d.action ? e:NULL;
}
static Effect *allocate(void) {
    uint32_t i=pool.freeHead;
    if(i) pool.freeHead=slot(i)->next;
    else {
        i=pool.size;
        if(i>=PAGE_SIZE*PAGES) return NULL;
        if(!pages[i/PAGE_SIZE] && !(pages[i/PAGE_SIZE]=calloc(PAGE_SIZE,sizeof(Effect)))) return NULL;
        pool.size++;
    }
    Effect *e=slot(i);
    uint32_t generation=(e->handle+65536u)&0xffff0000u;
    *e=(Effect){.handle=generation|i};
    pool.created++;
    return e;
}
static void release(Effect *e) {
    e->d.action=0;
    e->target=0;
    e->next=pool.freeHead;
    pool.freeHead=e->handle&65535;
}
void effectsExit(void) {
    for(unsigned i=0;i<PAGES;i++) { free(pages[i]); pages[i]=NULL; }
    while(areas) { AreaState *a=areas; areas=a->next; free(a); }
    memset(actors,0,sizeof(actors));
    memset(&pool,0,sizeof(pool));
    pool.size=1;
    casting=(Casting){.spell=-1,.feat=-1};
    keepStealth=false;
}
void effectsInit(void) { effectsExit(); }

static void mark(void *ctx,char type,uint32_t handle) {
    (void)ctx;
    Effect *e=type=='e' ? get(handle):NULL;
    if(!e || e->marked) return;
    e->marked=1;
    if(e->d.action==LINK) {
        mark(NULL,'e',e->d.p[0]);
        mark(NULL,'e',e->d.p[1]);
    }
}
bool effectsNeedsCollection(void) { return pool.created>=PAGE_SIZE; }
void effectsMark(const NcsClosure *closure) { ncs_visit_handles(closure,mark,NULL); }
void effectsCollect(void) {
    for(uint32_t i=1;i<pool.size;i++) {
        Effect *e=slot(i);
        if(e->d.action && !e->target && !e->marked) release(e);
        e->marked=0;
    }
    pool.created=0;
}

static Effect *first(uint32_t id) { return id<W_LIMIT ? get(actors[id].head):NULL; }
#define FOR_EFFECT(e,id) for(Effect *e=first(id); e; e=get(e->next))
static int typeOf(const Effect *e) { return e ? types[e->d.action]:0; }
static Effect *findType(uint32_t id,int type) {
    FOR_EFFECT(e,id) if(typeOf(e)==type) return e;
    return NULL;
}
bool effectsHas(uint32_t id,int type) {
    if(type==FX_SLOW) type=FX_MOVEMENT+1;
    return findType(id,type)!=NULL;
}
static bool stopped(uint32_t id) {
    return pool.stops && !effectsHas(id,FX_TIME_STOP);
}
bool effectsDebilitated(uint32_t id) {
    if(stopped(id)) return true;
    FOR_EFFECT(e,id) switch(typeOf(e)) {
    case FX_PARALYZE: case FX_STUN: case FX_SLEEP: case FX_FEAR: case FX_CHOKE:
    case FX_KNOCKDOWN: case FX_WHIRLWIND: case FX_CRUSH: case FX_TRICK: case FX_SCRAMBLE:
        return true;
    }
    return false;
}
static bool versus(const Description *d,uint32_t other) {
    if(!d->alignment && !d->trap && d->race<0) return true;
    WorldObject *obj=worldGet(other);
    if(!obj || (d->trap && !(obj->flags&WF_TRAP)) || (d->race>=0 && obj->race!=d->race)) return false;
    int alignment=obj->alignment>=60 ? 2 : obj->alignment<=40 ? 3:1;
    return !d->alignment || d->alignment==alignment;
}
static int damageBonus(int n) {
    if(n>=6 && n<=9) return die(4+(n-6)*2);
    return n==10 ? die(6)+die(6):n;
}
static int modifier(uint32_t id,int type,int sub,int saveType,uint32_t other) {
    int result=0;
    FOR_EFFECT(e,id) {
        int t=typeOf(e);
        bool penalty=t==type+1 && ((type>=38 && type<=54 && !(type&1)) || type==FX_DEFLECTION);
        if((t!=type && !penalty) || !versus(&e->d,other)) continue;
        const int32_t *p=e->d.p;
        int n=p[0];
        switch(type) {
        case FX_ABILITY: case FX_SKILL:
            if(sub>=0 && sub!=p[0]) continue;
            n=p[1]; break;
        case FX_ATTACK:
            if(sub>=0 && p[1] && p[1]!=sub) continue;
            break;
        case FX_DAMAGE:
            if(sub>=0 && p[1]!=FX_UNIVERSAL && !(p[1]&sub)) continue;
            n=damageBonus(n); break;
        case FX_DAMAGE_IMMUNITY:
            if(sub>=0 && !(p[0]&sub)) continue;
            n=p[1]; break;
        case FX_AC:
            if(sub>=0 && p[2]!=8199 && !(p[2]&sub)) continue;
            break;
        case FX_SAVE:
            if((sub>=0 && p[0] && p[0]!=sub) || (p[2] && p[2]!=saveType)) continue;
            n=p[1]; break;
        case FX_CONCEAL: case FX_MISS: case FX_FORCE_RESIST:
            if(!penalty) { result=maxInt(result,n); continue; }
            break;
        }
        result+=penalty ? -n:n;
    }
    return result;
}
int effectsModifier(uint32_t id,int type,int sub,uint32_t other) {
    int n=modifier(id,type,sub,0,other);
    if(type==FX_MOVEMENT) {
        if(effectsHas(id,FX_ENTANGLE)) return -100;
        if(effectsHas(id,FX_HASTE)) n+=50;
        return clamp(n,-100,150);
    }
    if(type==FX_ATTACKS) return minInt(5,n+effectsHas(id,FX_HASTE));
    if(type==FX_MISS && effectsHas(id,FX_BLIND)) return maxInt(50,n);
    return n;
}

static WorldObject *equipped(uint32_t item,uint32_t owner) {
    WorldObject *o=worldGet(item);
    return o && o->type==W_ITEM && o->owner==owner && o->slot>=0 && o->slot<18 ? o:NULL;
}
typedef struct { int resistance,percent,immunity; } Protection;
static Protection equipmentProtection(uint32_t id,int damageType) {
    Protection result={0};
    for(uint32_t j=W_FIRST;j<world.count;j++) {
        WorldObject *item=equipped(j,id);
        if(!item) continue;
        for(unsigned i=0;i<COUNT(item->combat.bonus);i++) {
            CombatBonus b=item->combat.bonus[i];
            int mask=b.sub|(b.param<<8);
            if(b.type==24) result.immunity|=mask;
            if(!(mask&damageType)) continue;
            if(b.type==14) result.percent=maxInt(result.percent,b.cost);
            if(b.type==17) result.resistance=maxInt(result.resistance,b.cost);
        }
    }
    return result;
}
static bool immune(uint32_t target,int kind,uint32_t other) {
    WorldObject *o=worldGet(target);
    if(!o || kind<=0 || kind>33) return false;
    if(o->race==5 && (kind==1 || kind==2 || kind==3 || kind==4 || kind==13)) return true;
    if((kind==4 && membersFeat(target,98)) || (kind==12 && membersFeat(target,99)) ||
       (kind==6 && membersFeat(target,100)) || (kind==5 && membersFeat(target,238))) return true;
    // iprp_immunity uses compact subtype indices, not IMMUNITY_TYPE values.
    static const int itemMask[34]={
        [30]=1,[19]=2,[29]=2,[1]=4,[2]=8,[3]=16,[4]=32,[28]=64,[6]=128,[31]=256,[32]=512
    };
    if(itemMask[kind] && (equipmentProtection(target,0).immunity&itemMask[kind])) return true;
    FOR_EFFECT(e,target) if(e->d.action==273 && e->d.p[0]==kind && versus(&e->d,other)) return true;
    return false;
}
static bool blocked(uint32_t id,const Description *d) {
    if(d->action>=754 && d->action<=756) return false;
    if(d->spell>=0) {
        FOR_EFFECT(e,id) if(e->d.action==149 && (e->d.p[0]==-1 || e->d.p[0]==d->spell) &&
                             versus(&e->d,d->creator)) return true;
    }
    uint32_t mask=rules.immunity[d->action];
    for(int kind=1;mask;kind++,mask>>=1)
        if((mask&1) && immune(id,kind,d->creator)) return true;
    int kind=0;
    switch(d->action) {
    case 134: case 269: case 392: kind=28; break;
    case 154: kind=13; break;
    case 157: kind=16; break;
    case 158: kind=4; break;
    case 778: kind=7; break;
    case 809: kind=33; break;
    }
    return kind && immune(id,kind,d->creator);
}
static int savingThrow(uint32_t target,int save,int dc,int kind,uint32_t other) {
    WorldObject *o=worldGet(target);
    if(!o) return 0;
    static const int immunities[]={0,0,30,0,32,3,0,0,4,0,1,0,2,0,5,0,0,0,6};
    if((unsigned)kind<COUNT(immunities) && immune(target,immunities[kind],other)) return 2;
    int roll=die(20);
    if(roll==1 || roll==20) return roll==20;
    const int ability[]={2,1,4};
    int total=roll+o->saves[save-1]+bonus(membersAbility(target,ability[save-1]));
    total+=modifier(target,FX_SAVE,save,kind,other);
    total+=membersFeat(target,22)?3:membersFeat(target,21)?2:membersFeat(target,13);
    for(uint32_t i=W_FIRST;i<world.count;i++) {
        WorldObject *item=equipped(i,target);
        if(item) total+=item->member.saves[save-1];
    }
    return total>=dc;
}

static void animate(uint32_t id,int animation,float seconds) {
    WorldObject *obj=worldGet(id);
    if(obj) worldAction(id,300,W_INVALID,obj->pos,seconds,animation);
}
static int pose(int type) {
    switch(type) {
    case FX_SLEEP: return 22;
    case FX_STUN: case FX_SCRAMBLE: return 21;
    case FX_PARALYZE: return 20;
    case FX_FEAR: case FX_TRICK: return 18;
    case FX_CHOKE: case FX_CRUSH: return 116;
    case FX_KNOCKDOWN: return 23;
    case FX_WHIRLWIND: return 21;
    case FX_FURY: return 41;
    default: return -1;
    }
}
static void removeOne(Effect *e) {
    uint32_t id=e->target;
    Actor *actor=&actors[id];
    WorldObject *o=worldGet(id);
    uint32_t *link=&actor->head;
    Effect *newer=NULL;
    while(*link!=e->handle) {
        Effect *prev=get(*link);
        if(!prev) return;
        if(prev->d.action==e->d.action) newer=prev;
        link=&prev->next;
    }
    *link=e->next;
    if(actor->cursor==e->handle) actor->cursor=e->next;
    int type=typeOf(e);
    if(type==FX_TIME_STOP) pool.stops--;
    if(o) {
        switch(type) {
        case FX_TEMP_HP:
            o->maxHP-=e->d.p[0]; o->hp=clamp(o->hp-e->balance,0,o->maxHP);
            break;
        case FX_TEMP_FP:
            o->maxFP-=e->d.p[0]; o->fp=clamp(o->fp-e->balance,0,o->maxFP);
            break;
        case FX_DISGUISE:
            if(newer) newer->previous=e->previous;
            else if(o->appearance==(uint32_t)e->d.p[0]) o->appearance=e->previous;
            break;
        case 849:
            if(newer) newer->previous=e->previous;
            else if(o->faction==e->d.p[0]) o->faction=e->previous;
            switch(e->d.spell) {
            case 184: worldSetNumber("000_Beast_Conf_Active",0); break;
            case 200: worldSetNumber("000_Human_Conf_Active",0); break;
            case 269: worldSetNumber("000_Droid_Conf_Active",0); break;
            }
            break;
        }
    }
    if(type==FX_AREA) {
        AreaState **a=&areas;
        while(*a && (*a)->handle!=e->handle) a=&(*a)->next;
        if(*a) { AreaState *old=*a; *a=old->next; free(old); }
    }
    release(e);
    if(o && !(o->flags&WF_DEAD) && pose(type)>=0) {
        FOR_EFFECT(other,id) {
            int animation=pose(typeOf(other));
            if(animation>=0) { animate(id,animation,other->remaining); return; }
        }
        animate(id,0,0);
    }
}
static void removeGroup(uint32_t target,uint32_t group) {
    for(Effect *e=first(target);e;) {
        Effect *next=get(e->next);
        if(e->group==group) removeOne(e);
        e=next;
    }
}
static void removeType(uint32_t id,int type) {
    Effect *e;
    while((e=findType(id,type))) removeGroup(id,e->group);
}
static void removeAll(uint32_t id) {
    while(first(id)) removeOne(first(id));
}
void effectsClear(uint32_t id) {
    if(id>=W_LIMIT) return;
    removeAll(id);
    actors[id]=(Actor){0};
    for(AreaState *a=areas;a;a=a->next) a->inside[id/32]&=~(1u<<(id%32));
}
void effectsModule(void) {
    for(uint32_t i=1;i<world.count;i++) {
        if(i==W_MODULE || i==W_AREA || i>=W_FIRST) effectsClear(i);
        else {
            actors[i].target=actors[i].heal=0;
            FOR_EFFECT(e,i) if(e->d.creator>=W_FIRST) e->d.creator=W_INVALID;
        }
    }
    effectsCollect();
}

static void spendTemporary(uint32_t target,int type,int amount) {
    FOR_EFFECT(e,target) if(typeOf(e)==type) {
        int n=minInt(amount,e->balance);
        e->balance-=n;
        amount-=n;
        if(!amount) break;
    }
}
static void forcePoints(uint32_t target,int change) {
    WorldObject *o=worldGet(target);
    if(!o) return;
    if(change<0) spendTemporary(target,FX_TEMP_FP,-change);
    o->fp+=clamp(change,-o->fp,o->maxFP-o->fp);
}
static void heal(WorldObject *o,int hp) {
    if(o && !(o->flags&WF_DEAD)) o->hp+=clamp(hp,0,maxInt(0,o->maxHP-o->hp));
}
static int protect(uint32_t source,uint32_t target,int amount,int type,int power) {
    Protection gear=equipmentProtection(target,type);
    int percent=effectsModifier(target,FX_DAMAGE_IMMUNITY,type,source)+gear.percent;
    amount=(int)((int64_t)amount*(100-clamp(percent,-100,100))/100);
    amount-=gear.resistance;
    for(Effect *e=first(target);e && amount>0;) {
        const int32_t *p=e->d.p;
        int resist=0;
        if(versus(&e->d,source)) switch(typeOf(e)) {
        case FX_RESIST: if(p[0]&type) resist=p[1]; break;
        case FX_REDUCTION: if((type&7) && power<p[1]) resist=p[0]; break;
        case FX_SHIELD: {
            Shield *s=&rules.shields[p[0]];
            if((s->damage|s->vulnerability)&type) resist=s->resistance;
            if(s->vulnerability&type) amount*=2;
            break;
        }
        }
        int absorbed=minInt(resist,amount);
        if(e->balance>0 && absorbed>0) {
            absorbed=minInt(absorbed,e->balance);
            e->balance-=absorbed;
            if(!e->balance) {
                removeGroup(target,e->group);
                amount-=absorbed;
                break;
            }
        }
        amount-=absorbed;
        e=get(e->next);
    }
    return maxInt(0,amount);
}
uint32_t effectsDamageType(void) { return pool.damageType; }
static int hurt(uint32_t source,uint32_t target,int amount,int type,int power,bool lethal,bool reflect) {
    WorldObject *o=worldGet(target);
    if(!o || (o->flags&(WF_PLOT|WF_DEAD)) || o->hp<=0 || amount<=0) return 0;
    if(!lethal) amount=protect(source,target,amount,type,power);
    if(amount<=0) return 0;
    int lost=minInt(amount,o->hp-!!(o->flags&WF_MIN_HP));
    // A hit on a protected actor still fires OnDamaged at 1 HP. Restored
    // Visas handles Force Sight and surrender on separate hits, even if the
    // first attack crosses both thresholds. Absorbed hits never get here.
    if(lost) {
        o->hp-=lost;
        spendTemporary(target,FX_TEMP_HP,lost);
        removeType(target,FX_SLEEP);
    }
    world.lastDamage=lost;
    world.lastDamaged=target;
    world.lastAttacker=source;
    pool.damageType=type;
    worldEvent(target,WE_DAMAGE,source);
    o=worldGet(target);
    if(!o) return lost;
    if(o->hp<=0 && !(o->flags&WF_DEAD)) {
        world.lastKiller=source;
        worldEvent(target,WE_DYING,source);
        o=worldGet(target);
        if(o && o->hp<=0 && !(o->flags&WF_DEAD)) {
            o->flags|=WF_DEAD;
            animate(target,26,0);
            worldEvent(target,WE_DIE,source);
        }
    }
    if(reflect && source!=target && (type&7)) {
        Effect *shield=findType(target,FX_DAMAGE_SHIELD);
        if(shield && versus(&shield->d,source)) {
            const int32_t *p=shield->d.p;
            hurt(target,source,p[0]+damageBonus(p[1]),p[2],0,false,false);
        }
    }
    return lost;
}
int effectsDamage(uint32_t source,uint32_t target,int amount,int damageType,int power) {
    return hurt(source,target,amount,damageType,power,false,true);
}

static void dispel(uint32_t target,int level,bool best) {
    // All parts of one linked spell share a single dispel check.
    uint32_t last=0;
    Effect *candidate=NULL;
    int highest=0;
    for(Effect *e=first(target);e;) {
        Effect *next=get(e->next);
        if(e->d.subtype==8 && last!=e->group) {
            last=e->group;
            WorldObject *source=worldGet(e->d.creator);
            int dc=11+(source?source->level:0);
            if(best) {
                if(dc>highest) { candidate=e; highest=dc; }
            } else if(die(20)+level>=dc) {
                while(next && next->group==last) next=get(next->next);
                removeGroup(target,last);
            }
        }
        e=next;
    }
    if(candidate) {
        WorldObject *source=worldGet(candidate->d.creator);
        if(die(20)+level>=11+(source?source->level:0)) removeGroup(target,candidate->group);
    }
}
static void moveForce(uint32_t id,WorldPos origin,bool jump,bool direct) {
    WorldObject *o=worldGet(id);
    float dx=o->pos.x-origin.x,dy=o->pos.y-origin.y;
    float len=sqrtf(dx*dx+dy*dy);
    if(len<0.001f) return;
    WorldPos to=jump?origin:o->pos;
    float scale=(jump?1.2f:5.0f)/len;
    to.x+=dx*scale; to.y+=dy*scale;
    to.yaw=atan2f(-dy,-dx)*57.29578f;
    if(direct) o->pos=to;
    else worldMove(id,&o->pos,to,worldDistance(o->pos,to));
}
static void saberThrow(uint32_t caster,const int32_t *p) {
    WorldObject *o=worldGet(caster);
    int dice=maxInt(o->level/2,1);
    for(int i=0;i<3;i++) {
        WorldObject *victim=worldGet(p[i]);
        if(!victim) continue;
        int amount=p[3];
        for(int d=0;d<dice;d++) amount+=die(6);
        worldVisual(p[i],victim->pos,4004,0);
        effectsDamage(caster,p[i],amount,FX_ENERGY,6);
    }
}

static bool validDescription(const Description *d) {
    int n=d->p[0];
    switch(d->action) {
    case LINK: return d->depth>0 && d->depth<=MAX_DEPTH;
    case 78: case 79: case 156: case 314: case 372: case 373: case 675: return n>=0;
    case 80: case 446: return (unsigned)n<6;
    case 117: case 452: return (unsigned)n<4;
    case 149: return n==-1 || (unsigned)n<rules.count[0];
    case 164: return d->interval>0 && isfinite(d->interval);
    case 171: return (unsigned)n<rules.areaCount;
    case 250: return (unsigned)n<rules.poisonCount;
    case 273: return n>0 && n<=33;
    case 351: case 453: return (unsigned)n<rules.count[2];
    case 387: return d->interval!=0 && isfinite(d->interval);
    case 451: return n<100;
    case 457: return n==1 || n==2 || n==4;
    case 458: case 477: return n>=1 && n<=100;
    case 459: return (unsigned)n<rules.shieldCount;
    case 472: return n>=-1 && n<=9 && (unsigned)d->p[2]<=8;
    case 485: return n<=5;
    case 770: return (unsigned)n<3;
    default: return d->action<COUNT(types) && types[d->action];
    }
}
static Description describe(uint32_t self,int action) {
    return (Description){.action=action,.spell=casting.spell,.feat=casting.feat,.creator=self,
                         .race=-1,.icon=-1,.subtype=8};
}
static uint32_t construct(uint32_t self,uint16_t action,const NcsValue *a,int argc) {
    Description d=describe(self,action);
    if(action==79 || action==120 || action==448) d.p[1]=FX_UNIVERSAL;
    if(action==115 || action==450) d.p[2]=8199;
    if(action==702) d.p[1]=d.p[2]=W_INVALID;
    if(action==149 && !argc) return 0;
    for(int i=0;i<argc && i<4;i++) {
        if(a[i].type=='f') d.interval=a[i].f;
        else if(a[i].type!='s') d.p[i]=a[i].i;
    }
    if(action==165 && d.p[0]>=100) d.p[0]-=100;
    if(!validDescription(&d)) return 0;
    Effect *e=allocate();
    if(!e) return 0;
    e->d=d;
    if(action==269) e->pos=worldPosition(a[0].o);
    if(action==171) for(int i=0;i<3;i++) {
        const char *name=i+1<argc && a[i+1].s && *a[i+1].s ? a[i+1].s:rules.areas[d.p[0]].scripts[i];
        snprintf(e->scripts[i],sizeof(e->scripts[i]),"%s",name);
    }
    return e->handle;
}
static uint32_t transform(uint16_t action,const NcsValue *a,int argc) {
    Effect *src=get(a[0].o);
    if(!src) return 0;
    Description d=src->d;
    switch(action) {
    case 112: case 113: case 114: d.subtype=(action-111)*8; break;
    case 355: d.alignment=argc>2?a[2].i:0; break;
    case 356: d.race=a[1].i==7?-1:a[1].i; break;
    case 357: d.trap=1; break;
    case 552: d.icon=a[1].i; break;
    }
    Effect *e=allocate();
    if(!e) return 0;
    e->d=d; e->pos=src->pos;
    if(d.action==171) memcpy(e->scripts,src->scripts,sizeof(e->scripts));
    return e->handle;
}
static uint32_t linkEffects(uint32_t self,uint32_t child,uint32_t parent) {
    Effect *a=get(child), *b=get(parent);
    if(!a || !b) return a?child:b?parent:0;
    int depth=1+maxInt(a->d.depth,b->d.depth);
    if(depth>MAX_DEPTH) return 0;
    Effect *e=allocate();
    if(!e) return 0;
    e->d=describe(self,LINK);
    e->d.depth=depth;
    e->d.p[0]=child; e->d.p[1]=parent;
    e->d.subtype=0;
    return e->handle;
}
static bool linkImmune(uint32_t target,Effect *e) {
    if(!e) return false;
    if(e->d.action!=LINK) return blocked(target,&e->d);
    return linkImmune(target,get(e->d.p[0])) || linkImmune(target,get(e->d.p[1]));
}
// GetIsLinkImmune asks whether *any* child is blocked. Direct application
// instead suppresses the accompanying visuals only if *all* gameplay parts
// were blocked. Explicitly visual-only chains occur in teaching cutscenes.
enum { VISUAL_ONLY, ALL_BLOCKED, APPLICABLE };
static int applicability(uint32_t id,Effect *e) {
    if(!e) return VISUAL_ONLY;
    if(e->d.action==LINK) {
        int left=applicability(id,get(e->d.p[0]));
        if(left==APPLICABLE) return left;
        return maxInt(left,applicability(id,get(e->d.p[1])));
    }
    if(typeOf(e)==FX_VISUAL || typeOf(e)==FX_BEAM) return VISUAL_ONLY;
    return blocked(id,&e->d)?ALL_BLOCKED:APPLICABLE;
}
static void visual(uint32_t target,WorldPos pos,const Description *desc,float seconds) {
    const int32_t *p=desc->p;
    bool beam=desc->action==207;
    if(p[beam?3:1]) {
        pos.x+=die(5)-3;
        pos.y+=die(5)-3;
        target=W_INVALID;
    }
    // A chain can leave a previous victim, not the caster or the party leader.
    if(beam) worldBeam(p[1],p[2],target,pos,p[0],seconds);
    else worldVisual(target,pos,p[0],seconds);
}
static bool attach(uint32_t target,const Description *desc,const Effect *src,int duration,float seconds,
                   WorldPos at,uint32_t group) {
    WorldObject *o=worldGet(target);
    if(!o || blocked(target,desc)) return false;
    const int32_t *p=desc->p;
    int n=p[0], action=desc->action;
    uint32_t creator=desc->creator;
    uint32_t visualTarget=target==W_AREA?W_INVALID:target;
    switch(action) {
    case 78: heal(o,n); return true;
    case 79: effectsDamage(creator,target,n,p[1],p[2]); return true;
    case 82:
        if(!(o->flags&WF_NO_RAISE) && ((o->flags&WF_DEAD) || o->hp<=0)) {
            o->flags&=~WF_DEAD;
            o->hp=maxInt(1,o->maxHP*clamp(n,0,100)/100);
            animate(target,0,0);
            worldEvent(target,WE_RESPAWN,creator);
        }
        return true;
    case 133: hurt(creator,target,o->hp,FX_UNIVERSAL,0,true,false); return true;
    case 153:
        if(worldGet(n)) {
            moveForce(target,worldGet(n)->pos,true,false);
            worldVisual(target,o->pos,1002,seconds);
            worldAttack(target,n);
        }
        break;
    case 180: case 207:
        // WE_TRAP already emitted the blast at the mine. k_trp_generic also
        // requests a sonic effect at a spell target that a mine doesn't have.
        if (target==W_AREA && (n==3007 || n==1044) && worldGet(creator) &&
            (world.objects[creator].flags&WF_TRAP)) break;
        visual(visualTarget,at,desc,seconds);
        break;
    case 250:
        if(duration!=TEMP || seconds<=0) seconds=rules.poisons[n].seconds;
        duration=TEMP;
        break;
    case 269: case 392: {
        WorldObject *source=worldGet(creator);
        if(action==269 || source) moveForce(target,action==269?src->pos:source->pos,false,p[1]);
        break;
    }
    case 372: case 675: forcePoints(target,-n); return true;
    case 373: forcePoints(target,n); return true;
    case 402: case 420:
        worldVisual(visualTarget,at,action==402?4037:4036,seconds);
        if(worldGet(action==402?(uint32_t)n:creator)) actors[action==402?(uint32_t)n:creator].success=0;
        return true;
    case 460: case 473: dispel(target,n,action==473); return true;
    case 702: saberThrow(target,p); break;
    }
    if(duration==0 || (duration==TEMP && seconds<=0)) return true;
    if(!worldGet(target)) return false;
    if(action==459) removeType(target,FX_SHIELD);
    Effect *e=allocate();
    if(!e) return false;
    e->d=*desc; e->target=target; e->duration=duration; e->remaining=seconds;
    e->group=group; e->next=actors[target].head; actors[target].head=e->handle;
    switch(action) {
    case 81: case 119: e->balance=p[2]; break;
    case 156: o->maxFP+=n; o->fp+=n; e->balance=n; break;
    case 171: {
        AreaState *a=calloc(1,sizeof(*a));
        if(!a) { removeOne(e); return false; }
        a->handle=e->handle; a->next=areas; areas=a;
        e->pos=at;
        memcpy(e->scripts,src->scripts,sizeof(e->scripts));
        break;
    }
    case 224: worldVisual(target,at,2024,seconds); break;
    case 314: o->maxHP+=n; o->hp+=n; e->balance=n; break;
    case 457: worldVisual(target,at,2001,seconds); break;
    case 459: {
        Shield *shield=&rules.shields[n];
        int vfx=shield->visual;
        for(int i=0;i<4;i++) if(shield->variants[i][1] && (uint32_t)shield->variants[i][0]==o->appearance)
            vfx=shield->variants[i][1];
        e->balance=shield->permanent?0:shield->amount;
        worldVisual(target,at,vfx,seconds);
        break;
    }
    case 463: e->previous=o->appearance; o->appearance=n; break;
    case 467: pool.stops++; break;
    case 472: e->balance=p[1]; break;
    case 676: worldVisual(target,at,2025,seconds); break;
    case 703: worldVisual(target,at,2007,seconds); break;
    case 849: e->previous=o->faction; o->faction=n; break;
    }
    int anim=pose(types[action]);
    if(anim>=0) animate(target,anim,seconds);
    return true;
}
static bool applyTree(uint32_t target,Effect *src,int duration,float seconds,WorldPos pos,
                      uint32_t group,const Description *outer) {
    if(!src) return false;
    Description d=src->d;
    if(outer) {
        if(outer->subtype) d.subtype=outer->subtype;
        if(outer->icon>=0) d.icon=outer->icon;
        if(outer->race>=0) d.race=outer->race;
        if(outer->alignment) d.alignment=outer->alignment;
        if(outer->trap) d.trap=1;
    }
    if(d.action!=LINK) return attach(target,&d,src,duration,seconds,pos,group);
    bool firstOK=applyTree(target,get(d.p[0]),duration,seconds,pos,group,&d);
    bool secondOK=applyTree(target,get(d.p[1]),duration,seconds,pos,group,&d);
    return firstOK && secondOK;
}
static void apply(uint32_t target,Effect *src,int duration,float seconds,WorldPos pos) {
    if(!src || !worldGet(target) || (unsigned)duration>PERMANENT || !isfinite(seconds)) return;
    if(src->d.action==LINK && applicability(target,src)==ALL_BLOCKED) return;
    applyTree(target,src,duration,seconds,pos,++pool.group,NULL);
}
bool effectsCondition(uint32_t source,uint32_t target,int type,float seconds) {
    WorldObject *o=worldGet(target);
    if(!o) return false;
    if(type==FX_SHIELD && seconds==0) {
        bool had=effectsHas(target,type);
        removeType(target,type);
        return had;
    }
    if(seconds<=0) return false;
    int action;
    switch(type) {
    case FX_STUN: action=o->race==5?391:161; break;
    case FX_KNOCKDOWN: action=134; break;
    case FX_SLEEP: action=154; break;
    case FX_PARALYZE: action=148; break;
    case FX_SLOW: action=451; break;
    default: return false;
    }
    Description d=describe(source,action);
    if(type==FX_SLOW) d.p[0]=50;
    return attach(target,&d,NULL,TEMP,seconds,o->pos,++pool.group);
}

static void poisonPulse(Effect *e) {
    uint32_t target=e->target;
    Description d=e->d;
    const Poison *p=&rules.poisons[d.p[0]];
    WorldObject *obj=worldGet(target);
    if(!obj || (obj->flags&WF_DEAD) || savingThrow(target,1,p->dc,12,d.creator)) return;
    for(int i=0;i<6;i++) if(p->ability[i]) {
        d.action=446; d.p[0]=i; d.p[1]=p->ability[i];
        attach(target,&d,NULL,TEMP,p->penaltyTime,obj->pos,++pool.group);
    }
    if(p->fp) forcePoints(target,-p->fp);
    if(p->hp) effectsDamage(d.creator,target,p->hp,FX_UNIVERSAL,0);
}
static void areaScript(Effect *e,int event,uint32_t source) {
    if(!*e->scripts[event]) return;
    Casting prev=casting;
    uint32_t old=world.source;
    world.source=source;
    casting=(Casting){.caster=e->d.creator,.spell=e->d.spell,.target=e->target,.feat=-1,.pos=e->pos};
    worldScript(e->scripts[event],e->target,0,NULL);
    world.source=old;
    casting=prev;
}
static void updateArea(Effect *e) {
    AreaState *a=areas;
    while(a && a->handle!=e->handle) a=a->next;
    if(!a) return;
    uint32_t handle=e->handle;
    const Area *shape=&rules.areas[e->d.p[0]];
    if(e->target!=W_AREA) e->pos=worldGet(e->target)->pos;
    float angle=e->pos.yaw*0.017453293f,c=cosf(angle),s=sinf(angle);
    for(uint32_t id=1;id<world.count;id++) {
        WorldObject *o=worldGet(id);
        if(!o || o->type!=W_CREATURE) continue;
        float x=o->pos.x-e->pos.x,y=o->pos.y-e->pos.y;
        bool inside=shape->radius>0 ? x*x+y*y<=shape->radius*shape->radius :
            fabsf(x*c+y*s)*2<=shape->length && fabsf(y*c-x*s)*2<=shape->width;
        uint32_t bit=1u<<(id%32);
        if(inside==!!(a->inside[id/32]&bit)) continue;
        a->inside[id/32]^=bit;
        areaScript(e,inside?0:2,id);
        if(!get(handle)) return;
    }
}
static void pulse(Effect *e) {
    WorldObject *obj=worldGet(e->target);
    if(!obj) return;
    switch(e->d.action) {
    case 164: heal(obj,e->d.p[0]); break;
    case 171: areaScript(e,1,e->d.creator); break;
    case 224:
        if(obj->hp>1 && obj->fp<obj->maxFP) {
            obj->hp--;
            forcePoints(e->target,1);
        }
        break;
    case 250: poisonPulse(e); break;
    case 387:
        if(obj->hp<=0 && !(obj->flags&WF_NO_RAISE)) {
            obj->hp+=(int)e->d.interval;
            if(obj->hp>0) { obj->flags&=~WF_DEAD; worldEvent(e->target,WE_RESPAWN,e->d.creator); }
        }
        break;
    }
}
static void regenerate(uint32_t id,float dt) {
    WorldObject *o=worldGet(id);
    if(!o || o->hp<=0 || (o->flags&WF_DEAD) || stopped(id)) return;
    Actor *a=&actors[id];
    const Regen *r=&rules.regen;
    if(!pool.noRegen && o->hp<o->maxHP && r->hpTime>0) {
        float rate=world.combat?r->hpCombat:r->hpRest;
        if(!world.combat) rate+=r->conMod*bonus(membersAbility(id,2))+r->skillMod*membersSkill(id,o->race==5?5:7);
        rate*=1+effectsModifier(id,FX_HP_REGEN,-1,W_INVALID)*0.01f;
        if(rate>0) a->hpFraction+=dt*rate/r->hpTime;
        int hp=(int)a->hpFraction;
        if(hp) { heal(o,hp); a->hpFraction-=hp; }
    }
    if(o->fp<o->maxFP && r->fpTime>0) {
        float rate=world.combat?r->fpCombat:r->fpRest;
        rate+=r->wisMod*bonus(membersAbility(id,4));
        rate*=1+effectsModifier(id,FX_FP_REGEN,-1,W_INVALID)*0.01f;
        if(a->form==265 && !world.combat) rate*=1.5f;
        if(a->form==267 && world.combat) rate=fmaxf(rate,r->fpRest*0.5f);
        if(rate>0) a->fpFraction+=dt*rate*o->maxFP/r->fpTime;
        int fp=(int)a->fpFraction;
        if(fp) { forcePoints(id,fp); a->fpFraction-=fp; }
    }
}
void effectsTick(float dt) {
    if(!(dt>0) || !isfinite(dt)) return;
    uint32_t end=pool.size,group=pool.group;
    bool frozen=pool.stops!=0;
    for(uint32_t i=1;i<end;i++) {
        Effect *e=slot(i);
        if(!e->target || e->group>group || (frozen && !effectsHas(e->target,FX_TIME_STOP))) continue;
        if(!worldGet(e->target)) { removeOne(e); continue; }
        uint32_t handle=e->handle;
        float elapsed=e->duration==TEMP ? fminf(dt,e->remaining):dt;
        float period=0;
        switch(e->d.action) {
        case 164: period=e->d.interval; break;
        case 171: updateArea(e); period=6; break;
        case 224: period=1; break;
        case 250: period=rules.poisons[e->d.p[0]].period; break;
        case 387: period=3; break;
        case 457:
            if(e->d.p[1] && !keepStealth && world.inDialog) { removeOne(e); continue; }
            break;
        }
        if(!get(handle)) continue;
        if(period>0) {
            e->elapsed+=elapsed;
            while(e->elapsed>=period) {
                e->elapsed-=period;
                pulse(e);
                if(!get(handle)) break;
            }
        }
        if(get(handle) && e->duration==TEMP && (e->remaining-=dt)<=0) removeOne(e);
    }
    for(uint32_t i=0;i<world.partySize;i++) regenerate(world.party[i],dt);
}

const EffectSpell *effectsSpell(int spell) {
    return (unsigned)spell<rules.count[0]?rules.spells+spell:NULL;
}
static bool known(uint32_t id,int kind,int index) {
    WorldObject *o=worldGet(id);
    if(!o || (unsigned)kind>=3 || (unsigned)index>=rules.count[kind]) return false;
    switch(kind) {
    case 0: return (o->spells[index/32]&(1u<<(index%32)))!=0;
    case 1: return membersFeat(id,index);
    default: return o->skills[index]>0;
    }
}
static bool activeForm(uint32_t id,int form) {
    if(!worldGet(id) || actors[id].form!=form || !known(id,0,form) ||
       rules.talents[0][form].userType!=6) return false;
    if(form>=258 && form<=264) {
        WorldObject *weapon=worldGet(membersSlot(id,4));
        if(!weapon || weapon->baseItem<8 || weapon->baseItem>10) return false;
    }
    return true;
}
int effectsForm(uint32_t actor) {
    if(!worldGet(actor) || !actors[actor].form) return -1;
    int form=actors[actor].form;
    return activeForm(actor,form)?form:-1;
}
void effectsCombatFeat(uint32_t actor,int feat) {
    if(worldGet(actor)) actors[actor].lastFeat=feat+1;
}
static int casterLevel(uint32_t id) {
    WorldObject *o=worldGet(id);
    return o?o->level:0;
}
static int spellDC(uint32_t id) {
    if(!worldGet(id)) return 0;
    int focus=membersFeat(id,90)?4:membersFeat(id,89)?3:membersFeat(id,88)?2:0;
    return 5+casterLevel(id)+bonus(membersAbility(id,4))+bonus(membersAbility(id,5))+focus;
}
static bool resist(uint32_t source,uint32_t target) {
    if(!worldGet(source) || !worldGet(target)) return false;
    int dc=effectsModifier(target,FX_FORCE_RESIST,-1,source);
    bool result=dc>0 && die(20)+casterLevel(source)<dc;
    if(casting.spell>=0 && (unsigned)casting.spell<rules.count[0]) {
        int level=maxInt(1,rules.talents[0][casting.spell].level);
        FOR_EFFECT(e,target) {
            if(e->d.action==149 && (e->d.p[0]==-1 || e->d.p[0]==casting.spell)) result=true;
            if(e->d.action!=472 || (e->d.p[0]>=0 && level>e->d.p[0])) continue;
            if(e->balance && e->balance<level) continue;
            if(e->balance && (e->balance-=level)==0) removeGroup(target,e->group);
            result=true;
            break;
        }
    }
    if(result) actors[source].success=0;
    return result;
}
static int spellCost(uint32_t caster,int spell,int *hp) {
    int cost=maxInt(0,worldSpellCost(caster,spell));
    int side=rules.spells[spell].side;
    if(side) {
        int alignment=clamp(worldGet(caster)->alignment,0,100);
        int percent=rules.forceAdjust[(alignment+5)/10][side-1];
        if(percent>100) percent=maxInt(100,percent-5*bonus(membersAbility(caster,5)));
        cost=cost*percent/100;
    }
    if(activeForm(caster,266) || activeForm(caster,268)) cost=cost*120/100;
    Effect *body=findType(caster,FX_FORCE_BODY);
    *hp=0;
    if(body) {
        *hp=cost*(50-body->d.p[0]*10)/100;
        cost=*hp;
    }
    return cost;
}
int effectsCost(uint32_t actor,int spell) {
    int hp;
    return worldGet(actor) && effectsSpell(spell) ? spellCost(actor,spell,&hp):0;
}
static int castVisual(int spell) {
    // Match the impact visual of the power without invoking its gameplay script.
    switch(spell) {
    case 7: case 38: case 45: return 1003;
    case 9: case 32: return 1004;
    case 10: return 1005;
    case 11: return 1006;
    case 12: return 1007;
    case 13: return 1008;
    case 15: return 1009;
    case 17: return 1010;
    case 18: return 1011;
    case 19: return 1012;
    case 23: return 1014;
    case 24: return 1015;
    case 26: return 1017;
    case 27: return 1018;
    case 28: case 134: return 1019;
    case 29: case 44: return 2008;
    case 34: return 1020;
    case 25: case 35: return 1021;
    case 37: return 1022;
    case 40: return 1025;
    case 20: case 41: return 1026;
    case 42: return 1027;
    case 43: return 1028;
    case 46: return 1040;
    case 8: return 2004;
    default: return 0;
    }
}
static bool cast(uint32_t caster,int spell,uint32_t target,WorldPos pos,uint32_t item,
                 int meta,bool cheat,bool fake,bool instant) {
    WorldObject *o=worldGet(caster);
    const EffectSpell *info=effectsSpell(spell);
    const PlotRow *row=info?plotRow(P_SPELLS,spell):NULL;
    if(!o || !row || (!fake && !*row->label)) return false;
    if(!cheat && !fake && (!known(caster,0,spell) || effectsDebilitated(caster) ||
                           (o->flags&WF_DEAD) || effectsHas(caster,676))) return false;
    Actor *a=&actors[caster];
    a->target=target; a->location=pos;
    int hp=0,cost=cheat || fake ? 0:spellCost(caster,spell,&hp);
    if(!fake) {
        a->lastSpell=spell+1;
        a->success=0;
        if(o->fp<cost || o->hp<=hp) { worldVisual(caster,o->pos,4036,0); return false; }
    }
    if(!instant) {
        const Talent *t=&rules.talents[0][spell];
        animate(caster,t->animation,t->castMS*0.001f);
        if(fake) {
            // Scripted ActionCastFakeSpell skips the impact script that creates the beam.
            int vfx=castVisual(spell);
            if(spell==43 || spell==35 || spell==25)
                worldBeam(caster,spell==25?BODY_HEAD:BODY_HAND,target,pos,
                          spell==43?2066:spell==35?2038:2061,1);
            if(vfx) worldVisual(target,pos,vfx,t->castMS*0.001f);
        }
    }
    if(fake) return true;
    forcePoints(caster,-cost);
    o->hp-=hp;
    a->success=1;
    Casting previous=casting;
    uint32_t oldTarget=world.spellTarget,oldSpell=world.lastSpell;
    casting=(Casting){caster,target,item,spell,meta,cost,-1,pos};
    world.spellTarget=target; world.lastSpell=spell;
    bool ok=worldScript(row->label,caster,0,NULL);
    if(!ok) {
        a->success=0;
        forcePoints(caster,cost);
        heal(worldGet(caster),hp);
    }
    casting=previous;
    if(previous.caster) { world.spellTarget=oldTarget; world.lastSpell=oldSpell; }
    return ok;
}
enum { SPELL_MASK=0xffff, CHEAT=1<<16, META_SHIFT=17 };
float effectsCommand(uint32_t actor,uint16_t action,uint32_t target,WorldPos pos,int param) {
    int spell=param&SPELL_MASK;
    if(action==48 || action==501) {
        WorldObject *obj=worldGet(target);
        if(!obj) return 0;
        pos=obj->pos;
    }
    if(!cast(actor,spell,target,pos,W_INVALID,(unsigned)param>>META_SHIFT,
             (param&CHEAT)!=0,action==501 || action==502,false)) return 0;
    return rules.talents[0][spell].castMS*0.001f;
}
bool effectsCast(uint32_t caster,int spell,uint32_t target) {
    WorldObject *o=worldGet(target);
    return o && cast(caster,spell,target,o->pos,W_INVALID,0,false,false,false);
}
bool effectsCastItem(uint32_t caster,uint32_t item,int spell,uint32_t target,WorldPos position) {
    WorldObject *o=worldGet(item);
    return o && o->type==W_ITEM && cast(caster,spell,target,position,item,0,true,false,false);
}

// Talent values never need allocator slots: type and 2DA row completely identify them.
static uint32_t talent(unsigned kind,unsigned index) {
    return kind<3 && index<rules.count[kind] ? (kind<<16)|(index+1):0;
}
static int talentID(uint32_t t) { return (int)(t&65535)-1; }
static int talentType(uint32_t t) { return t?(int)(t>>16):-1; }
static uint32_t choose(uint32_t id,int mask,int maxCR,int inclusion,int except,int exclude,bool best) {
    WorldObject *o=worldGet(id);
    if(!o || !mask) return 0;
    int top=-1,count=0;
    uint32_t chosen=0;
    for(int kind=0;kind<3;kind++) {
        if((inclusion && !(inclusion&(1<<kind))) || (except==kind && exclude==-1)) continue;
        for(int i=0;i<(int)rules.count[kind];i++) {
            const Talent *t=&rules.talents[kind][i];
            if(!t->category || (t->category&mask)!=t->category || t->cr>maxCR ||
               (best && t->cr<top) || (kind==except && i==exclude) || !known(id,kind,i)) continue;
            if(kind==0) {
                int hp;
                if(t->userType<0 || spellCost(id,i,&hp)>o->fp || hp>=o->hp) continue;
            }
            if(best && t->cr>top) { top=t->cr; count=0; }
            if(!count++ || worldRandom(count)==0) chosen=talent(kind,i);
        }
    }
    return chosen;
}

static void useSkill(uint32_t self,int skill,uint32_t target,int sub,uint32_t item) {
    WorldObject *obj=worldGet(self), *o=worldGet(target);
    if(!obj || (unsigned)skill>=rules.count[2]) return;
    if(skill==2) {
        FOR_EFFECT(e,self) if(e->d.action==457 && e->d.p[1]) { removeOne(e); return; }
        Description stealth=describe(self,457);
        stealth.p[0]=1; stealth.p[1]=1;
        attach(self,&stealth,NULL,PERMANENT,0,obj->pos,++pool.group);
        animate(self,44,0);
        return;
    }
    if(!o) return;
    WorldObject *tool=worldGet(item);
    if((skill==5 || skill==7) && tool && tool->owner==self && tool->combat.spell) {
        if(effectsCastItem(self,item,tool->combat.spell,target,o->pos) && !(tool->member.flags&MF_INFINITE)) {
            if(tool->stack>1) tool->stack--;
            else worldDestroy(item);
        }
        return;
    }
    int score=membersSkill(self,skill)+(world.combat?die(20):10);
    if(skill==6 && (o->flags&WF_LOCKED)) {
        animate(self,33,1);
        if(score>=o->dc && !(o->flags&WF_KEY)) {
            o->flags&=~WF_LOCKED;
            worldEvent(target,WE_UNLOCK,self);
        } else worldEvent(target,WE_FAIL,self);
    } else if((skill==1 || skill==3) && (o->flags&WF_TRAP)) {
        if(skill==3 || sub==100 || sub==102) {
            if(score>=o->dc) o->flags|=WF_PERCEIVED;
        } else if(o->owner==self || score>=o->dc+(sub==101?10:0)) {
            o->flags&=~WF_TRAP;
            if(sub==101 && !worldEvent(target,WE_RECOVER,self)) {
                o->flags|=WF_TRAP;
                return;
            }
            worldEvent(target,WE_DISARM,self);
        } else if(score+5<o->dc) {
            worldEvent(target,WE_TRAP,self);
            o->flags&=~WF_TRAP;
        }
        else worldEvent(target,WE_FAIL,self);
    } else {
        animate(self,skill==7?120:skill==5?25:skill==4?114:113,1);
        worldEvent(target,skill==4?WE_DIALOG:WE_USE,self);
    }
}
static void useFeat(uint32_t self,int feat,uint32_t target) {
    if(!known(self,1,feat) || !worldGet(target)) return;
    effectsCombatFeat(self,feat);
    int old=casting.feat;
    casting.feat=feat;
    worldFeat(self,target,feat);
    casting.feat=old;
}
static uint32_t nearestAt(WorldPos pos) {
    uint32_t nearest=W_INVALID;
    float best=2.25f;
    for(uint32_t id=1;id<world.count;id++) {
        WorldObject *o=worldGet(id);
        if(!o || !(o->type&(W_CREATURE|W_DOOR|W_PLACEABLE|W_TRIGGER))) continue;
        float dist=worldDistance(pos,o->pos);
        if(dist<=best) { best=dist; nearest=id; }
    }
    return nearest;
}
static bool hasPower(uint32_t id,int power,bool feat) {
    if(power<0) return false;
    FOR_EFFECT(e,id) if((feat?e->d.feat:e->d.spell)==power) return true;
    return false;
}
static Effect *rootEffect(Effect *e) {
    while(e && e->d.action==LINK) e=get(e->d.p[1]);
    return e;
}
static uint32_t validObject(uint32_t id) { return worldGet(id)?id:W_INVALID; }
static uint32_t areaCreator(uint32_t id) {
    Effect *e=findType(id,FX_AREA);
    return e?validObject(e->d.creator):W_INVALID;
}
static uint32_t spellTarget(uint32_t id) {
    if(!worldGet(id)) return W_INVALID;
    if(casting.caster==id) return validObject(casting.target);
    return validObject(actors[id].target);
}

#define INT(index,def) ((index)<argc?a[index].i:(def))
#define OBJ(index,def) ((index)<argc?a[index].o:(def))
#define RETURN(kind,field,value) do { out->type=(kind); out->field=(value); return true; } while(0)
#define INTEGER(x) RETURN('i',i,(x))
#define OBJECT(x) RETURN('o',o,(x))
#define EFFECT(x) RETURN('e',o,(x))
#define TALENT(x) RETURN('u',o,(x))
bool effectsAction(uint32_t self,uint16_t id,const NcsValue *a,uint8_t argc,NcsValue *out) {
    if(id<COUNT(types) && types[id]) EFFECT(construct(self,id,a,argc));
    uint32_t obj=OBJ(0,self);
    int n=INT(0,0);
    switch(id) {
    case 47: case 375: OBJECT(spellTarget(self));
    case 48: case 234: case 501: case 502: {
        bool location=id==234 || id==502;
        uint32_t target=location?W_INVALID:a[1].o;
        WorldObject *o=worldGet(target);
        if((!location && !o) || !effectsSpell(n)) break;
        WorldPos pos=location?worldPosition(a[1].o):o->pos;
        int meta=id>=501?0:INT(2,0);
        bool cheat=INT(3,0)!=0;
        if(INT(location?5:6,0)) cast(self,n,target,pos,W_INVALID,meta,cheat,false,true);
        else {
            int param=n | (cheat?CHEAT:0) | ((uint32_t)meta<<META_SHIFT);
            worldAction(self,id,target,pos,0,param);
        }
        break;
    }
    case 84: INTEGER(casterLevel(obj));
    case 85: case 86: {
        if(!worldGet(obj)) EFFECT(0);
        Actor *actor=&actors[obj];
        uint32_t result=id==85 ? actor->head:actor->cursor;
        Effect *e=get(result);
        actor->cursor=e?e->next:0;
        EFFECT(e?result:0);
    }
    case 87: {
        Effect *e=get(a[1].o);
        if(e && e->target && e->target==obj) removeGroup(obj,e->group);
        break;
    }
    case 88: INTEGER(get(obj)!=NULL);
    case 89: case 90: case 91: case 170: case 305: {
        Effect *e=get(obj);
        if(id==89) INTEGER(e?e->duration:-1);
        if(id==90) INTEGER(e && e->d.subtype?e->d.subtype:e?8:0);
        if(id==91) OBJECT(e?validObject(e->d.creator):W_INVALID);
        if(id==305) INTEGER(e?e->d.spell:-1);
        INTEGER(typeOf(rootEffect(e)));
    }
    case 105: INTEGER(casting.meta);
    case 108: case 109: case 110: INTEGER(savingThrow(obj,id-107,a[1].i,INT(2,0),OBJ(3,self)));
    case 111: INTEGER(spellDC(casting.caster?casting.caster:self));
    case 112: case 113: case 114: case 355: case 356: case 357: case 552:
        EFFECT(transform(id,a,argc));
    case 169: INTEGER(resist(obj,a[1].o));
    case 199: EFFECT(linkEffects(self,obj,a[1].o));
    case 216: case 220: {
        uint32_t target=id==216?W_AREA:a[2].o;
        WorldObject *o=worldGet(target);
        if(o) apply(target,get(a[1].o),n,argc>3?a[3].f:0,id==216?worldPosition(a[2].o):o->pos);
        break;
    }
    case 222: {
        WorldObject *o=worldGet(spellTarget(self));
        WorldPos loc=casting.caster==self?casting.pos:o?o->pos:worldGet(self)?actors[self].location:(WorldPos){0};
        RETURN('l',o,worldLocation(loc));
    }
    case 248: INTEGER(casting.spell);
    case 264: OBJECT(areaCreator(obj));
    case 274: INTEGER(immune(obj,a[1].i,OBJ(2,W_INVALID)));
    case 287: useFeat(self,n,a[1].o); break;
    case 288: useSkill(self,n,a[1].o,INT(2,0),OBJ(3,W_INVALID)); break;
    case 299: {
        int result=savingThrow(a[1].o,2,a[2].i,INT(3,0),OBJ(4,self));
        INTEGER(result==2 || (result && membersFeat(a[1].o,125)) ? 0:result?n/2:n);
    }
    case 301: case 302: case 303: TALENT(talent(id-301,n));
    case 304: case 543: INTEGER(hasPower(OBJ(1,self),n,id==543));
    case 306: INTEGER(known(OBJ(1,self),talentType(obj),talentID(obj)));
    case 307: TALENT(choose(OBJ(1,self),n,255,INT(2,0),-1,-1,false));
    case 308: TALENT(choose(OBJ(2,self),n,a[1].i,INT(3,0),INT(4,-1),INT(5,-1),true));
    case 309: case 310: {
        int kind=talentType(obj),index=talentID(obj);
        if(!known(self,kind,index)) break;
        bool location=id==310;
        WorldObject *o=worldGet(a[1].o);
        if(!location && !o) break;
        WorldPos pos=location?worldPosition(a[1].o):o->pos;
        if(kind==0) worldAction(self,location?234:48,location?W_INVALID:a[1].o,pos,0,index);
        else {
            uint32_t target=location?nearestAt(pos):a[1].o;
            if(kind==1) useFeat(self,index,target);
            else useSkill(self,index,target,0,W_INVALID);
        }
        break;
    }
    case 359: case 362: case 363: case 735: {
        int kind=talentType(obj),index=talentID(obj);
        bool valid=talent(kind,index)!=0;
        if(id==359) INTEGER(valid);
        if(!valid) INTEGER(-1);
        INTEGER(id==362?kind:id==363?index:rules.talents[kind][index].category);
    }
    case 390: INTEGER(linkImmune(obj,get(a[1].o)));
    case 438: OBJECT(validObject(casting.item));
    case 677: worldVisual(W_INVALID,worldPosition(a[1].o),n,0); break;
    case 710: removeAll(self); break;
    case 723: INTEGER(worldGet(obj)?actors[obj].lastSpell-1:-1);
    case 724: INTEGER(worldGet(obj)?actors[obj].lastFeat-1:-1);
    case 726: INTEGER(worldGet(obj)?actors[obj].success:0);
    case 731: if(worldGet(OBJ(1,self))) actors[OBJ(1,self)].success=n; break;
    case 732: INTEGER(effectsDebilitated(obj));
    case 751: INTEGER(effectsHas(obj,FX_POISON));
    case 752: OBJECT(spellTarget(obj));
    case 776: INTEGER(casting.cost);
    case 810: INTEGER(worldGet(obj) && worldGet(obj)->type==W_CREATURE && effectsHas(obj,FX_INVISIBLE));
    case 813: if(worldGet(obj)) actors[obj].heal=a[1].o; break;
    case 814: OBJECT(worldGet(obj)?validObject(actors[obj].heal):W_INVALID);
    case 816: INTEGER(activeForm(obj,a[1].i));
    case 817: INTEGER(effectsSpell(n)?rules.talents[0][n].formMask:0);
    case 818: {
        const PlotRow *row=effectsSpell(n)?plotRow(P_SPELLS,n):NULL;
        INTEGER(row?(int)row->value:0);
    }
    case 819: keepStealth=n!=0; break;
    case 858: pool.noRegen=n!=0; break;
    case 859:
        if(worldGet(obj) && (a[1].i<=0 || (known(obj,0,a[1].i) && rules.talents[0][a[1].i].userType==6)))
            actors[obj].form=a[1].i;
        break;
    case 867: removeType(obj,a[1].i==FX_SLOW?FX_MOVEMENT+1:a[1].i); break;
    case 868: {
        Effect *match=get(a[1].o);
        if(match) FOR_EFFECT(e,obj) {
            if(e->d.action==match->d.action && e->d.p[0]==match->d.p[0] && e->d.p[1]==match->d.p[1]) {
                removeGroup(obj,e->group);
                break;
            }
        }
        break;
    }
    default: return false;
    }
    out->type='x';
    return true;
}

// Save handles, not addresses. Detached values may still be referenced by
// delayed VM closures; their identities must survive the same round trip.
bool effectsSave(FILE *f) {
    uint32_t count=0;
    for(AreaState *a=areas;a;a=a->next) count++;
    if(fwrite("FXS1",4,1,f)!=1 || fwrite(&pool,sizeof(pool),1,f)!=1 ||
       fwrite(actors,sizeof(Actor),world.count,f)!=world.count) return false;
    for(uint32_t i=1;i<pool.size;i++) {
        Effect *e=slot(i);
        if(fwrite(&e->handle,4,1,f)!=1 || fwrite(&e->d.action,2,1,f)!=1) return false;
        if(e->d.action && fwrite(e,sizeof(*e),1,f)!=1) return false;
    }
    if(fwrite(&count,4,1,f)!=1) return false;
    for(AreaState *a=areas;a;a=a->next)
        if(fwrite(&a->handle,4,1,f)!=1 || fwrite(a->inside,sizeof(a->inside),1,f)!=1) return false;
    return true;
}
static bool readEffects(FILE *f) {
    char magic[4];
    if(fread(magic,4,1,f)!=1 || memcmp(magic,"FXS1",4) || fread(&pool,sizeof(pool),1,f)!=1 ||
       !pool.size || pool.size>PAGE_SIZE*PAGES || world.count>W_LIMIT ||
       fread(actors,sizeof(Actor),world.count,f)!=world.count) return false;
    pool.freeHead=0;
    for(uint32_t i=1;i<pool.size;i++) {
        if(!pages[i/PAGE_SIZE] && !(pages[i/PAGE_SIZE]=calloc(PAGE_SIZE,sizeof(Effect)))) return false;
        Effect *e=slot(i);
        uint32_t handle; uint16_t action;
        if(fread(&handle,4,1,f)!=1 || (handle&65535)!=i || fread(&action,2,1,f)!=1) return false;
        if(!action) { e->handle=handle; release(e); continue; }
        if(fread(e,sizeof(*e),1,f)!=1 || e->handle!=handle || action!=e->d.action ||
           !validDescription(&e->d) || e->target>=world.count || !isfinite(e->remaining) ||
           !isfinite(e->elapsed) || (e->target && (action==LINK || e->duration<1 || e->duration>2))) return false;
        e->marked=0;
        for(int j=0;j<3;j++) e->scripts[j][19]=0;
    }
    for(uint32_t id=1;id<world.count;id++) {
        for(uint32_t h=actors[id].head;h;) {
            Effect *e=get(h);
            if(!e || e->target!=id || e->marked) return false;
            e->marked=1;
            h=e->next;
        }
    }
    for(uint32_t i=1;i<pool.size;i++) {
        Effect *e=slot(i);
        if(e->target && !e->marked) return false;
        e->marked=0;
        if(e->d.action==LINK) for(int j=0;j<2;j++) {
            Effect *child=get(e->d.p[j]);
            if(child && child->d.depth>=e->d.depth) return false;
        }
    }
    uint32_t count;
    if(fread(&count,4,1,f)!=1 || count>pool.size) return false;
    while(count--) {
        AreaState *a=malloc(sizeof(*a));
        if(!a) return false;
        a->next=areas; areas=a;
        if(fread(&a->handle,4,1,f)!=1 || typeOf(get(a->handle))!=FX_AREA ||
           fread(a->inside,sizeof(a->inside),1,f)!=1) return false;
    }
    return true;
}
bool effectsRestore(FILE *f) {
    effectsInit();
    if(readEffects(f)) return true;
    effectsExit();
    return false;
}
