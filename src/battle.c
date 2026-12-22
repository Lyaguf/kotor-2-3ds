#include "battle.h"
#include "actors.h"
#include "field.h"
#include "language.h"
#include "party.h"
#include "story.h"
#include "ui.h"
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum { MAX_AREAS = 128, MAX_PORTRAITS = 256, MAX_GROUP = 256, MAX_ACTORS = 4096 };
typedef u16 Portrait[32*32];
typedef struct { char module[16]; u32 count, stage; Placement *actors; } Area;
CrewActor crew[CREW_COUNT][LOADOUT_COUNT];
static Portrait *portraits;
enum Power { NO_POWER, HEAL, BURST, RESIST, FEAR, PUSH, CAMOUFLAGE, POWERS };
enum { MAX_FEATS = 24 };
typedef struct { char name[48]; u16 image, id; } Ability;
typedef struct { s8 skills[8]; u16 known, count; Ability feats[MAX_FEATS]; } Training;
static Training training[CREW_COUNT];
static Ability skills[8];
static struct { char name[48]; u32 cost; } spells[POWERS];
static u16 icons[9+POWERS][22*22];
static Area areas[MAX_AREAS];
static u32 areaCount;
static const Area *area;
static int remaining;
static bool active;

const u16 *crewPortrait(int id) { return portraits[crew[id][LOADOUT_DEFAULT].portrait]; }

void battleExit(void) {
    actorsExit();
    fieldClose();
    for (u32 i = 0; i < areaCount; ++i) free(areas[i].actors);
    free(portraits);
    portraits = NULL;
    areaCount = remaining = 0;
    area = NULL;
    active = false;
}

static bool validActor(const CrewActor *a, u32 images, u32 models) {
    return a->name[0] && !a->name[47] && a->portrait < images && a->hp && a->model < models &&
           a->dice && a->sides && a->threat >= 1 && a->threat <= 20 &&
           a->multiplier >= 1 && a->multiplier <= 8;
}

static bool readAbilities(FILE *file, Ability *list, int count, u32 images) {
    if (fread(list,sizeof(*list),count,file) != (size_t)count) return false;
    for (int i = 0; i < count; ++i)
        if (list[i].name[47] || list[i].image >= images) return false;
    return true;
}

bool battleLoad(FILE *file, bool shared) {
    struct { u32 areas, images, models, stages; } h;
    if (!fread(&h,sizeof(h),1,file) || h.areas > MAX_AREAS || !h.images || h.images > MAX_PORTRAITS ||
        !fread(icons,sizeof(icons),1,file)) return false;
    portraits = malloc(h.images*sizeof(Portrait));
    if (!portraits || fread(portraits,sizeof(Portrait),h.images,file) != h.images ||
        !fread(crew,sizeof(crew),1,file)) return false;
    for (int id = 0; id < CREW_COUNT; ++id)
        for (int j = 0; j < LOADOUT_COUNT; ++j)
            if (!validActor(&crew[id][j],h.images,h.models)) return false;
    if (fread(spells+1,sizeof(*spells),POWERS-1,file) != POWERS-1 ||
        !readAbilities(file,skills,8,h.images)) return false;
    for (int j = 1; j < POWERS; ++j)
        if (spells[j].name[47] || spells[j].cost > 100) return false;
    for (int j = 0; j < CREW_COUNT; ++j) {
        Training *t = &training[j];
        if (!fread(t,offsetof(Training,feats),1,file) || !t->count || t->count > MAX_FEATS ||
            (t->known & ~(BIT(POWERS)-2)) ||
            !readAbilities(file,t->feats,t->count,h.images)) return false;
    }
    u32 total = 0;
    while (areaCount < h.areas) {
        Area *a = &areas[areaCount];
        if (!fread(a->module,sizeof(a->module),1,file) || !a->module[0] || a->module[15] ||
            !fread(&a->count,4,1,file) || a->count > MAX_GROUP || total+a->count > MAX_ACTORS ||
            !fread(&a->stage,4,1,file) || a->stage >= h.stages) return false;
        total += a->count;
        ++areaCount;
        if (!a->count) continue;
        a->actors = malloc(a->count*sizeof(Placement));
        if (!a->actors || fread(a->actors,sizeof(Placement),a->count,file) != a->count) return false;
        for (u32 i = 0; i < a->count; ++i) {
            const Placement *p = &a->actors[i];
            if (!validActor(&p->actor,h.images,h.models) || !isfinite(p->yaw) ||
                !isfinite(p->pos.x) || !isfinite(p->pos.y) || !isfinite(p->pos.z)) return false;
        }
    }
    return actorsIndex(file,h.models,h.stages,crew[CREW_EXILE][LOADOUT_DEFAULT].model,shared);
}

u32 battleSector(const char *module) {
    for (u32 i=0;i<areaCount;++i)
        if (!strcasecmp(areas[i].module,module)) return actorsAreaOffset(areas[i].stage);
    return 0;
}

void battleEnterArea(const char *module) {
    fieldReset();
    area = NULL;
    remaining = 0;
    for (u32 i = 0; i < areaCount; ++i) {
        if (!areas[i].count || strcmp(module,areas[i].module)) continue;
        area = &areas[i];
        remaining = area->count;
        break;
    }
}

int battleRemaining(void) { return remaining; }

enum { SLOTS = 4, POWER_DAMAGE = 3, KITS = 2 };
#define ROUND_TIME (2*HALF_ROUND)

typedef struct { enum Command move; int target; enum Power force; } Order;
typedef struct {
    CrewActor stats;
    Order queue[SLOTS];
    int head, count, fp, entryHP, entryFP;
    float entrySpeed, entryResist;
} Member;
typedef struct {
    const CrewActor *actor;
    int hp, focus, damage;
    enum Power force;
    bool secondAttack, followup;
    int penalty;
    float feedbackUntil, stunnedUntil, penaltyUntil, resistUntil, detectAt;
    int change;
} Fighter;
static struct {
    Formation frame;
    Fighter fighters[FIELD_MAX];
    Member members[TEAM_MAX];
    int kits, entryKits, round, lastContact, lastTarget, finalFall, xp;
    float roundTime, rewardUntil, mapAt;
    u32 random;
    bool paused, dirty, engaged, seen, defeated, browsing, resumeTravel;
    int tab, row;
} fight;

static const Training *trained(int i) { return &training[squad.members[i]]; }

static int skillTotal(int i, int skill) {
    return i ? trained(i)->skills[skill] : partySkill(skill);
}

static bool offensive(enum Power spell) { return spell == PUSH || spell == FEAR; }

static void prepareTracks(void) {
    Formation *f = &fight.frame;
    int enemies = f->count-f->allies;
    float stagger = HALF_ROUND / (f->allies > enemies ? f->allies : enemies);
    for (int i = 0; i < f->count; ++i) {
        if (!fight.fighters[i].hp) continue;
        bool enemy = i >= f->allies;
        int slot = enemy ? i-f->allies : i;
        f->action[i] = (ActionTrack){ .elapsed = -.15f-stagger*(2*slot+enemy),
            .target = fight.fighters[i].focus, .ranged = fight.fighters[i].actor->ranged };
    }
    fight.roundTime = 0;
    fight.round = 1;
}

// A retry restores this encounter's entry resources, not the area's original
// party. Clearing a group never restores kits or an injured survivor's HP.
static void begin(void) {
    Formation *f = &fight.frame;
    int enemies = f->count-f->allies;
    for (int i = 0; i < f->count; ++i) {
        Fighter *p = &fight.fighters[i];
        if (i < f->allies) {
            Member *m = &fight.members[i];
            m->head = m->count = 0;
            m->fp = m->entryFP;
            f->speedUntil[i] = f->clock + m->entrySpeed;
            p->resistUntil = f->clock + m->entryResist;
            p->hp = m->entryHP;
            p->focus = enemies ? f->allies+i%enemies : i;
        } else {
            p->hp = p->actor->hp;
            p->focus = (i-f->allies)%f->allies;
        }
        p->feedbackUntil = p->stunnedUntil = p->penaltyUntil = 0;
        p->followup = p->secondAttack = f->stunned[i] = false;
        f->health[i] = (float)p->hp/p->actor->hp;
        f->fallen[i] = 0;
        f->moving[i] = f->disengaged[i] = false;
    }
    f->target = -1;
    fight.kits = fight.entryKits;
    fight.lastContact = fight.finalFall = -1;
    fight.engaged = fight.seen = fight.defeated = false;
    fight.dirty = true;
    prepareTracks();
    fieldSpawn(f);
}

static bool loadGroup(void) {
    Formation *f = &fight.frame;
    int indices[TEAM_MAX];
    int enemies = fieldEnemies(indices);
    f->count = f->allies+enemies;
    u32 models[FIELD_MAX];
    for (int i = 0; i < f->count; ++i) {
        Fighter *p = &fight.fighters[i];
        if (i < f->allies) {
            Member *m = &fight.members[i];
            m->entryHP = p->hp ? p->hp : 1;
            m->entryFP = m->fp;
            m->entrySpeed = fmaxf(0,f->speedUntil[i]-f->clock);
            m->entryResist = fmaxf(0,p->resistUntil-f->clock);
        } else p->actor = &area->actors[indices[i-f->allies]].actor;
        models[i] = p->actor->model;
    }
    fight.entryKits = fight.kits;
    if (!actorsOpen(models,f->count,storySound())) return false;
    begin();
    return true;
}

bool battleStart(void) {
    uiBegin(true);
    uiCenter(160,22,area->module,GOLD);
    uiCenter(160,94,"Loading area...",GOLD);
    uiLabel(27,122,266,"Circle Pad: Move    C Stick: Look    L: Pause",MINT);
    uiPresent();
    if (!fieldOpen(area->stage,area->actors,area->count)) return false;
    memset(&fight,0,sizeof(fight));
    fight.random = (u32)svcGetSystemTick() | 1;
    fight.kits = KITS;
    fight.frame.allies = squad.count;
    for (int i = 0; i < squad.count; ++i) {
        Member *m = &fight.members[i];
        m->stats = crewStats(squad.members[i]);
        if (trained(i)->known) m->fp = 25+5*m->stats.level;
        fight.fighters[i].actor = &m->stats;
        fight.fighters[i].hp = m->stats.hp;
    }
    active = loadGroup();
    if (!active) fieldClose();
    return active;
}

bool battleDraw(C3D_Tex *shading, int transform) {
    if (!active) return false;
    fieldDraw(&fight.frame,shading,transform);
    actorsDraw(&fight.frame,shading,transform);
    return true;
}

static int roll(int sides) {
    u32 n = fight.random;
    n ^= n << 13;
    n ^= n >> 17;
    n ^= n << 5;
    fight.random = n;
    return 1+(int)(((u64)n*sides)>>32);
}

static bool hit(int die, int attack, int defense) {
    return die == 20 || (die != 1 && die+attack >= defense);
}

static Order *queued(Member *m, int index) { return &m->queue[(m->head+index)%SLOTS]; }

// Orders reserve shared kits. Undoing an order or losing a party member
// releases those reservations without changing the number actually carried.
static int freeKits(void) {
    int kits = fight.kits;
    for (int i = 0; i < fight.frame.allies; ++i) {
        Member *m = &fight.members[i];
        for (int j = 0; j < m->count; ++j) {
            const Order *o = queued(m,j);
            kits -= o->move == REPAIR && !o->force;
        }
    }
    return kits;
}

static int freeForce(Member *m) {
    int points = m->fp;
    for (int j = 0; j < m->count; ++j)
        points -= spells[queued(m,j)->force].cost;
    return points;
}

static bool needsHealing(int i, bool force) {
    for (int j = 0; j < fight.frame.allies; ++j) {
        const Fighter *p = &fight.fighters[j];
        if ((force ? !p->actor->droid : i == j) && p->hp && p->hp < p->actor->hp) return true;
    }
    return false;
}

static void rollAttack(int i) {
    ActionTrack *t = &fight.frame.action[i];
    Fighter *from = &fight.fighters[i];
    const CrewActor *a = from->actor, *victim = fight.fighters[t->target].actor;
    int attack = a->attack - (t->move == POWER ? 3 : t->move == RAPID ? 4 : 0);
    const Fighter *to = &fight.fighters[t->target];
    int defense = victim->defense - (to->penaltyUntil > fight.frame.clock ? to->penalty : 0);
    if (t->target < fight.frame.allies && fight.frame.speedUntil[t->target] > fight.frame.clock)
        defense += 2;
    int die = roll(20);
    t->hit = hit(die,attack,defense);
    t->critical = false;
    from->damage = 0;
    if (!t->hit) return;
    int threshold = t->move == PRECISE ? 21-2*(21-a->threat) : a->threat;
    t->critical = die >= threshold && hit(roll(20),attack,defense);
    int damage = a->bonus+(t->move == POWER ? POWER_DAMAGE : 0);
    for (int j = 0; j < a->dice; ++j) damage += roll(a->sides);
    if (t->critical) damage *= a->multiplier+(t->move == POWER);
    from->damage = damage < 1 ? 1 : damage > 999 ? 999 : damage;
}

static Order pending(int i) {
    if (i < fight.frame.allies && fight.members[i].count)
        return *queued(&fight.members[i],0);
    return (Order){ATTACK,fight.fighters[i].focus,NO_POWER};
}

static void popOrder(int i) {
    Member *m = &fight.members[i];
    m->head = (m->head+1)%SLOTS;
    --m->count;
}

static void startAction(int i, Order order) {
    ActionTrack *t = &fight.frame.action[i];
    Fighter *from = &fight.fighters[i];
    if (i < fight.frame.allies && fight.members[i].count) popOrder(i);
    t->move = order.move;
    t->target = order.target;
    from->force = order.force;
    if (order.move == REPAIR) {
        t->hit = t->critical = false;
        if (order.force) {
            fight.members[i].fp -= spells[order.force].cost;
            from->damage = from->actor->forceDC;
        } else {
            --fight.kits;
            int heal = 6+skillTotal(i,from->actor->droid ? 5 : 7);
            from->damage = heal > 0 ? heal : 1;
        }
    } else {
        from->secondAttack = t->move == RAPID;
        if (t->move == RAPID || t->move == PRECISE) {
            from->penalty = t->move == PRECISE ? 5 : t->ranged ? 4 : 2;
            from->penaltyUntil = fight.frame.clock + ROUND_TIME;
        }
        rollAttack(i);
    }
    if (fight.lastContact == i) fight.lastContact = -1;
    fight.dirty = true;
}

static int nextLiving(int i, int direction) {
    const Formation *f = &fight.frame;
    int first = i < f->allies ? 0 : f->allies;
    int end = i < f->allies ? f->allies : f->count;
    for (int n = first; n < end; ++n) {
        i += direction;
        if (i >= end) i = first;
        if (i < first) i = end-1;
        if (fight.fighters[i].hp) return i;
    }
    return -1;
}

static void fall(int victim) {
    Formation *f = &fight.frame;
    f->fallen[victim] = 0;
    f->action[victim].elapsed = HALF_ROUND;
    if (victim < f->allies) fight.members[victim].count = 0;
    int next = nextLiving(victim,1);
    if (next < 0) {
        fight.finalFall = victim;
        for (int i = 0; i < f->count; ++i)
            if (f->action[i].elapsed < CONTACT_TIME) f->action[i].elapsed = HALF_ROUND;
        return;
    }
    if (f->selected == victim) f->selected = next;
    for (int i = 0; i < f->count; ++i) {
        Fighter *p = &fight.fighters[i];
        if (!p->hp || (i < f->allies) == (victim < f->allies)) continue;
        if (p->focus == victim) p->focus = next;
        if (i < f->allies) {
            Member *m = &fight.members[i];
            for (int j = 0; j < m->count; ++j) {
                Order *o = queued(m,j);
                if (o->target == victim) o->target = p->focus;
            }
        }
        // Redirect windups but never bend a shot already in flight or move
        // the impact of a completed attack to a different character.
        ActionTrack *t = &f->action[i];
        if (t->target != victim || t->elapsed >= CONTACT_TIME) continue;
        if (t->elapsed < FIRE_TIME) {
            t->target = p->focus;
            if (t->elapsed >= 0) {
                if (!fieldReady(i,t->target,t->ranged || offensive(p->force))) t->elapsed = ROUND_TIME;
                else if (t->move != REPAIR) rollAttack(i);
            }
        } else t->hit = t->critical = false;
    }
    f->target = fight.fighters[f->selected].focus;
}

static void feedback(int source, int target, int previous) {
    Fighter *to = &fight.fighters[target];
    to->change = to->hp-previous;
    to->feedbackUntil = fight.frame.clock+.9f;
    fight.frame.health[target] = (float)to->hp/to->actor->hp;
    fight.lastContact = source;
    fight.lastTarget = target;
    fight.dirty = true;
}

static void stun(int target, float seconds) {
    Formation *f = &fight.frame;
    Fighter *to = &fight.fighters[target];
    to->stunnedUntil = f->clock + seconds;
    f->stunned[target] = true;
    f->action[target].elapsed = HALF_ROUND;
    to->secondAttack = to->followup = false;
}

static void cast(int i, int target) {
    Formation *f = &fight.frame;
    Fighter *caster = &fight.fighters[i], *to = &fight.fighters[target];
    enum Power spell = caster->force;
    if (spell == CAMOUFLAGE) {
        f->hidden[i] = !f->hidden[i];
        caster->detectAt = f->clock;
    } else if (spell == BURST || spell == RESIST) {
        for (int j = 0; j < f->allies; ++j) {
            // Kreia's Force Chain also buffs the Exile.
            if (j != i && !(squad.members[i] == CREW_KREIA && squad.members[j] == CREW_EXILE)) continue;
            if (spell == BURST) f->speedUntil[j] = f->clock+36;
            else fight.fighters[j].resistUntil = f->clock+120;
        }
    } else if (to->hp && fieldReady(i,target,true)) {
        int hp = to->hp;
        int save = spell == FEAR ? to->actor->will : to->actor->reflex;
        bool saved = hit(roll(20),save,caster->actor->forceDC);
        if (spell == FEAR) {
            if (!saved && !to->actor->droid) stun(target,6);
        } else {
            int damage = caster->actor->level/(saved ? 2 : 1);
            to->hp = damage >= hp ? 0 : hp-damage;
            if (!saved && to->hp) {
                fieldPush(i,target,5);
                stun(target,3);
            }
        }
        feedback(i,target,hp);
        if (f->stunned[target] && hp == to->hp) to->feedbackUntil = 0;
        if (!to->hp) fall(target);
    }
    fight.dirty = true;
}

static void contact(int i) {
    Formation *f = &fight.frame;
    ActionTrack *t = &f->action[i];
    Fighter *from = &fight.fighters[i];
    if (t->move == REPAIR) {
        if (from->force > HEAL) { cast(i,t->target); return; }
        for (int j = 0; j < f->allies; ++j) {
            if (from->force && !fieldReady(i,j,true)) continue;
            Fighter *p = &fight.fighters[j];
            if ((from->force ? p->actor->droid : j != i) || !p->hp || p->hp == p->actor->hp) continue;
            int previous = p->hp;
            p->hp += from->damage;
            if (p->hp > p->actor->hp) p->hp = p->actor->hp;
            feedback(i,j,previous);
        }
        return;
    }
    Fighter *to = &fight.fighters[t->target];
    if (!to->hp) return;
    int previous = to->hp;
    if (t->hit && !fieldReady(i,t->target,t->ranged)) t->hit = t->critical = false;
    if (t->hit) {
        int damage = from->damage;
        if (t->ranged && to->resistUntil > f->clock) damage = damage > 6 ? damage-6 : 0;
        to->hp = previous > damage ? previous-damage : 0;
        if (to->hp && (t->move == PRECISE || (t->move == POWER && t->critical))) {
            int dc = t->move == PRECISE ? from->actor->stunDC : from->actor->pushDC;
            if (!hit(roll(20),to->actor->fortitude,dc)) {
                if (t->move == POWER) fieldPush(i,t->target,1.4f);
                else stun(t->target,6);
            }
        }
        bool metal = to->actor->droid;
        actorsSound(to->hp ? (metal ? METAL_HIT : ARMOR_HIT) : (metal ? BREAKDOWN : FALL));
    }
    feedback(i,t->target,previous);
    if (!to->hp) fall(t->target);
}

static void pauseBattle(bool paused) {
    fight.paused = paused;
    actorsPause(paused);
    fight.dirty = true;
}

// Tell the movement controller where to approach before checking range.
// Keep an attack's actual target until the swing and impact have finished.
static bool prepareMovement(void) {
    Formation *f = &fight.frame;
    bool ordered = false;
    for (int i = 0; i < f->count; ++i) {
        if (!fight.fighters[i].hp) continue;
        ActionTrack *t = &f->action[i];
        const Order *o = i < f->allies && fight.members[i].count ? queued(&fight.members[i],0) : NULL;
        if (o && (o->move != REPAIR || offensive(o->force))) ordered = true;
        if (t->elapsed < 0 || (t->elapsed >= HALF_ROUND && !fight.fighters[i].secondAttack))
            t->target = o ? o->target : fight.fighters[i].focus;
    }
    return ordered;
}

static void doAction(int i, float dt) {
    Formation *f = &fight.frame;
    ActionTrack *t = &f->action[i];
    if (f->stunned[i]) return;
    Fighter *actor = &fight.fighters[i];
    float previous = t->elapsed;
    t->elapsed += dt;
    float period = actor->followup ? HALF_ROUND : ROUND_TIME;
    if (actor->secondAttack && t->elapsed >= HALF_ROUND) {
        actor->secondAttack = false;
        if (!fight.fighters[t->target].hp) t->target = actor->focus;
        if (fieldReady(i,t->target,t->ranged)) {
            // The extra strike uses the second half of this round, not a new round.
            actor->followup = true;
            t->elapsed -= HALF_ROUND;
            rollAttack(i);
        }
    } else if (t->elapsed >= period || (previous < 0 && t->elapsed >= 0)) {
        actor->followup = false;
        Order order = pending(i);
        while (order.move == REPAIR && order.force <= HEAL && !needsHealing(i,order.force)) {
            popOrder(i);
            fight.dirty = true;
            order = pending(i);
        }
        if ((order.move != REPAIR || offensive(order.force)) &&
            (f->disengaged[i] || !fieldReady(i,order.target,t->ranged || offensive(order.force)))) {
            t->move = ATTACK;
            t->elapsed = ROUND_TIME;
            return;
        }
        if (t->elapsed >= period) t->elapsed -= period;
        startAction(i,order);
    } else if (previous < FIRE_TIME && t->elapsed >= FIRE_TIME) {
        if (t->move != REPAIR && !fieldReady(i,t->target,t->ranged)) {
            t->elapsed = HALF_ROUND;
            t->hit = t->critical = false;
            return;
        }
        actorsSound(t->move == REPAIR ? RESTORE : !t->ranged ? SWING : t->move == POWER ? POWER_SHOT : BLASTER);
    } else if (previous < CONTACT_TIME && t->elapsed >= CONTACT_TIME) contact(i);
}

// Commit only a fully cleared group, after its last fall. Neither leaving
// with partial kills nor retrying a defeat pays or marks those actors dead.
static bool finishGroup(void) {
    Formation *f = &fight.frame;
    if (fight.finalFall < f->allies) {
        fight.defeated = fight.dirty = true;
        return true;
    }
    fight.xp = 0;
    for (int i = f->allies; i < f->count; ++i) {
        int hp = fight.fighters[i].actor->hp;
        fight.xp += 200 + (hp > 60 ? 300 : hp*5);
    }
    remaining -= f->count-f->allies;
    partyReward(fight.xp,0);
    fight.rewardUntil = f->clock+3;
    fieldWon();
    return loadGroup();
}

static bool advance(float dt) {
    Formation *f = &fight.frame;
    f->clock += dt;
    for (int i = 0; i < f->count; ++i) {
        Fighter *p = &fight.fighters[i];
        if (!p->hp) f->fallen[i] = fminf(FALL_TIME,f->fallen[i]+dt);
        if (f->stunned[i] && f->clock >= p->stunnedUntil) {
            f->stunned[i] = false;
            fight.dirty = true;
        }
        if (p->feedbackUntil && p->feedbackUntil <= f->clock) {
            p->feedbackUntil = 0;
            fight.dirty = true;
        }
    }
    if (fight.rewardUntil && f->clock >= fight.rewardUntil) {
        fight.rewardUntil = 0;
        fight.dirty = true;
    }
    if (fight.finalFall >= 0) {
        for (int i = 0; i < f->count; ++i)
            if (f->action[i].elapsed < HALF_ROUND) f->action[i].elapsed += dt;
        return f->fallen[fight.finalFall] < FALL_TIME || finishGroup();
    }

    bool ordered = prepareMovement();
    if (!fight.engaged && !ordered && fieldRediscover(f->selected)) return loadGroup();
    for (int i = 0; i < f->allies; ++i) {
        Fighter *p = &fight.fighters[i];
        if (!f->hidden[i] || f->clock < p->detectAt) continue;
        p->detectAt = f->clock+ROUND_TIME;
        int stealth = roll(20)+skillTotal(i,2);
        for (int j = f->allies; j < f->count; ++j) {
            if (fieldReady(j,i,true) && roll(20)+fight.fighters[j].actor->awareness >= stealth) {
                f->hidden[i] = false;
                fight.dirty = true;
                break;
            }
        }
    }
    bool engaged = fieldStep(f,dt,ordered);
    if (engaged != fight.engaged) {
        fight.engaged = engaged;
        fight.dirty = true;
        if (engaged) {
            f->target = fight.fighters[f->selected].focus;
            memset(f->hidden,0,sizeof(f->hidden));
        } else prepareTracks();
    }
    if (!engaged) {
        if (f->clock >= fight.mapAt) {
            fight.mapAt = f->clock+.15f;
            fight.dirty = true;
        }
        // Out of combat, apply treatments and buffs without starting initiative.
        for (int i = 0; i < f->allies; ++i) {
            Member *m = &fight.members[i];
            if (!m->count) continue;
            Order order = *queued(m,0);
            if (order.move != REPAIR) continue;
            if (order.force > HEAL || needsHealing(i,order.force)) {
                startAction(i,order);
                actorsSound(RESTORE);
                contact(i);
            } else popOrder(i);
            fight.dirty = true;
        }
        return true;
    }
    if (!fight.seen) {
        fight.seen = true;
        if (!ordered) {
            pauseBattle(true);
            return true;
        }
    }
    fight.roundTime += dt;
    if (fight.roundTime >= ROUND_TIME) {
        fight.roundTime -= ROUND_TIME;
        ++fight.round;
        fight.dirty = true;
    }
    for (int i = 0; i < f->count && fight.finalFall < 0; ++i)
        if (fight.fighters[i].hp) doAction(i,dt);
    return true;
}

enum { LEFT = 27, SPAN = 266, GAP = 4, ENEMY_Y = 47, PARTY_Y = 83, CARD_HEIGHT = 34, RED = 0xfb69 };
enum { BOOK_BUTTON = BACK+1 };
static const struct { u32 key; int x, y, width; const char *cap, *name; } buttons[] = {
    [ATTACK]     = {KEY_A,      27, 148,  64, "A", "Attack"},
    [POWER]      = {KEY_X,      94, 148,  64, "X", "Power"},
    [RAPID]      = {KEY_Y,     161, 148,  64, "Y", "Rapid"},
    [PRECISE]    = {KEY_ZL,    228, 148,  65, "ZL","Sniper"},
    [REPAIR]     = {KEY_R,      27, 177,  86, "R", "Repair"},
    [PAUSE]      = {KEY_L,     117, 177,  86, "L", "Pause"},
    [RETREAT]    = {KEY_B,     207, 177,  86, "B", "Leave"},
    [UNDO]       = {KEY_DLEFT, 236, 119,  57, "<", "Undo"},
    [RETRY]      = {KEY_A,      27, 177, 131, "A", "Retry"},
    [BACK]       = {KEY_B,     162, 177, 131, "B", "Leave"},
    [BOOK_BUTTON] = {KEY_START, 27, 119, 82, "", "Abilities"}
};

static bool pressed(int cmd, u32 down, touchPosition touch) {
    int x = touch.px-buttons[cmd].x, y = touch.py-buttons[cmd].y;
    return (down & buttons[cmd].key) || ((down & KEY_TOUCH) &&
           x >= 0 && x < buttons[cmd].width && y >= 0 && y < 27);
}

typedef struct { int x, y, width; } Card;
static Card card(int i) {
    const Formation *f = &fight.frame;
    bool enemy = i >= f->allies;
    int step = (SPAN+GAP)/(enemy ? f->count-f->allies : f->allies);
    return (Card){LEFT+step*(enemy ? i-f->allies : i),enemy ? ENEMY_Y : fight.engaged ? PARTY_Y : 128,step-GAP};
}

static void selectActor(int i) {
    Formation *f = &fight.frame;
    if (i < f->allies) f->selected = i;
    else fight.fighters[f->selected].focus = i;
    f->target = fight.engaged ? fight.fighters[f->selected].focus : -1;
}

static bool usable(int cmd, enum Power power) {
    const Formation *f = &fight.frame;
    int i = f->selected;
    Member *m = &fight.members[i];
    if (m->count == SLOTS) return false;
    if (!power) return cmd == REPAIR ? freeKits() > 0 && (fight.engaged || needsHealing(i,false)) : f->target >= 0;
    if (power == HEAL && !fight.engaged && !needsHealing(i,true)) return false;
    if (!(trained(i)->known & BIT(power)) || freeForce(m) < (int)spells[power].cost) return false;
    if (power == CAMOUFLAGE) return !fight.engaged;
    if (!offensive(power)) return true;
    return f->target >= 0 && (power != FEAR || !fight.fighters[f->target].actor->droid);
}

static void enqueue(int cmd, enum Power power) {
    if (!usable(cmd,power)) return;
    Formation *f = &fight.frame;
    int i = f->selected;
    Member *m = &fight.members[i];
    bool enemy = cmd != REPAIR || offensive(power);
    if (enemy) f->disengaged[i] = false;
    *queued(m,m->count) = (Order){cmd,enemy ? f->target : i,power};
    ++m->count;
}

static void controls(u32 down, touchPosition touch) {
    Formation *f = &fight.frame;
    fight.dirty = true;
    if (pressed(PAUSE,down,touch)) {
        pauseBattle(!fight.paused);
        return;
    }
    if (down & KEY_TOUCH) {
        if (fight.engaged && touch.px >= 111 && touch.px < 235 && touch.py >= 120 && touch.py < 145) {
            Member *m = &fight.members[f->selected];
            int slot = (touch.px-111)/31;
            if (slot < m->count) {
                for (int j = slot+1; j < m->count; ++j) *queued(m,j-1) = *queued(m,j);
                --m->count;
            }
            return;
        }
        int limit = fight.engaged ? f->count : f->allies;
        for (int i = 0; i < limit; ++i) {
            Card c = card(i);
            if (touch.px < c.x || touch.px >= c.x+c.width || touch.py < c.y || touch.py >= c.y+CARD_HEIGHT) continue;
            if (fight.fighters[i].hp) selectActor(i);
            return;
        }
    }
    if (down & (KEY_DUP|KEY_DDOWN)) selectActor(nextLiving(f->selected,down & KEY_DUP ? -1 : 1));
    if ((down & KEY_DRIGHT) && f->target >= 0) selectActor(nextLiving(f->target,1));
    Member *m = &fight.members[f->selected];
    if (down & KEY_SELECT) {
        m->count = 0;
        fight.fighters[f->selected].secondAttack = false;
        f->disengaged[f->selected] = true;
        ActionTrack *t = &f->action[f->selected];
        if (t->move != REPAIR && t->elapsed >= 0 && t->elapsed < FIRE_TIME)
            t->elapsed = HALF_ROUND;
    } else if ((down & KEY_START) || (fight.engaged && pressed(BOOK_BUTTON,down,touch)) ||
               (!fight.engaged && ((down & KEY_A) || pressed(REPAIR,down,touch)))) {
        fight.browsing = true;
        fight.resumeTravel = !fight.engaged && !fight.paused;
        fight.tab = fight.row = 0;
        pauseBattle(true);
    } else if (fight.engaged && pressed(UNDO,down,touch)) {
        if (m->count) --m->count;
    } else if (down & KEY_ZR) enqueue(REPAIR,HEAL);
    else if (fight.engaged) {
        for (int cmd = ATTACK; cmd <= REPAIR; ++cmd)
            if (pressed(cmd,down,touch)) { enqueue(cmd,NO_POWER); break; }
    }
}

static bool leave(void) {
    active = false;
    actorsClose();
    fieldClose();
    return true;
}

enum { ACTIONS_TAB, FEATS_TAB, SKILLS_TAB, BOOK_TABS, PAGE_ROWS = 4 };
typedef struct {
    const char *name;
    int command, image;
    enum Power power;
    bool enabled;
} Choice;

static int bookCount(void) {
    const Training *t = trained(fight.frame.selected);
    if (fight.tab == SKILLS_TAB) return 8;
    if (fight.tab == FEATS_TAB) return t->count;
    return __builtin_popcount(t->known) + (fight.engaged ? 5 : 1);
}

static int icon(enum Command cmd);

static Choice choice(int row) {
    int i = fight.frame.selected;
    const Training *t = trained(i);
    const CrewActor *a = fight.fighters[i].actor;
    if (fight.tab != ACTIONS_TAB) {
        const Ability *item = fight.tab == SKILLS_TAB ? &skills[row] : &t->feats[row];
        int cmd = -1;
        if (fight.tab == FEATS_TAB && (item->id == 8 || item->id == 31))
            cmd = (item->id == 31) == a->ranged ? PRECISE : -2;
        return (Choice){item->name,cmd,item->image,NO_POWER,cmd >= 0 && usable(cmd,NO_POWER)};
    }
    for (int p = 1; p < POWERS; ++p) {
        if (!(t->known & BIT(p))) continue;
        if (!row--) return (Choice){spells[p].name,REPAIR,9+p,p,usable(REPAIR,p)};
    }
    static const char *const attacks[] = {
        "Attack", "Power Blast", "Rapid Shot", "Sniper Shot",
        "Attack", "Power Attack", "Flurry", "Critical Strike", "Repair", "Medpac"
    };
    int cmd = fight.engaged ? row : REPAIR;
    int image = icon(cmd);
    return (Choice){attacks[image],cmd,image,NO_POWER,usable(cmd,NO_POWER)};
}

static void closeBook(void) {
    fight.browsing = false;
    if (fight.resumeTravel) pauseBattle(false);
}

static void bookInput(u32 down, touchPosition touch) {
    fight.dirty = true;
    int count = bookCount(), page = fight.row/PAGE_ROWS;
    int pages = (count+PAGE_ROWS-1)/PAGE_ROWS;
    bool tap = (down & KEY_TOUCH) && touch.px >= 27 && touch.px < 293;
    if (tap && touch.py >= 195 && touch.py < 222)
        down |= touch.px < 96 ? KEY_L : touch.px >= 224 ? KEY_R : KEY_B;
    if (down & (KEY_B|KEY_START)) { closeBook(); return; }
    if (tap && touch.py >= 38 && touch.py < 65) {
        fight.tab = (touch.px-27)/90;
        fight.row = 0;
    } else if (down & (KEY_DLEFT|KEY_DRIGHT)) {
        fight.tab = (fight.tab+(down & KEY_DRIGHT ? 1 : BOOK_TABS-1))%BOOK_TABS;
        fight.row = 0;
    } else if (down & (KEY_L|KEY_R)) {
        fight.row = ((page+(down & KEY_R ? 1 : pages-1))%pages)*PAGE_ROWS;
    } else if (down & (KEY_DUP|KEY_DDOWN)) {
        fight.row = (fight.row+(down & KEY_DDOWN ? 1 : count-1))%count;
    } else {
        if (tap && touch.py >= 66 && touch.py < 194) {
            int row = page*PAGE_ROWS+(touch.py-66)/32;
            if (row >= count) return;
            fight.row = row;
        } else if (!(down & KEY_A)) return;
        Choice c = choice(fight.row);
        if (!c.enabled) return;
        enqueue(c.command,c.power);
        closeBook();
    }
}

static void bookHud(void) {
    static const char *const tabs[] = {"Actions","Feats","Skills"};
    const Formation *f = &fight.frame;
    int i = f->selected, count = bookCount(), page = fight.row/PAGE_ROWS;
    Member *m = &fight.members[i];
    char text[48];
    snprintf(text,sizeof(text),"%d %s  %d/%d",freeForce(m),languageText("FP"),m->count,SLOTS);
    uiLabel(201,22,92,text,MINT);
    for (int j = 0; j < BOOK_TABS; ++j) uiButton(27+j*90,38,86,tabs[j],fight.tab == j);
    for (int j = 0; j < PAGE_ROWS; ++j) {
        int row = page*PAGE_ROWS+j, y = 66+32*j;
        if (row >= count) break;
        Choice c = choice(row);
        bool selected = row == fight.row;
        uiRect(27,y,266,31,selected ? 0x1269 : 0x0965);
        if (fight.tab == ACTIONS_TAB) uiBlit(32,y+4,22,22,icons[c.image]);
        else uiBlit(27,y,32,32,portraits[c.image]);
        uiLabel(62,y+8,160,c.name,selected ? GOLD : c.enabled ? MINT : PALE);
        const char *label = text;
        if (fight.tab == SKILLS_TAB) {
            snprintf(text,sizeof(text),"%s %d",languageText("Total"),skillTotal(i,row));
        } else if (c.command == -2) label = "Weapon";
        else if (c.command < 0) label = "Passive";
        else if (m->count == SLOTS) label = "Full";
        else if (c.power == CAMOUFLAGE) label = fight.engaged ? "Travel" : f->hidden[i] ? "Off" : "On";
        else if (c.power == FEAR && f->target >= 0 && fight.fighters[f->target].actor->droid) label = "Immune";
        else if (c.power) {
            float until = c.power == BURST ? f->speedUntil[i] : c.power == RESIST ? fight.fighters[i].resistUntil : 0;
            if (until > f->clock) snprintf(text,sizeof(text),"%ds",(int)ceilf(until-f->clock));
            else snprintf(text,sizeof(text),"%lu %s",(unsigned long)spells[c.power].cost,languageText("FP"));
        } else if (c.command == REPAIR) snprintf(text,sizeof(text),"x%d",freeKits());
        else label = c.enabled ? "Queue" : "Battle";
        uiLabel(226,y+8,65,label,c.enabled ? MINT : DIM);
    }
    uiButton(27,195,66,"<",false);
    snprintf(text,sizeof(text),"%s  %d/%d",languageText("Back"),page+1,(count+PAGE_ROWS-1)/PAGE_ROWS);
    uiButton(96,195,128,text,false);
    uiButton(227,195,66,">",false);
}

bool battleInput(u32 down, touchPosition touch, float dt) {
    if (fight.defeated) {
        if (pressed(BACK,down,touch)) return leave();
        if (pressed(RETRY,down,touch)) begin();
        return false;
    }
    if (fight.browsing) {
        if (down) bookInput(down,touch);
        return false;
    }
    if (down && fight.finalFall < 0) {
        if (pressed(RETREAT,down,touch)) return leave();
        controls(down,touch);
    }
    if (!fight.paused && !advance(dt)) return leave();
    return false;
}

static void fighterHud(int i) {
    const Formation *f = &fight.frame;
    const Fighter *p = &fight.fighters[i];
    const CrewActor *a = p->actor;
    Card c = card(i);
    bool enemy = i >= f->allies;
    bool selected = p->hp && (i == f->selected || i == f->target);
    u16 tint = !p->hp ? DIM : enemy ? RED : MINT;
    uiRect(c.x,c.y,c.width,CARD_HEIGHT,selected ? GOLD : enemy ? 0x8226 : 0x23ed);
    uiRect(c.x+1,c.y+1,c.width-2,CARD_HEIGHT-2,selected ? 0x1206 : 0x0965);
    uiBlit(c.x+1,c.y+1,32,32,portraits[a->portrait]);
    char text[32];
    if (enemy) {
        uiRect(c.x+1,c.y+1,11,14,0x3903);
        snprintf(text,sizeof(text),"%d",i-f->allies+1);
        uiLabel(c.x+3,c.y+1,8,text,selected ? GOLD : PALE);
    } else {
        for (int j = 0; j < fight.members[i].count; ++j)
            uiRect(c.x+3+j*7,c.y+29,6,3,GOLD);
    }
    int x = c.x+36, width = c.width-39;
    if (p->hp && p->feedbackUntil) {
        snprintf(text,sizeof(text),"%+d %s",p->change,languageText("HP"));
        uiLabel(x,c.y+1,width,p->change ? text : "Miss",p->change > 0 ? MINT : GOLD);
    } else if (f->stunned[i] && p->hp) uiLabel(x,c.y+1,width,"Stunned",GOLD);
    else if (f->disengaged[i] && p->hp) uiLabel(x,c.y+1,width,"Disengaged",DIM);
    else uiLabel(x,c.y+1,width,a->name,tint);
    snprintf(text,sizeof(text),"%d/%u",p->hp,a->hp);
    uiLabel(x,c.y+14,width,p->hp ? text : "Fallen",p->hp ? PALE : DIM);
    uiRect(x,c.y+29,width,3,0x11e7);
    if (p->hp) uiRect(x,c.y+29,(p->hp*width+a->hp-1)/a->hp,3,tint);
}

static int icon(enum Command cmd) {
    const CrewActor *a = fight.fighters[fight.frame.selected].actor;
    if (cmd == REPAIR) return a->droid ? 8 : 9;
    return (a->ranged ? 0 : 4)+cmd;
}

static void button(int cmd, bool selected) {
    const Formation *f = &fight.frame;
    Member *m = &fight.members[f->selected];
    int x = buttons[cmd].x, y = buttons[cmd].y, width = buttons[cmd].width;
    const char *name = cmd == PAUSE && fight.paused ? "Resume" : buttons[cmd].name;
    bool ranged = fight.fighters[f->selected].actor->ranged;
    if (cmd == RAPID && !ranged) name = "Flurry";
    if (cmd == PRECISE && !ranged) name = "Critical";
    char label[64];
    snprintf(label,sizeof(label),"%s %s",buttons[cmd].cap,languageText(name));
    if (cmd > REPAIR) {
        uiButton(x,y,width,cmd == BOOK_BUTTON ? name : label,selected);
        return;
    }
    uiButton(x,y,width,"",selected);
    bool enabled = m->count < SLOTS;
    int image = icon(cmd);
    uiBlit(x+3,y+2,22,22,icons[image]);
    if (cmd == REPAIR) {
        int kits = freeKits();
        enabled = enabled && kits;
        snprintf(label,sizeof(label),"R %s %d",languageText(image == 9 ? "Heal" : "Repair"),kits);
    } else enabled = enabled && f->target >= 0;
    uiLabel(x+27,y+6,width-30,cmd == REPAIR ? label : name,!enabled ? DIM : selected ? GOLD : MINT);
}

static void ordersHud(void) {
    const Formation *f = &fight.frame;
    Member *m = &fight.members[f->selected];
    int last = -1;
    if (m->count) {
        const Order *o = queued(m,m->count-1);
        last = o->force ? BOOK_BUTTON : (int)o->move;
    }
    button(BOOK_BUTTON,last == BOOK_BUTTON);
    for (int i = 0; i < SLOTS; ++i) {
        int x = 111+i*31;
        uiRect(x,120,30,25,i < m->count ? 0x23ed : 0x11e7);
        uiRect(x+1,121,28,23,0x0965);
        if (i >= m->count) continue;
        const Order *o = queued(m,i);
        uiBlit(x+1,121,22,22,icons[o->force ? 9+(int)o->force : icon(o->move)]);
        if (o->force && !offensive(o->force)) uiLabel(x+23,125,7,"+",GOLD);
        else if (o->move != REPAIR || offensive(o->force)) {
            char number[2] = {'1'+o->target-f->allies,0};
            uiLabel(x+23,125,7,number,RED);
        }
    }
    for (int i = ATTACK; i <= UNDO; ++i) button(i,i == PAUSE ? fight.paused : i == last);
    if (fight.rewardUntil) {
        char text[64];
        snprintf(text,sizeof(text),"%s  +%d XP",languageText("Victory"),fight.xp);
        uiCenter(160,206,text,GOLD);
        return;
    }
    if (fight.paused || fight.lastContact < 0 || !fight.fighters[fight.lastTarget].feedbackUntil) {
        if (f->target < 0) uiLabel(27,206,266,"Circle Pad: Move    C Stick: Look    L: Pause",DIM);
        else uiCenter(160,206,fight.engaged ? "SELECT: Disengage" : "Tap ally and target",DIM);
        return;
    }
    const ActionTrack *t = &f->action[fight.lastContact];
    const Fighter *to = &fight.fighters[fight.lastTarget];
    uiLabel(LEFT,206,75,fight.fighters[fight.lastContact].actor->name,MINT);
    uiLabel(105,206,10,">",DIM);
    uiLabel(118,206,75,to->actor->name,PALE);
    if (to->change) {
        char text[64];
        const char *result = to->change > 0 ? "Heal" : t->critical ? "Critical" : "Hit";
        snprintf(text,sizeof(text),"%s %+d",languageText(result),to->change);
        uiLabel(197,206,96,text,GOLD);
    } else uiLabel(197,206,96,"Miss",DIM);
}

void battleHud(void) {
    if (!fight.dirty) return;
    fight.dirty = false;
    const Formation *f = &fight.frame;
    char text[48];
    uiBegin(true);
    uiLabel(LEFT,22,95,fight.fighters[f->selected].actor->name,MINT);
    snprintf(text,sizeof(text),"%s %d",languageText("Round"),fight.round);
    uiLabel(127,22,66,fight.paused ? "Paused" : fight.engaged ? text : "Travel",GOLD);
    if (fight.browsing) {
        bookHud();
        uiPresent();
        return;
    }
    if (!fight.engaged) {
        uiLabel(207,22,86,f->hidden[f->selected] ? "Stealth" : area->module,MINT);
        fieldMap(f);
        for (int i = 0; i < f->allies; ++i) fighterHud(i);
        uiButton(27,177,86,"Abilities",false);
        button(PAUSE,fight.paused);
        button(RETREAT,false);
        if (fight.rewardUntil) {
            snprintf(text,sizeof(text),"%s  +%d XP",languageText("Victory"),fight.xp);
            uiCenter(160,206,text,GOLD);
        } else uiLabel(27,206,266,"Circle Pad: Move    C Stick: Look    L: Pause",DIM);
        uiPresent();
        return;
    }
    if (f->target >= 0) uiLabel(198,22,95,fight.fighters[f->target].actor->name,RED);
    for (int i = 0; i < f->count; ++i) fighterHud(i);
    if (fight.defeated) {
        uiCenter(160,138,"Defeat",RED);
        button(RETRY,true);
        button(BACK,false);
    } else if (fight.finalFall < 0) ordersHud();
    else {
        const Fighter *p = &fight.fighters[fight.finalFall];
        uiCenter(160,138,p->actor->name,PALE);
        uiCenter(160,160,"Fallen",DIM);
    }
    uiPresent();
}
