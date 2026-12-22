#include "skirmish.h"
#include "engine.h"
#include "cast.h"
#ifdef __3DS__
#include "sector.h"
#include "sheets.h"
#include "ui.h"
#include "language.h"
#endif

enum { BODY=1, RIGHT=4, LEFT=5, CREATURE_LEFT=14, CREATURE_RIGHT=15, BITE=16, SLOTS=18,
       QUEUE=4, BASIC, POWER, RAPID, PRECISE, BREAKER, SPELL, ITEM_USE };
#define ROUND_TIME 3.0f
// A lock gets one complete swing, not a creature's multi-attack round.
#define BASH_TIME 1.5f
#define BASH_REACH 1.25f
enum { DOOR_CUTTING=64 };
#define REACH 1.85f

typedef struct { uint8_t count, sides; } Dice;
typedef struct {
    uint16_t damage;
    Dice dice;
    uint8_t threat, multiplier, range, wield, size, material;
    int8_t dex;
    uint8_t proficiency;
} Weapon;
typedef struct { float hp, attack, armor, damage, save, challenge, level; } Scale;
typedef struct {
    uint16_t xp[50][51];
    float difficulty[4];
    Scale scale[6];
    struct { uint8_t attack[50], ac[50]; } classes[17];
    Weapon base[104];
    Dice bonus[15], monster[58];
    int8_t size[6];
    uint8_t dc[5], chance[9], duration[9];
    char sound[4][7][20];
} Rules;
_Static_assert(sizeof(Rules)==8968,"SKR1 combat table layout");
static Rules rules;
static uint16_t icons[10][22*22];
static struct { uint32_t appearance; uint16_t pixels[32*32]; } portraits[20];
static uint32_t portraitCount;

bool skirmishLoad(FILE *file) {
    char magic[4];
    return fread(magic,4,1,file) && !memcmp(magic,"SKR1",4) && fread(&rules,sizeof rules,1,file) &&
           fread(icons,sizeof icons,1,file) && fread(&portraitCount,4,1,file) &&
           portraitCount<=COUNT(portraits) && fread(portraits,sizeof portraits[0],portraitCount,file)==portraitCount;
}

// Temporary companions reuse recruitment slots (3C-FD takes Mira's slot).
// Both sheets and combat must follow the actual actor, not the slot owner.
const uint16_t *skirmishPortrait(uint32_t appearance) {
    for (uint32_t i=0;i<portraitCount;i++)
        if (portraits[i].appearance==appearance) return portraits[i].pixels;
    return NULL;
}

static int clamp(int x,int lo,int hi) { return x<lo ? lo : x>hi ? hi : x; }
static int roll(int n) { return 1+(int)worldRandom(n); }
static int dice(Dice d) {
    int sum=0;
    for (int i=0;i<d.count;i++) sum+=roll(d.sides);
    return sum;
}
static bool present(uint32_t id) {
    WorldObject *o=worldGet(id);
    return o && !(o->flags&(WF_HIDDEN|WF_DEAD)) && o->hp>0;
}
static bool alive(uint32_t id) {
    return present(id) && world.objects[id].type==W_CREATURE;
}
static bool validTarget(uint32_t id) {
    if (!present(id)) return false;
    WorldObject *o=world.objects+id;
    return o->type==W_CREATURE || ((o->type&(W_DOOR|W_PLACEABLE)) && !(o->flags&WF_OPEN) && worldBashable(o));
}
static bool visible(uint32_t a,uint32_t b) {
    return worldCombatSight(position(a),position(b));
}
// The centre of a closed door is behind its own collision boundary. Approach
// the face on our side; the walkmesh and all other doors still block sight.
static WorldPos approach(WorldPos from,const WorldObject *obj) {
    WorldPos p=obj->pos;
    if (obj->type==W_DOOR) {
        float c=cosf(p.yaw*RAD),s=sinf(p.yaw*RAD);
        float side=copysignf(DOOR_CLEARANCE+.05f,(from.x-p.x)*c+(from.y-p.y)*s);
        p.x+=side*c; p.y+=side*s;
    }
    return p;
}
static bool bit(const uint32_t *bits,int i) { return (bits[i/32]>>(i%32))&1; }
static const Scale *scaling(const WorldObject *o) {
    return &rules.scale[o->combat.balance<COUNT(rules.scale) ? o->combat.balance : 0];
}

// UTCs specify an AutoBalance row, not finalized enemy stats. Store the PC
// level at spawn so levelling the party never rebalances an existing creature.
void skirmishBalance(uint32_t id) {
    WorldObject *o=worldGet(id), *pc=worldGet(W_EXILE);
    if (!pc || !o || o->type!=W_CREATURE || id<W_FIRST || !o->combat.balance || o->combat.scaledLevel) return;
    const Scale *s=scaling(o);
    int level=clamp(pc->level,1,50);
    o->combat.scaledLevel=level;
    int added=(int)(o->maxHP*fmaxf(0,level*s->hp-1));
    o->maxHP+=added;
    if (o->hp>0) o->hp=clamp(o->hp+added,1,o->maxHP);
    o->level=clamp((int)(level*s->level),o->level,50);
    o->member.challenge=fmaxf(1,level+s->challenge);
    for (unsigned i=0;i<3;i++) o->saves[i]+=(int)(level*s->save);
}

typedef struct { uint16_t target, item, spell; uint8_t move, rank; } Order;
typedef struct { Order q[QUEUE]; uint8_t count; bool hold; } Plan;
typedef struct {
    Order order;
    float elapsed, blocked, reach;
    uint16_t automatic, requested, opponent;
    uint8_t swings, index, phase, ammo[2];
    bool active, offhand, ranged, scripted, queued, repeat, hostile, bash;
} Track;
static Track tracks[W_LIMIT];
static struct {
    uint16_t actors[W_LIMIT], enemies[W_LIMIT];
    unsigned count, targets;
    uint32_t focus;
    Plan plan[W_FIRST];
    bool running, pause, engaged;
    float scan, clock, finished, feedback, yaw, boom;
    bool cameraReady;
    int page, row, xp;
    char line[144];
} fight;

static const uint8_t feats[2][3][3]={
    {{28,17,83},{11,91,53},{8,19,81}}, {{29,18,82},{30,92,26},{31,20,77}}
};
#ifdef __3DS__
static const char *moveName(Order order,bool ranged) {
    switch (order.move) {
    case POWER: return ranged ? "Power Blast" : "Power Attack";
    case RAPID: return ranged ? "Rapid Shot" : "Flurry";
    case PRECISE: return ranged ? "Sniper Shot" : "Critical Strike";
    case BREAKER: return "Shield Breaker";
    case ITEM_USE: if (worldGet(order.item)) return world.objects[order.item].name; break;
    case SPELL: {
        const EffectSpell *s=effectsSpell(order.spell);
        if (s && s->name!=UINT32_MAX) return worldText(s->name);
        break;
    }
    }
    return "Attack";
}
#endif

// Build a temporary view only at decision/impact time. Equipment and buffs
// can change inside a combat script, including between two shots in a round.
typedef struct {
    const WorldObject *slot[SLOTS];
    uint32_t feats[12];
    uint32_t id;
    const WorldObject *main, *off;
    int ac, attack, fort, stats[6], form;
} Gear;
static const Weapon fist={FX_BLUNT,{1,4},1,2,0,0,0,0,-1,0};
static const Weapon *weapon(const WorldObject *item) {
    return item && item->baseItem<COUNT(rules.base) ? rules.base+item->baseItem : &fist;
}
static bool ranged(const WorldObject *it) { return it && (it->member.flags&MF_RANGED); }
static bool feat(const Gear *g,int n) { return bit(g->feats,n); }
static int rank(const Gear *g,int start,int count) {
    for (int n=count;n>0;n--) if (feat(g,start+n-1)) return n;
    return 0;
}
static int training(const Gear *g,int move) {
    if (move==BREAKER) return !g->main && feat(g,220);
    for (int i=2;i>=0;i--) if (feat(g,feats[ranged(g->main)][move-POWER][i])) return i+1;
    return 0;
}
static bool applicable(const Gear *g,int slot,const WorldObject *hand) {
    const WorldObject *it=g->slot[slot];
    return it && (it==hand || (it!=g->main && it!=g->off));
}
static int bonus(const Gear *g,const WorldObject *hand,int type,int sub) {
    int n=0;
    for (int i=0;i<SLOTS;i++) if (applicable(g,i,hand)) {
        const CombatObject *c=&g->slot[i]->combat;
        for (unsigned j=0;j<COUNT(c->bonus);j++) {
            CombatBonus b=c->bonus[j];
            if (b.type!=type) continue;
            if (type==24) {
                if ((b.sub|(b.param<<8))&(1<<sub)) return 1;
            } else if (sub<0 || sub==b.sub) n+=type==28 || type==31 ? 1 : b.cost*(type==38 ? b.param : 1);
        }
    }
    return n;
}
static int dueling(const Gear *g) { return !g->off && weapon(g->main)->wield<5 ? rank(g,113,3) : 0; }
static Gear equipped(uint32_t id,uint32_t versus) {
    WorldObject *o=world.objects+id;
    Gear g={.id=id,.ac=10,.fort=o->saves[0]};
    if (o->type!=W_CREATURE) return g;
    memcpy(g.feats,o->feats,sizeof g.feats);
    for (int a=0;a<6;a++) g.stats[a]=o->stats[a]+effectsModifier(id,FX_ABILITY,a,versus);
    for (uint32_t i=W_FIRST;i<world.count;i++) {
        const WorldObject *it=world.objects+i;
        if (it->type!=W_ITEM || it->owner!=id || (unsigned)it->slot>=SLOTS || it->flags&WF_DESTROYED) continue;
        g.slot[it->slot]=it;
        g.ac+=it->member.ac; g.fort+=it->member.saves[0];
        for (unsigned k=0;k<COUNT(g.feats);k++) g.feats[k]|=it->feats[k];
        for (int a=0;a<6;a++) g.stats[a]+=it->member.stats[a];
    }
    for (int a=0;a<6;a++) g.stats[a]=g.stats[a]/2-5;
    g.main=g.slot[RIGHT]; g.off=g.slot[LEFT];
    if (!g.main) g.main=g.slot[CREATURE_RIGHT] ? g.slot[CREATURE_RIGHT] : g.slot[BITE];
    if (!g.main) { g.main=g.off ? g.off : g.slot[CREATURE_LEFT]; g.off=NULL; }
    if (weapon(g.main)->wield==3) g.off=g.main;
    if ((unsigned)o->size<COUNT(rules.size)) {
        g.ac+=rules.size[o->size]; g.attack+=rules.size[o->size];
    }
    // AutoBalance adds to class attack and defense; it does not replace them.
    for (unsigned i=0;i<3;i++) {
        int c=o->classes[i],lv=o->levels[i];
        if ((unsigned)c>=COUNT(rules.classes) || !lv) continue;
        lv=clamp(lv,1,50)-1;
        g.attack+=rules.classes[c].attack[lv]; g.ac+=rules.classes[c].ac[lv];
    }
    if (o->combat.scaledLevel) {
        const Scale *s=scaling(o);
        float attack=s->attack*o->combat.scaledLevel,armor=s->armor*o->combat.scaledLevel;
        g.attack+=s->attack<1 ? (int)ceilf(attack)-1 : (int)attack;
        g.ac+=o->combat.balance==2 || o->combat.balance==4 ? (int)ceilf(armor)-1 : (int)armor;
    }
    int dex=g.stats[1],limit=weapon(g.slot[BODY])->dex;
    if (limit>=0) dex=clamp(dex,-5,limit+bonus(&g,g.main,68,-1));
    if (dex>0 && effectsDebilitated(id)) dex=0;
    g.ac+=dex+dueling(&g)+o->combat.naturalAC+effectsModifier(id,FX_AC,-1,versus);
    if (weapon(g.main)->proficiency==43) {
        g.form=effectsForm(id);
        bool current=area.actors[id].attack==versus;
        switch (g.form) {
        case 258: g.attack++; if (!current) g.ac+=3; break;
        case 260: if (current) g.ac+=2; break;
        case 261: g.ac+=current ? 3 : -2; break;
        case 262: g.attack+=2; if (current) g.ac-=5; break;
        case 263: g.attack++; g.ac++; break;
        case 264: g.ac-=current ? 2 : 4; break;
        }
    }
    g.fort+=g.stats[2]+effectsModifier(id,FX_SAVE,1,versus);
    const Track *t=&tracks[id];
    if (t->swings && t->order.move==PRECISE) g.ac-=5;
    if (t->swings && t->order.move==RAPID) g.ac-=(3-t->order.rank)*(t->ranged ? 2 : 1);
    return g;
}

static void violation(uint32_t id,int flags) {
    int denied=game.forfeitFlags&flags;
    if (denied && membersInParty(id)) game.lastViolation=denied&-denied;
}
static void equipmentViolation(const Gear *g) {
    if (!game.forfeitFlags) return;
    int flags=g->slot[BODY] && g->slot[BODY]->member.ac>0 ? 16 : 0;
    for (int n=RIGHT;n<=LEFT;n++) {
        const WorldObject *it=g->slot[n];
        if (!it) continue;
        flags|=4;
        if (strcasecmp(it->tag,"pl_sword")) flags|=8;
        if (ranged(it)) flags|=32;
        if (weapon(it)->proficiency==43) flags|=64;
    }
    violation(g->id,flags);
}
static int alignment(const WorldObject *o) { return o->alignment>60 ? 2 : o->alignment<40 ? 3 : 1; }
static int accuracy(const Gear *a,const Gear *b,const WorldObject *hand,Order order,bool off) {
    const WorldObject *victim=world.objects+b->id;
    const Weapon *w=weapon(hand);
    bool blaster=ranged(hand),saber=w->proficiency==43;
    int stat=blaster ? a->stats[1] : a->stats[0];
    if (!blaster && (feat(a,194) || (saber && feat(a,193))) && stat<a->stats[1]) stat=a->stats[1];
    int atk=a->attack+stat+dueling(a)+effectsModifier(a->id,FX_ATTACK,off ? 2 : 1,b->id);
    // The PC attack roll does not apply the legacy ToHitPenalty on creature
    // hides in addition to their Dexterity penalty (e.g. -4 DEX mod on Peragus).
    atk+=bonus(a,hand,5,-1)+bonus(a,hand,38,-1)+bonus(a,hand,40,victim->race)-bonus(a,hand,8,-1);
    if (w->proficiency>=39 && w->proficiency<=44) atk+=feat(a,w->proficiency-7);
    if (w->proficiency && !feat(a,w->proficiency) && !feat(a,93)) atk-=4;
    if (saber) atk+=rank(a,156,3);
    if (a->form==259 && weapon(b->main)->proficiency==43) atk+=3;
    if (blaster) atk+=rank(a,126,8);
    if (a->off) {
        int dual=feat(a,85) ? 3 : feat(a,9) ? 2 : feat(a,3);
        int mastery=rank(a,159,3);
        atk-=dual ? 8-2*dual : off ? 10 : 6;
        if (!off && (a->off==a->main || weapon(a->off)->size<3)) atk+=2;
        atk+=off ? mastery==3 : clamp(mastery,0,2);
    }
    if (worldDistance(position(a->id),victim->pos)<3) {
        if (blaster) atk+=rank(a,139,2);
        else if (ranged(b->main)) atk+=6-2*rank(b,139,2);
    }
    if (order.move==POWER) atk-=3;
    if (order.move==RAPID) atk-=2*(3-order.rank);
    if (membersInParty(a->id)) for (unsigned i=0;i<world.partySize;i++) {
        uint32_t id=world.party[i];
        if (id!=a->id && alive(id) && area.actors[id].attack==b->id) { atk+=2*rank(a,190,3); break; }
    }
    return atk;
}
static bool saves(const Gear *b,int dc) {
    int die=roll(20);
    return die==20 || (die!=1 && die+b->fort>=dc);
}
static bool hits(int die,int attack,int ac) { return die==20 || (die!=1 && die+attack>=ac); }
static void animation(uint32_t id,int clip,float speed) {
    if (hooks.animate) hooks.animate(id,clip,speed,0);
}
static void sound(const char *ref) {
    if (hooks.audio && *ref) hooks.audio(413,0,ref);
}

// SKR1 predates the ammunition column. Keep the PC baseitems.2da mapping
// here so installed campaigns can use ammunitiontypes.2da sounds unchanged.
enum { BLASTER, ION, DISRUPTOR, SONIC };
static unsigned ammunition(const WorldObject *gun) {
    switch (gun->baseItem) {
        case 15: case 18: case 19: return ION; // Bowcasters share ion audio.
        case 16: case 21: case 24: return DISRUPTOR;
        case 17: case 22: return SONIC;
        default: return BLASTER;
    }
}
static const char *discharge(const Track *t) {
    static const char *const normal[]={"cb_sh_blast1","cb_sh_medbl1","cb_sh_hvybl1","cb_sh_sonbl1"};
    unsigned ammo=t->ammo[t->offhand && t->index+1==t->swings];
    if (t->order.move==POWER) return ammo==SONIC ? "cb_sh_pwrblast2" : "cb_sh_pwrblast1";
    return normal[ammo];
}
static const char *impact(const WorldObject *gun,int material) {
    static const char *const hits[][3]={
        {"cb_ht_blastarm1","cb_ht_blastleth1","cb_ht_blastmetal"},
        {"cb_ht_medblarm1","cb_ht_medblleth1","cb_ht_medblmetal"},
        {"cb_ht_hvyblarm1","cb_ht_hvyblleth1","cb_ht_hvyblmetal"}
    };
    unsigned ammo=ammunition(gun);
    return hits[ammo==SONIC ? DISRUPTOR : ammo][material-3];
}
static int damageBonus(int cost) {
    if ((unsigned)cost>=COUNT(rules.bonus)) return 0;
    return cost<6 ? cost : dice(rules.bonus[cost]);
}
static void onHit(uint32_t source,const Gear *b,CombatBonus prop) {
    if (prop.cost>=COUNT(rules.dc) || !alive(b->id)) return;
    if (prop.sub<=5 && (prop.param>=COUNT(rules.chance) || roll(100)>rules.chance[prop.param])) return;
    if (saves(b,rules.dc[prop.cost])) return;
    if (prop.sub==6 || prop.sub==7 || prop.sub==10) {
        // Use the effect constructors so immunities, durations, and delayed
        // poison damage have the same semantics as scripted attacks.
        NcsValue args[2]={{.type='i',.i=prop.param},{.type='i',.i=1}},e={.type='e'},result;
        int action=prop.sub==6 ? 446 : prop.sub==7 ? 250 : 133;
        if (effectsAction(source,action,args,prop.sub==6 ? 2 : prop.sub==7 ? 1 : 0,&e)) {
            NcsValue apply[]={{.type='i',.i=prop.sub==6 ? 1 : prop.sub==7 ? 2 : 0},e,
                              {.type='o',.o=b->id},{.type='f',.f=60}};
            effectsAction(source,220,apply,4,&result);
        }
        return;
    }
    int fx=0;
    switch (prop.sub) {
    case 0: fx=FX_SLEEP; break;
    case 1: fx=FX_STUN; break;
    case 2: fx=FX_PARALYZE; break;
    case 5: fx=FX_SLOW; break;
    case 11: fx=FX_KNOCKDOWN; break;
    default: return;
    }
    effectsCondition(source,b->id,fx,prop.sub==11 ? ROUND_TIME : rules.duration[prop.param]*ROUND_TIME);
}
static int weaponDamage(const Gear *a,const Gear *b,const WorldObject *hand,Order order,bool off,bool critical) {
    const Weapon *w=weapon(hand);
    WorldObject *attacker=world.objects+a->id,*victim=world.objects+b->id;
    bool gun=ranged(hand);
    Dice base=w->dice;
    int damage[13]={0}, extra=0,echani=0;
    // DamagePenalty affects the item description, not the PC combat roll.
    int flat=bonus(a,hand,5,-1)+2*rank(a,153,3);
    if (w->proficiency>=39 && w->proficiency<=44 && feat(a,w->proficiency+7)) flat+=2;
    if (!gun) {
        int str=a->stats[0];
        flat+=str<0 ? str : off ? str/2 : hand && (hand->member.flags&MF_TWO_HANDED) ? str*3/2 : str;
        flat+=2*rank(a,172,3);
    } else {
        static const uint8_t precise[]={0,1,2,4,6,8};
        flat+=precise[rank(a,240,5)];
    }
    if (!hand) {
        echani=rank(a,209,3);
        extra+=dice((Dice){rank(a,212,8)+echani,4});
        damage[7]+=dice((Dice){rank(a,221,3),6});
    }
    if (order.move==POWER) flat+=order.rank==3 ? 12 : order.rank==2 ? 7 : 3;
    for (int i=0;i<SLOTS;i++) if (applicable(a,i,hand)) {
        const CombatObject *c=&a->slot[i]->combat;
        for (unsigned j=0;j<COUNT(c->bonus);j++) {
            CombatBonus p=c->bonus[j];
            if (p.type==51 && p.cost<COUNT(rules.monster)) base=rules.monster[p.cost];
            if (p.type==49 && critical) extra+=damageBonus(p.cost);
            if (p.type==11 && p.sub<COUNT(damage))
                for (int k=0;k<p.param;k++) damage[p.sub]+=damageBonus(p.cost);
            if (p.param<COUNT(damage) && ((p.type==13 && p.sub==victim->race) ||
                (p.type==12 && p.sub==alignment(victim)))) damage[p.param]+=damageBonus(p.cost);
        }
    }
    int type=w->damage ? w->damage : FX_BLUNT;
    if (hand && hand->baseItem>=81 && hand->baseItem<=83) type=hand->baseItem==82 ? FX_PIERCE : FX_SLASH;
    if (a->form==259) flat+=3;
    int times=critical ? w->multiplier+(order.move==POWER)+(a->form==262) : 1;
    int total=0;
    int baseMult=1;
    if (attacker->combat.scaledLevel)
        baseMult=clamp((int)ceilf((attacker->combat.scaledLevel-1)*scaling(attacker)->damage),1,INT32_MAX);
    if (!bonus(a,hand,31,-1)) for (int i=0;i<times;i++) total+=dice(base)*baseMult+flat;
    if (victim->type==W_CREATURE && worldDistance(attacker->pos,victim->pos)<10 &&
        (effectsDebilitated(b->id) || cosf((bearing(victim->pos,attacker->pos)-victim->pos.yaw)*RAD)<0) &&
        !bonus(b,b->main,24,0)) extra+=dice((Dice){rank(a,60,10),6});
    total+=extra+effectsModifier(a->id,FX_DAMAGE,type,b->id);
    float mult=1;
    if (membersInParty(b->id) && !membersInParty(a->id)) mult=rules.difficulty[clamp(world.difficulty,0,3)];
    for (unsigned i=0;i<COUNT(damage);i++) if ((1<<i)==type) { total+=damage[i]; damage[i]=0; }
    if (total>20 && feat(b,123)) total-=total/10;
    int lost=0;
    if (total>0) lost=effectsDamage(a->id,b->id,clamp((int)(total*mult),1,65535),type,0);
    for (unsigned i=0;i<COUNT(damage) && present(b->id);i++) if (damage[i])
        lost+=effectsDamage(a->id,b->id,clamp((int)(damage[i]*mult),1,65535),1<<i,0);
    if (!alive(b->id)) return lost;
    if (order.move==PRECISE && !saves(b,attacker->level+a->stats[gun ? 3 : 0])) effectsCondition(a->id,b->id,FX_STUN,6);
    if (order.move==POWER && critical && !saves(b,attacker->level+2*a->stats[gun ? 1 : 0]) &&
        effectsCondition(a->id,b->id,FX_KNOCKDOWN,ROUND_TIME)) {
        float away=bearing(attacker->pos,victim->pos)*RAD;
        WorldPos to=victim->pos;
        to.x+=1.5f*cosf(away); to.y+=1.5f*sinf(away);
        worldMove(b->id,&victim->pos,to,1.5f);
    }
    int arm=hand ? 0 : rank(a,221,3);
    if (arm && roll(100)<=5+5*arm && !saves(b,15+attacker->level)) effectsCondition(a->id,b->id,FX_SLOW,6);
    if (echani && roll(100)<=5+5*echani && !saves(b,15+attacker->level)) effectsCondition(a->id,b->id,FX_KNOCKDOWN,ROUND_TIME);
    if (hand) for (unsigned j=0;j<COUNT(hand->combat.bonus);j++) {
        CombatBonus p=hand->combat.bonus[j];
        if (p.type==32) onHit(a->id,b,p);
    }
    return lost;
}

static void strike(uint32_t id,Track *t) {
    uint32_t target=t->order.target;
    Gear a=equipped(id,target),b=equipped(target,id);
    bool off=t->offhand && t->index+1==t->swings;
    const WorldObject *hand=off ? a.off : a.main;
    const Weapon *w=weapon(hand);
    ActorState *state=&area.actors[id];
    world.lastWeapon=hand ? (uint32_t)(hand-world.objects) : W_INVALID;
    world.lastAttacker=id;
    WorldObject *victim=world.objects+target;
    if (t->bash && victim->type==W_DOOR) {
        worldEvent(target,WE_ATTACK,id);
        if (!world.combat || !alive(id) || state->attack!=target || !validTarget(target) || !(victim->flags&WF_LOCKED)) return;
    }
    int attack=accuracy(&a,&b,hand,t->order,off),die=roll(20),lost=0;
    int defense=b.ac+bonus(&b,b.main,4,world.objects[id].race)+bonus(&b,b.main,2,alignment(world.objects+id));
    if (w->damage) defense+=bonus(&b,b.main,3,__builtin_ctz(w->damage));
    bool certain=t->bash || effectsHas(id,FX_ASSURED_HIT);
    int miss=effectsModifier(id,FX_MISS,-1,target)+effectsModifier(target,FX_CONCEAL,-1,id);
    bool hit=certain || (hits(die,attack,defense) && (miss<=0 || roll(100)>miss));
    int deflect=0;
    if (hit && !certain && ranged(hand) && w->damage==FX_ENERGY && alive(target) && !effectsDebilitated(target) &&
        ((feat(&b,55) && weapon(b.main)->proficiency==43) || effectsHas(target,FX_DEFLECT))) {
        int mod=feat(&b,24) ? 6 : feat(&b,1) ? 3 : 0;
        mod+=bonus(&b,b.main,55,-1)-bonus(&b,b.main,56,-1)+effectsModifier(target,FX_DEFLECTION,-1,id);
        if (feat(&b,168)) mod+=(world.objects[target].level+1)/2;
        mod+=b.form==259 ? -5 : b.form==260 ? 4 : b.form==261 ? -4 : b.form==262 ? 2 : b.form==263;
        deflect=roll(20)+b.attack+b.stats[1]+mod-2*rank(&a,240,5)-die-attack;
        if (deflect>0) hit=false;
    }
    int threat=w->threat*(1+(t->order.move==PRECISE ? t->order.rank : 0)+(bonus(&a,hand,28,-1)>0));
    threat+=(a.form==261)-(a.form==260);
    bool crit=hit && die>20-threat && !bonus(&b,b.main,24,8) && hits(roll(20),attack+4*(a.form==264),defense);
    state->attackResult=deflect>0 ? 9 : !hit ? 4 : crit ? 2 : certain ? 3 : 1;
    state->damage=0;
    if (state->fake || area.actors[target].fake) {
        if (alive(target)) animation(target,CAST_DEFLECT,1);
        return;
    }
    if (hit) {
        if (t->order.move==BREAKER) effectsCondition(id,target,FX_SHIELD,0);
        lost=weaponDamage(&a,&b,hand,t->order,off,crit);
        state->damage=lost;
        if (alive(target) && !effectsDebilitated(target)) animation(target,CAST_HIT,1);
        int hitSound=world.objects[target].race==5 ? 5 : b.slot[BODY] ? 3 : 4;
        sound(ranged(hand) ? impact(hand,hitSound) : rules.sound[w->material][hitSound]);
    } else if (alive(target)) {
        animation(target,deflect>0 ? CAST_DEFLECT : CAST_DODGE,1);
        if (deflect>0) {
            sound("cb_pa_blast1");
            if (deflect>=10) {
#ifdef __3DS__
                castShot(target,id,.22f,0xff4840ff);
#endif
                effectsDamage(target,id,dice(w->dice),FX_ENERGY,0);
            }
        }
    }
#ifdef __3DS__
    if (membersInParty(id) || membersInParty(target)) {
        const char *result=languageText(deflect>0 ? "Deflected" : !hit ? "Miss" : crit ? "Critical" : "Hit");
        const char *from=languageText(world.objects[id].name), *to=languageText(world.objects[target].name);
        if (hit) snprintf(fight.line,sizeof fight.line,"%s -%d : %s > %s",result,lost,from,to);
        else snprintf(fight.line,sizeof fight.line,"%s : %s > %s",result,from,to);
        fight.feedback=2;
    }
#endif
}

static Plan *plan(uint32_t id) { return id<W_FIRST && membersInParty(id) ? &fight.plan[id] : NULL; }
static void removeOrder(Plan *p,int n) {
    p->count--;
    if (n<p->count) memmove(p->q+n,p->q+n+1,(p->count-n)*sizeof(Order));
}
static int itemUses(const WorldObject *it) {
    if (!it || it->type!=W_ITEM || !it->stack) return 0;
    int cost=it->combat.chargeCost;
    if (cost==1) return it->stack;
    if (cost==7 || cost==13) return INT32_MAX;
    if (cost>=2 && cost<=6) return (it->combat.charges+(it->stack-1)*it->combat.capacity)/(7-cost);
    return 0;
}
int skirmishItemSpell(uint32_t id) {
    WorldObject *it=worldGet(id);
    return itemUses(it) && effectsSpell(it->combat.spell) ? it->combat.spell : -1;
}
static bool usableBy(uint32_t id,const WorldObject *it) {
    if (!it || it->type!=W_ITEM || it->slot>=SLOTS) return false;
    if (it->owner!=id && !(it->slot<0 && membersInParty(id) && membersInParty(it->owner))) return false;
    if (it->slot<0 && it->member.slots) return false;
    bool droid=world.objects[id].race==5;
    return !(it->member.flags&(droid ? MF_HUMAN : MF_DROID)) && it->baseItem!=(droid ? 55u : 56u);
}
static bool known(uint32_t actor,int spell) {
    const EffectSpell *s=effectsSpell(spell);
    const PlotRow *row=plotRow(P_SPELLS,spell);
    return s && !s->passive && row && *row->label && (unsigned)spell<384 && bit(world.objects[actor].spells,spell);
}
static bool available(uint32_t id,Order o,bool reserve) {
    if (!alive(id) || !validTarget(o.target)) return false;
    if (alive(o.target) && !worldCanEngage(id,o.target)) return false;
    if (o.move==ITEM_USE) {
        WorldObject *it=worldGet(o.item);
        if (!usableBy(id,it) || skirmishItemSpell(o.item)!=o.spell) return false;
        int uses=itemUses(it);
        if (reserve) for (unsigned i=0;i<world.partySize;i++) {
            uint32_t ally=world.party[i];
            const Plan *p=plan(ally);
            if (p) for (int j=0;j<p->count;j++) uses-=p->q[j].item==o.item;
        }
        return uses>0;
    }
    if (o.move==SPELL) {
        if (!known(id,o.spell)) return false;
        int fp=world.objects[id].fp;
        const Plan *p=plan(id);
        if (reserve && p) for (int j=0;j<p->count;j++) if (p->q[j].move==SPELL)
            fp-=effectsCost(id,p->q[j].spell);
        return fp>=effectsCost(id,o.spell);
    }
    return true;
}
static bool invoke(uint32_t id,Order o) {
    if (!available(id,o,false)) return false;
    if (o.move==SPELL) {
        violation(id,1);
        return effectsCast(id,o.spell,o.target);
    }
    WorldObject *it=worldGet(o.item);
    violation(id,2|((it->baseItem==46 || it->baseItem==75) ? 0 : 128));
    if (!effectsCastItem(id,o.item,o.spell,o.target,position(o.target))) return false;
    if (!worldGet(o.item)) return true;
    int cost=it->combat.chargeCost;
    if (cost>=2 && cost<=6) {
        it->combat.charges-=7-cost;
        if (it->combat.charges) return true;
    } else if (cost!=1) return true;
    if (it->stack>1) { it->stack--; it->combat.charges=it->combat.capacity; }
    else worldDestroy(o.item);
    return true;
}
static bool enqueue(uint32_t id,Order o) {
    Plan *p=plan(id);
    if (!p || p->count==QUEUE || !available(id,o,true)) return false;
    p->q[p->count++]=o; p->hold=false;
    return true;
}
bool skirmishUse(uint32_t actor,uint32_t item,uint32_t target) {
    int spell=skirmishItemSpell(item);
    if (spell<0 || !validTarget(target)) return false;
    Order o={.target=target,.move=ITEM_USE,.item=item,.spell=spell};
    return world.combat ? enqueue(actor,o) : invoke(actor,o);
}
bool skirmishCast(uint32_t actor,int spell,uint32_t target) {
    if ((unsigned)spell>=384 || !validTarget(target)) return false;
    Order o={.target=target,.move=SPELL,.spell=spell};
    return world.combat ? enqueue(actor,o) : invoke(actor,o);
}

void skirmishKill(uint32_t source,uint32_t target) {
    WorldObject *o=worldGet(target);
    if (!o) return;
    fight.scan=0;
    if (o->type&(W_PLACEABLE|W_DOOR)) {
        if (worldBashable(o)) {
            worldLock(target,false);
            if (o->type==W_DOOR) worldDoor(target,true);
        }
        return;
    }
    if (o->type!=W_CREATURE || partySide(target)) return;
    if (o->member.gold>0) {
        uint32_t credits=worldSpawn("g_i_credits005",W_ITEM,o->pos,target,1);
        WorldObject *it=worldGet(credits);
        if (it) { it->stack=o->member.gold; o->member.gold=0; }
    }
    bool loot=false;
    for (uint32_t i=W_FIRST;i<world.count;i++) {
        WorldObject *it=worldGet(i);
        if (!it || it->type!=W_ITEM || it->owner!=target || it->combat.noDrop) continue;
        it->slot=-1; loot=true;
    }
    flag(o,WF_INVENTORY,loot);
    if (loot) flag(o,WF_USABLE,true);
    if (partySide(source) && o->member.challenge>0 && !area.actors[target].fake) {
        int level=clamp(world.objects[W_EXILE].level,1,50);
        int xp=rules.xp[level-1][clamp((int)o->member.challenge,0,50)];
        worldReward(xp,0);
        fight.xp+=xp;
    }
    uint32_t encounter=area.actors[target].encounter;
    if (worldGet(encounter)) {
        for (uint32_t i=W_FIRST;i<world.count;i++)
            if (i!=target && area.actors[i].encounter==encounter && alive(i)) return;
        worldEvent(encounter,WE_EXHAUST,source);
    }
}

static void enroll(uint32_t id) {
    if (!alive(id) || tracks[id].active) return;
    tracks[id].active=true;
    fight.actors[fight.count++]=id;
}
void skirmishFeat(uint32_t actor,uint32_t target,int featId) {
    if (!alive(actor) || !validTarget(target) || actor==target) return;
    worldAttack(actor,target);
    if (!world.combat || area.actors[actor].attack!=target) return;
    enroll(actor);
    tracks[actor].requested=featId;
    fight.scan=0;
}
static bool hostile(uint32_t a,uint32_t b) {
    return worldReputation(a,b)<=10 || worldReputation(b,a)<=10;
}
static bool partyEnemy(uint32_t id) {
    if (!validTarget(id) || partySide(id)) return false;
    for (unsigned j=0;j<world.partySize;j++) {
        uint32_t ally=world.party[j];
        if (!alive(ally)) continue;
        if (area.actors[ally].attack==id || area.actors[id].attack==ally) return true;
    }
    for (unsigned j=0;j<COUNT(world.puppets);j++) {
        uint32_t ally=world.puppets[j];
        if (alive(ally) && (area.actors[ally].attack==id || area.actors[id].attack==ally)) return true;
    }
    return false;
}
static uint32_t closestParty(uint32_t actor) {
    float distance=ENCOUNTER_RANGE;
    uint32_t best=0;
    for (unsigned i=0;i<world.partySize;i++) {
        uint32_t id=world.party[i];
        if (!alive(id) || !hostile(actor,id)) continue;
        float d=worldDistance(position(actor),position(id));
        if (d>=distance || !visible(actor,id)) continue;
        if (effectsHas(id,FX_INVISIBLE) && !effectsHas(actor,FX_TRUE_SEEING) && !effectsHas(actor,FX_SEE_INVISIBLE)) continue;
        best=id; distance=d;
    }
    return best;
}
static void automatic(uint32_t id,uint32_t target) {
    worldAttack(id,target);
    if (area.actors[id].attack==target) tracks[id].automatic=target;
}
static void updateTargets(void) {
    fight.scan=.20f;
    fight.targets=0;
    bool involved=false,interactive=false;
    uint32_t pc=worldPC();
    for (uint32_t id=W_EXILE;id<world.count;id++) {
        ActorState *state=&area.actors[id];
        bool ally=partySide(id);
        if (!alive(id)) { state->attack=0; continue; }
        if (!validTarget(state->attack)) state->attack=0;
        if (state->attack!=tracks[id].automatic) tracks[id].automatic=0;
        Track *t=&tracks[id];
        if (state->attack && alive(state->attack)) {
            bool pursuing=t->opponent==state->attack && t->hostile;
            if ((pursuing && (!hostile(id,state->attack) || worldDistance(position(id),position(state->attack))>35)) ||
                !worldCanEngage(id,state->attack)) {
                state->attack=t->automatic=t->requested=0;
                clearRoundAction(state);
            }
        }
        if (!state->attack && !ally && !state->fake && !state->noCommand && !worldFrozen() && !world.inDialog) {
            uint32_t target=(world.objects[id].flags&WF_PERCEIVED) ? closestParty(id) : 0;
            if (!target) for (unsigned j=0;j<world.partySize;j++) {
                uint32_t attacker=world.party[j];
                if (area.actors[attacker].attack==id && alive(attacker) && hostile(id,attacker)) {
                    target=attacker;
                    break;
                }
            }
            if (target) automatic(id,target);
        }
        if (!state->attack) continue;
        enroll(id);
        if (ally || partySide(state->attack)) {
            involved=true;
            if (!state->fake && (hostile(id,state->attack) || !alive(state->attack))) interactive=true;
            if (ally && !membersInParty(state->attack)) enroll(state->attack);
        }
    }
    if (involved) {
        for (uint32_t id=W_EXILE;id<world.count;id++) if (partyEnemy(id)) fight.enemies[fight.targets++]=id;
        if (!partyEnemy(fight.focus)) {
            uint32_t target=area.actors[pc].attack;
            fight.focus=partyEnemy(target) ? target : fight.targets ? fight.enemies[0] : 0;
        }
        for (unsigned i=0;i<world.partySize;i++) {
            uint32_t id=world.party[i];
            if (!alive(id)) continue;
            enroll(id);
            const Plan *p=plan(id);
            if (area.actors[id].attack || !p || p->hold || worldFrozen() || world.inDialog ||
                area.actors[id].noCommand || (id!=pc && (world.solo || world.members.partyAI==2))) continue;
            uint32_t best=0;
            float closest=32;
            for (unsigned j=0;j<fight.targets;j++) {
                uint32_t enemy=fight.enemies[j];
                if (!alive(enemy) || !hostile(id,enemy) || (id!=pc && world.members.partyAI==1 && area.actors[enemy].attack!=id)) continue;
                float d=worldDistance(position(id),position(enemy));
                if (d<closest && visible(id,enemy)) { closest=d; best=enemy; }
            }
            if (best) automatic(id,best);
        }
        for (unsigned j=0;j<COUNT(world.puppets);j++) {
            uint32_t id=world.puppets[j],owner=world.puppetOwner[j];
            if (!alive(id) || !alive(owner) || area.actors[id].attack || area.actors[id].noCommand ||
                worldFrozen() || world.inDialog || world.members.partyAI==2) continue;
            uint32_t target=area.actors[owner].attack;
            if (alive(target) && hostile(owner,target)) {
                enroll(id);
                automatic(id,target);
            }
        }
    }
    if (!fight.engaged && interactive && fight.targets && !worldFrozen() && !world.inDialog) {
        fight.engaged=true;
        fight.pause=alive(fight.focus) && hostile(pc,fight.focus) && !area.actors[pc].noCommand;
    }
}
uint32_t skirmishTarget(void) { return world.combat && partyEnemy(fight.focus) ? fight.focus : W_INVALID; }
void skirmishStart(uint32_t attacker,uint32_t target) {
    if (!world.combat) return;
    fight.running=true;
    enroll(attacker);
    if (membersInParty(attacker)) fight.focus=target;
    else if (membersInParty(target)) fight.focus=attacker;
    updateTargets();
}
bool skirmishEngaged(void) { return world.combat && fight.running && fight.engaged; }
bool skirmishPaused(void) {
    return world.combat && fight.running && !worldFrozen() && !world.inDialog && (fight.pause || fight.page);
}
void skirmishExit(void) {
    for (unsigned i=0;i<fight.count;i++) {
        uint32_t id=fight.actors[i];
        tracks[id]=(Track){0};
        area.actors[id].attack=0;
        clearRoundAction(&area.actors[id]);
    }
    memset(&fight,0,sizeof fight);
    world.combat=false;
}

static Order choose(uint32_t id,uint32_t target,const Gear *g) {
    Track *t=tracks+id;
    Order o={.move=BASIC,.target=target};
    if (t->requested) {
        for (int move=POWER;move<=PRECISE;move++) for (int n=0;n<3;n++) {
            if (feats[ranged(g->main)][move-POWER][n]==t->requested) { o.move=move; o.rank=n+1; }
        }
        if (t->requested==220) { o.move=BREAKER; o.rank=1; }
        return o;
    }
    const WorldObject *a=world.objects+id;
    if (id==worldPC() || !alive(target) || !hostile(id,target) || area.actors[id].fake || area.actors[id].noCommand) return o;
    if (roll(100)<=35+5*a->ai) {
        int choice=-1,score=0;
        for (int i=0;i<384;i++) if (bit(a->spells,i) && known(id,i)) {
            const EffectSpell *s=effectsSpell(i);
            int cost=effectsCost(id,i);
            if (cost>a->fp || !s->category) continue;
            bool heal=(s->category&0x40) && a->hp*2<a->maxHP;
            if (!heal && !s->hostile) continue;
            int value=cost+(heal ? 50 : 0)+roll(6);
            if (value>score) { score=value; choice=i; }
        }
        if (choice>=0) return (Order){.target=effectsSpell(choice)->hostile ? target : id,.spell=choice,.move=SPELL};
    }
    if (roll(100)<=50+5*a->ai) {
        int first=worldRandom(3);
        for (int n=0;n<3;n++) {
            int move=POWER+(first+n)%3,trained=training(g,move);
            if (trained) return (Order){.target=target,.move=move,.rank=trained};
        }
    }
    return o;
}

static bool prepare(uint32_t id,Track *t) {
    uint32_t attack=area.actors[id].attack;
    Plan *p=plan(id);
    while (p && p->count && !available(id,p->q[0],false)) removeOrder(p,0);
    bool queued=p && p->count && !t->requested && !t->scripted;
    if (!queued && !validTarget(attack)) return false;
    Gear g=equipped(id,attack);
    Order o=queued ? p->q[0] : choose(id,attack,&g);
    t->ranged=ranged(g.main);
    if (t->ranged && o.move<SPELL) {
        t->ammo[0]=ammunition(g.main);
        t->ammo[1]=g.off ? ammunition(g.off) : t->ammo[0];
    }
    const WorldObject *victim=world.objects+o.target;
    t->bash=o.move<SPELL && victim->type!=W_CREATURE && (victim->flags&WF_LOCKED);
    t->reach=t->ranged ? weapon(g.main)->range : t->bash ? BASH_REACH : REACH;
    if (o.move>=SPELL) {
        const EffectSpell *s=effectsSpell(o.spell);
        t->reach=fmaxf(REACH,s->range);
    } else if (o.move!=BASIC && !t->requested) {
        o.rank=training(&g,o.move);
        if (!o.rank) o.move=BASIC;
    }
    if (queued && o.target!=id && attack!=o.target && (o.move<SPELL || effectsSpell(o.spell)->hostile)) {
        worldAttack(id,o.target);
        if (!world.combat || !alive(id) || !validTarget(o.target) || area.actors[id].attack!=o.target) return false;
        t->opponent=area.actors[id].attack;
        t->repeat=false;
        t->automatic=hostile(id,o.target) ? o.target : 0;
    }
    t->hostile=hostile(id,t->opponent);
    t->queued=queued;
    t->order=o;
    t->elapsed=0;
    t->phase=0;
    t->blocked=0;
    return true;
}
static void startRound(uint32_t id,Track *t) {
    Plan *p=plan(id);
    Order o=t->order;
    Gear g=equipped(id,o.target);
    equipmentViolation(&g);
    if (p && p->count && t->queued) removeOrder(p,0);
    t->queued=false;
    t->requested=0;
    t->offhand=o.move<SPELL && g.off && (!t->bash || (bit(g.off->member.properties,DOOR_CUTTING) &&
        !bit(g.main->member.properties,DOOR_CUTTING)));
    t->swings=1;
    t->index=0;
    if (o.move<SPELL && !t->bash) {
        int extra=effectsModifier(id,FX_ATTACKS,-1,o.target);
        t->swings=clamp(1+t->offhand+(o.move==RAPID)+(g.form==264)+extra,1,5);
    }
    ActorState *state=&area.actors[id];
    state->combatFeat=o.move==BREAKER ? 220 : o.move>=POWER && o.move<=PRECISE ? feats[t->ranged][o.move-POWER][o.rank-1] : -1;
    effectsCombatFeat(id,state->combatFeat);
    state->action=o.move==SPELL ? ROUND_SPELL : o.move==ITEM_USE ? ROUND_ITEM : ROUND_ATTACK;
    if (o.move>=SPELL) {
        if (!state->fake) invoke(id,o);
        t->phase=3;
    }
}
static void advance(uint32_t id,float dt) {
    Track *t=tracks+id;
    ActorState *state=&area.actors[id];
    if (!alive(id)) { t->order=(Order){0}; t->swings=0; return; }
    if (t->opponent!=state->attack) {
        t->opponent=state->attack;
        t->repeat=false;
        t->hostile=t->opponent && hostile(id,t->opponent);
        t->scripted=alive(t->opponent) && !t->automatic && !t->hostile;
        if (t->swings && !validTarget(t->order.target)) worldEvent(id,WE_END_ROUND,t->order.target);
        t->order=(Order){0}; t->swings=0;
    }
    if (!world.combat || effectsDebilitated(id)) return;
    if (!t->order.move && !prepare(id,t)) return;
    uint32_t target=t->order.target;
    if (!validTarget(target) || (t->bash && !(world.objects[target].flags&WF_LOCKED))) {
        if (state->attack==target) state->attack=0;
        if (t->swings) worldEvent(id,WE_END_ROUND,target);
        t->order=(Order){0}; t->swings=0; fight.scan=0; return;
    }
    WorldObject *actor=world.objects+id;
    const WorldObject *victim=world.objects+target;
    float d=worldDistance(actor->pos,victim->pos);
    if (id!=target && !state->orientLocked) actor->pos.yaw=bearing(actor->pos,victim->pos);
    if (!t->swings) {
        WorldPos dest=approach(actor->pos,victim);
        if (id!=target && (d>t->reach || (hooks.sight && !hooks.sight(actor->pos,dest)))) {
            float speed=4.5f*fmaxf(0,1+effectsModifier(id,FX_MOVEMENT,-1,target)*.01f);
            WorldPos old=actor->pos;
            if (speed>0 && !effectsHas(id,FX_ENTANGLE)) worldWalk(id,dest,fminf(speed*dt,d));
            if (worldDistance(old,actor->pos)<.001f) t->blocked+=dt;
            else t->blocked=0;
            if (t->blocked>3 && (t->automatic || t->bash) && !effectsHas(id,FX_ENTANGLE)) {
                state->attack=t->automatic=0;
                if (t->queued) removeOrder(plan(id),0);
                t->order=(Order){0};
            }
            return;
        }
        if (t->order.move<SPELL && !state->fake) {
            if (t->repeat && !(t->bash && victim->type==W_DOOR)) {
                world.lastAttacker=id;
                worldEvent(target,WE_ATTACK,id);
                if (!world.combat || !alive(id) || !validTarget(target) || state->attack!=target) return;
            }
            t->repeat=true;
        }
        startRound(id,t);
    }
    t->elapsed+=dt;
    float period=(t->bash ? BASH_TIME : ROUND_TIME)/t->swings;
    float time=t->elapsed-period*t->index;
    float contact=fminf(.70f,period*.75f);
    if (!t->phase) {
        animation(id,t->ranged ? CAST_FIRE : CAST_SWING,fmaxf(1,1.15f/period));
        t->phase=1;
    }
    if (t->phase==1 && time>=contact*.6f) {
        if (t->ranged) {
            if (worldCombatSight(actor->pos,approach(actor->pos,victim))) {
                sound(discharge(t));
#ifdef __3DS__
                // PICA constant colors are ABGR; both bolts must pass the alpha test.
                castShot(id,target,contact*.4f,membersInParty(id) ? 0xffffdf54 : 0xff4840ff);
#endif
            }
        } else {
            const WorldObject *it=worldGet(membersSlot(id,RIGHT));
            sound(rules.sound[weapon(it)->material][t->index%3]);
        }
        t->phase=2;
    }
    if (t->phase==2 && time>=contact) {
        t->phase=3;
        if (d<=t->reach+.25f && worldCombatSight(actor->pos,approach(actor->pos,victim))) strike(id,t);
    }
    if (time<period) return;
    if (++t->index<t->swings) { t->phase=0; return; }
    t->order=(Order){0}; t->swings=0;
    worldEvent(id,WE_END_ROUND,target);
}

static bool switchLeader(uint32_t id) {
    if (!alive(id) || !membersInParty(id)) return false;
    NcsValue result={.type='i'},arg={.type='i',.i=id==world.members.player ? -1 : world.objects[id].npc};
    if (!membersAction(worldPC(),13,&arg,1,&result) || !result.i) return false;
    uint32_t target=area.actors[id].attack;
    if (partyEnemy(target)) fight.focus=target;
    return true;
}
void skirmishStep(float dt) {
    if (!world.combat) { if (fight.running) skirmishExit(); return; }
    if (!fight.running || skirmishPaused() || dt<=0 || world.paused) return;
    if (!alive(worldPC())) {
        for (unsigned i=0;i<world.partySize;i++) if (switchLeader(world.party[i])) break;
        if (!alive(worldPC())) { skirmishExit(); return; }
    }
    fight.scan-=dt;
    if (fight.scan<=0) updateTargets();
    if (skirmishPaused()) return;
    fight.clock+=dt; fight.feedback-=dt;
    bool active=false;
    for (unsigned i=0;i<fight.count && world.combat;i++) {
        uint32_t id=fight.actors[i];
        if (!alive(id)) continue;
        advance(id,dt);
        if (validTarget(area.actors[id].attack) || tracks[id].order.move) active=true;
    }
    if (!world.combat) { skirmishExit(); return; }
    if (active) {
        if (!fight.targets) fight.engaged=false;
        fight.finished=0; return;
    }
    fight.finished+=dt;
    if (fight.finished<1.15f) return;
    if (fight.xp>0 && !*worldNotice()) {
        char msg[64];
#ifdef __3DS__
        snprintf(msg,sizeof msg,"%s  +%d %s",languageText("Victory"),fight.xp,languageText("XP"));
#else
        snprintf(msg,sizeof msg,"Victory  +%d XP",fight.xp);
#endif
        worldMessage(msg);
    }
    for (unsigned i=0;i<world.partySize;i++) {
        WorldObject *ally=worldGet(world.party[i]);
        if (ally && (ally->flags&WF_DEAD) && !(ally->flags&WF_HIDDEN)) {
            ally->flags&=~WF_DEAD;
            ally->hp=1;
        }
    }
    skirmishExit();
}

#ifdef __3DS__
enum { RED=0xfb69, BLUE=0x451f, PANEL=0x0965, EDGE=0x23ed, ROWS=5, POWERS=1, ITEMS, FORMS };

static int actionIcon(int move,bool gun) {
    return move>=BASIC && move<=PRECISE ? (gun ? 0 : 4)+move-BASIC : move==ITEM_USE ? 9 : 8;
}
static bool tap(uint32_t down,touchPosition p,int x,int y,int w,int h) {
    return (down&KEY_TOUCH) && p.px>=x && p.py>=y && p.px<x+w && p.py<y+h;
}
static unsigned targetIndex(void) {
    for (unsigned i=0;i<fight.targets;i++) if (fight.enemies[i]==fight.focus) return i;
    return 0;
}
static void selectTarget(unsigned i) {
    if (i<fight.targets && validTarget(fight.enemies[i])) fight.focus=fight.enemies[i];
}
static void cycleParty(int direction) {
    if (game.noSwitch) return;
    // SetPartyLeader swaps slot zero with the selected character. Cycle by
    // stable actor ID so repeated presses can reach all three party members.
    for (int i=1;i<W_FIRST;i++) {
        uint32_t id=((int)worldPC()+direction*i+W_FIRST)%W_FIRST;
        if (membersInParty(id) && switchLeader(id)) return;
    }
}
static void cancel(uint32_t id,int index) {
    Plan *p=plan(id);
    if (!p || index<0 || index>=p->count) return;
    if (!index && tracks[id].queued) {
        tracks[id].order=(Order){0};
        tracks[id].queued=false;
    }
    removeOrder(p,index);
}
static void holdPosition(uint32_t id) {
    Plan *p=plan(id);
    if (!p || tracks[id].scripted) return;
    p->hold=!p->hold;
    if (p->hold) {
        p->count=0;
        tracks[id].order=(Order){0};
        tracks[id].swings=0;
        area.actors[id].attack=0;
    }
    fight.scan=0;
}
static void manualMove(uint32_t id,float dt) {
    if (!alive(id) || effectsDebilitated(id)) return;
    circlePosition stick;
    hidCircleRead(&stick);
    float len=hypotf(stick.dx,stick.dy);
    if (len<=28) return;
    float heading=(fight.yaw-atan2f(stick.dx,stick.dy)/RAD)*RAD;
    WorldPos to=position(id);
    to.x+=cosf(heading)*2; to.y+=sinf(heading)*2;
    float speed=5.5f*fminf(1,len/145)*(1+effectsModifier(id,FX_MOVEMENT,-1,W_INVALID)*.01f);
    if (speed>0) worldWalk(id,to,speed*dt);
}
static Order entry(uint32_t id,int page,unsigned index) {
    if (page==ITEMS) {
        for (uint32_t item=W_FIRST;item<world.count;item++) {
            if (!usableBy(id,worldGet(item))) continue;
            int spell=skirmishItemSpell(item);
            if (spell<0) continue;
            const EffectSpell *s=effectsSpell(spell);
            if (!index--) return (Order){.move=ITEM_USE,.item=item,.spell=spell,.target=s->hostile ? fight.focus : id};
        }
    } else {
        if (page==POWERS && membersFeat(id,220) && !index--)
            return (Order){.move=BREAKER,.rank=1,.target=fight.focus};
        for (int spell=0;spell<384;spell++) {
            if (!bit(world.objects[id].spells,spell)) continue;
            const EffectSpell *s=effectsSpell(spell);
            if (!s || s->name==UINT32_MAX) continue;
            if (page==FORMS ? s->userType!=6 : !known(id,spell)) continue;
            if (!index--) return (Order){.move=SPELL,.spell=spell,.target=s->hostile ? fight.focus : id};
        }
    }
    return (Order){0};
}
static void bookInput(uint32_t down,touchPosition touch) {
    uint32_t id=worldPC();
    if (down&(KEY_B|KEY_L) || tap(down,touch,228,187,78,27)) { fight.page=0; return; }
    for (int i=0;i<3;i++) if (tap(down,touch,14+98*i,14,96,27)) {
        fight.page=i+1; fight.row=0; return;
    }
    if (down&(KEY_DRIGHT|KEY_DLEFT|KEY_R)) {
        fight.page=1+(fight.page+(down&KEY_DLEFT ? 1 : 0))%3;
        fight.row=0; return;
    }
    int start=fight.row/ROWS*ROWS;
    if (down&KEY_DUP) fight.row=clamp(fight.row-1,0,fight.row);
    if ((down&KEY_DDOWN) && entry(id,fight.page,fight.row+1).move) fight.row++;
    if (tap(down,touch,14,187,56,27) && start) fight.row=start-ROWS;
    if (tap(down,touch,72,187,56,27) && entry(id,fight.page,start+ROWS).move) fight.row=start+ROWS;
    bool confirm=(down&KEY_A) || tap(down,touch,130,187,96,27);
    for (int i=0;i<ROWS;i++) if (tap(down,touch,14,44+28*i,292,27) && entry(id,fight.page,start+i).move) {
        fight.row=start+i; confirm=true;
    }
    if (!confirm) return;
    Order o=entry(id,fight.page,fight.row);
    if (!o.move) return;
    if (fight.page==FORMS) {
        NcsValue args[2]={{.type='o',.o=id},{.type='i',.i=o.spell}},result;
        effectsAction(id,859,args,2,&result);
    } else if (!enqueue(id,o)) return;
    fight.page=0;
}
static void controls(uint32_t down,touchPosition touch) {
    if (fight.page) { bookInput(down,touch); return; }
    if ((down&KEY_L) || tap(down,touch,160,174,72,27)) { fight.pause=!fight.pause; return; }
    if (down&(KEY_DUP|KEY_DDOWN)) cycleParty(down&KEY_DUP ? -1 : 1);
    if (fight.targets && (down&(KEY_DLEFT|KEY_DRIGHT))) {
        selectTarget((targetIndex()+(down&KEY_DLEFT ? fight.targets-1 : 1))%fight.targets);
    }
    if (tap(down,touch,14,31,292,36)) {
        unsigned lo=targetIndex()/3*3, n=fight.targets-lo;
        if (n>3) n=3;
        selectTarget(lo+((touch.px-14)*n)/292);
    }
    if (!game.noSwitch && tap(down,touch,14,69,292,37)) switchLeader(world.party[((touch.px-14)*world.partySize)/292]);
    uint32_t id=worldPC();
    Plan *p=plan(id);
    if (!p || !alive(id) || area.actors[id].noCommand) return;
    if ((down&KEY_SELECT) || tap(down,touch,234,174,72,27)) { holdPosition(id); return; }
    if (down&KEY_B) { if (p->count) cancel(id,p->count-1); else holdPosition(id); return; }
    if (tap(down,touch,14,108,292,28)) { cancel(id,(touch.px-14)/73); return; }
    if ((down&KEY_R) || tap(down,touch,14,174,72,27)) { fight.page=POWERS; fight.row=0; return; }
    if ((down&KEY_ZR) || tap(down,touch,87,174,72,27)) { fight.page=ITEMS; fight.row=0; return; }
    const uint32_t key[]={KEY_A,KEY_X,KEY_Y,KEY_ZL};
    for (int i=0;i<4;i++) if ((down&key[i]) || tap(down,touch,14+i*73,143,72,27)) {
        int move=BASIC+i;
        Gear g=equipped(id,fight.focus);
        int level=move==BASIC ? 0 : training(&g,move);
        if (move==BASIC || level) enqueue(id,(Order){.move=move,.target=fight.focus,.rank=level});
        return;
    }
}
void skirmishInput(uint32_t down,uint32_t held,touchPosition touch,float dt) {
    if (skirmishEngaged() && !worldFrozen() && !world.inDialog) {
        controls(down,touch);
        Plan *p=plan(worldPC());
        if (p && p->hold && !skirmishPaused() && !area.actors[worldPC()].noCommand) manualMove(worldPC(),dt);
        if (held&(KEY_CSTICK_LEFT|KEY_CSTICK_RIGHT))
            fight.yaw+=dt*(held&KEY_CSTICK_LEFT ? 110 : -110);
        else if (partyEnemy(fight.focus) && (!p || !p->hold)) {
            float heading=bearing(position(worldPC()),position(fight.focus));
            if (!fight.cameraReady) { fight.yaw=heading; fight.cameraReady=true; }
            else fight.yaw+=remainderf(heading-fight.yaw,360)*fminf(1,dt*6);
        }
        fight.boom=fminf(4.5f,fight.boom+dt*6);
    }
    skirmishStep(dt);
}
void skirmishCamera(WorldPos *eye,WorldPos *focus) {
    WorldPos p=position(worldPC());
    WorldPos q=validTarget(fight.focus) ? position(fight.focus) : p;
    float yaw=fight.cameraReady ? fight.yaw : bearing(p,q);
    float span=worldDistance(p,q),ahead=fminf(3.2f,span*.52f);
    float fx=cosf(yaw*RAD),fy=sinf(yaw*RAD);
    *focus=(WorldPos){p.x+ahead*fx,p.y+ahead*fy,p.z+1.05f+(span>.1f ? (q.z-p.z)*ahead/span : 0),yaw};
    // An offset view keeps the aim line clear of both the PC and the selected
    // target. Try the other shoulder when a wall blocks the preferred side.
    Location origin=navLocate((Point){p.x,p.y,p.z});
    float angle=(yaw+(span<4 ? 36 : 17))*RAD;
    Vec2 back={-cosf(angle),-sinf(angle)};
    float length=fminf(4.5f,3.1f+.18f*span);
    float room=navClearance(origin,back,length);
    if (room<length*.75f) {
        Vec2 other={-cosf(2*yaw*RAD-angle),-sinf(2*yaw*RAD-angle)};
        float alt=navClearance(origin,other,length);
        if (alt>room+.20f) { back=other; room=alt; }
    }
    if (fight.boom<=0) fight.boom=length;
    fight.boom=fminf(fight.boom,fmaxf(.05f,room-.14f));
    *eye=(WorldPos){p.x+back.x*fight.boom,p.y+back.y*fight.boom,p.z+1.67f+.25f*fight.boom,yaw};
}

static void bar(int x,int y,int w,int value,int max,uint16_t tint) {
    uiRect(x,y,w,3,0x11e7);
    if (value>0 && max>0) uiRect(x,y,(clamp(value,0,max)*w+max-1)/max,3,tint);
}
static void card(uint32_t id,int x,int y,int width,bool ally,int number) {
    const WorldObject *o=worldGet(id);
    if (!o) return;
    bool selected=id==(ally ? worldPC() : fight.focus);
    uint16_t color=selected ? GOLD : ally ? MINT : RED;
    uiRect(x,y,width,36,selected ? GOLD : EDGE);
    uiRect(x+1,y+1,width-2,34,selected ? 0x1206 : PANEL);
    int left=x+4;
    if (ally) {
        const uint16_t *pixels=sheetsPortrait(id);
        if (pixels) { uiBlit(x+2,y+2,32,32,pixels); left+=33; }
    }
    char text[120];
    int span=x+width-left-3;
    if (ally) uiLabel(left,y+1,span,o->name,color);
    else {
        snprintf(text,sizeof text,"%d  %s",number,languageText(o->name));
        uiLabel(left,y+1,span,text,color);
    }
    snprintf(text,sizeof text,"%d/%d",(int)o->hp,(int)o->maxHP);
    uiLabel(left,y+13,span,!present(id) ? "Fallen" : effectsDebilitated(id) ? "Stunned" : text,PALE);
    bar(left,y+27,span,o->hp,o->maxHP,ally ? MINT : RED);
    if (o->maxFP) bar(left,y+31,span,o->fp,o->maxFP,BLUE);
}
static void book(uint32_t id) {
    const char *names[]={"Powers","Items","Forms"};
    for (int i=0;i<3;i++) uiButton(14+98*i,14,96,names[i],fight.page==i+1);
    int start=fight.row/ROWS*ROWS;
    for (int i=0;i<ROWS;i++) {
        int y=44+28*i;
        Order o=entry(id,fight.page,start+i);
        if (!o.move) {
            if (!i) uiCenter(160,y+7,"None available",DIM);
            break;
        }
        bool selected=start+i==fight.row;
        bool enabled=fight.page==FORMS || available(id,o,true);
        uiButton(14,y,292,"",selected);
        uiLabel(21,y+6,194,moveName(o,false),enabled ? selected ? GOLD : MINT : DIM);
        char info[32];
        if (fight.page==FORMS) snprintf(info,sizeof info,"%s",effectsForm(id)==o.spell ? "Active form" : "");
        else if (o.move==ITEM_USE) {
            int uses=itemUses(worldGet(o.item));
            if (uses==INT32_MAX) COPY(info,"Unlimited"); else snprintf(info,sizeof info,"x%d",uses);
        } else snprintf(info,sizeof info,"%d %s",o.move==SPELL ? effectsCost(id,o.spell) : 0,languageText("FP"));
        uiLabel(226,y+6,74,info,PALE);
    }
    uiButton(14,187,56,"Prev",false);
    uiButton(72,187,56,"Next",false);
    uiButton(130,187,96,fight.page==FORMS ? "A  Select" : "A  Queue",true);
    uiButton(228,187,78,"B  Back",false);
    uiCenter(160,218,"Up / Down: choose     Left / Right: tab",DIM);
}
void skirmishBottom(void) {
    uint32_t id=worldPC();
    const Plan *p=plan(id);
    const WorldObject *o=worldGet(id);
    if (!p || !o) return;
    uiBegin(true);
    uiRect(9,8,302,224,0x0082);
    if (fight.page) { book(id); uiPresent(); return; }
    char label[96];
    const Track *t=&tracks[id];
    Gear g=equipped(id,fight.focus);
    bool gun=ranged(g.main);
    snprintf(label,sizeof label,"%s %d   %d/%d %s",languageText("Round"),(int)(fight.clock/ROUND_TIME)+1,(int)o->fp,(int)o->maxFP,languageText("FP"));
    uiLabel(14,12,124,label,MINT);
    uiLabel(140,12,73,fight.pause ? "Paused" : p->hold ? "Holding" : t->order.move ? moveName(t->order,gun) : "Ready",GOLD);
    snprintf(label,sizeof label,"%u / %u   %.1f %s",fight.targets ? targetIndex()+1 : 0,fight.targets,worldDistance(o->pos,position(fight.focus)),languageText("m"));
    uiLabel(218,12,88,fight.targets ? label : "Clear",RED);
    unsigned start=targetIndex()/3*3,n=fight.targets-start;
    if (n>3) n=3;
    for (unsigned i=0;i<n;i++) card(fight.enemies[start+i],14+i*(292/n),31,292/n-2,false,start+i+1);
    for (unsigned i=0;i<world.partySize;i++) card(world.party[i],14+i*(292/world.partySize),69,292/world.partySize-2,true,0);
    for (int i=0;i<QUEUE;i++) {
        int x=14+73*i;
        uiButton(x,108,71,"",i<p->count);
        if (i<p->count) {
            Order q=p->q[i];
            uiBlit(x+2,110,22,22,icons[actionIcon(q.move,gun)]);
            uiLabel(x+26,114,42,moveName(q,gun),GOLD);
        } else {
            snprintf(label,sizeof label,"%d",i+1);
            uiLabel(x+31,114,12,label,DIM);
        }
    }
    bar(14,137,292,t->swings ? (int)(t->elapsed*100) : 0,(int)((t->bash ? BASH_TIME : ROUND_TIME)*100),GOLD);
    const char *actions[]={"A Attack","X Power",gun ? "Y Rapid" : "Y Flurry",gun ? "ZL Sniper" : "ZL Critical"};
    for (int i=0;i<4;i++) {
        int x=14+73*i,move=BASIC+i;
        bool enabled=p->count<QUEUE && validTarget(fight.focus) && (!i || training(&g,move));
        uiButton(x,143,71,"",p->count && p->q[p->count-1].move==move);
        uiBlit(x+2,145,22,22,icons[actionIcon(move,gun)]);
        uiLabel(x+26,149,42,actions[i],enabled ? MINT : DIM);
    }
    uiButton(14,174,72,"R Powers",false);
    uiButton(87,174,72,"ZR Items",false);
    uiButton(160,174,72,fight.pause ? "L Resume" : "L Pause",fight.pause);
    uiButton(234,174,72,p->hold ? "Rejoin" : "Hold",p->hold);
    if (fight.feedback>0) uiLabel(14,203,292,fight.line,GOLD);
    else if (fight.xp) {
        snprintf(label,sizeof label,"+%d %s",fight.xp,languageText("XP"));
        uiLabel(14,203,292,label,GOLD);
    } else uiLabel(14,203,292,p->hold ? "Circle Pad: move    SELECT: rejoin" : "Up / Down: switch     Left / Right: target",PALE);
    uiLabel(14,217,292,"B: undo / hold    Tap queued action to cancel",DIM);
    uiPresent();
}
#endif
