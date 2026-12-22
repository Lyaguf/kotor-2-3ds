#include "creation.h"
#include <string.h>

enum { JOBS=3, FEATS=384 };
typedef struct {
    uint16_t recommended;
    uint8_t id,points,classSkills,hitDie,forceDie,saves[3],stats[6],priority[8];
    uint32_t granted[12],choices[12];
} Jedi;
static struct {
    char magic[4];
    Jedi jobs[JOBS];
    struct { uint32_t name,description; } feats[FEATS];
} rules;
_Static_assert(sizeof rules==4+120*JOBS+8*FEATS,"character creation layout");

static bool selectable(const Jedi *job,int feat) {
    return (unsigned)feat<FEATS && (job->choices[feat/32] & (1u<<(feat%32)));
}

bool creationLoad(FILE *file,uint32_t bytes) {
    if (bytes!=sizeof rules || !fread(&rules,sizeof rules,1,file) || memcmp(rules.magic,"CHR1",4)) return false;
    for (int j=0;j<JOBS;++j) {
        const Jedi *job=rules.jobs+j;
        if (job->id>=17 || !selectable(job,job->recommended)) return false;
        for (int i=0;i<8;++i) if (job->priority[i]>=8) return false;
    }
    return true;
}

int creationAttributes(const Creation *c) {
    static const uint8_t cost[]={0,1,2,3,4,5,6,8,10,13,16};
    int points=30;
    for (int i=0;i<6;++i) {
        int score=c->stats[i];
        if (score<8 || score>18) return -1;
        points-=cost[score-8];
    }
    return points;
}

static int modifier(int score) { return score/2-5; }

int creationSkillCost(const Creation *c,int i) {
    if ((unsigned)c->job>=JOBS || (unsigned)i>=8) return 0;
    return rules.jobs[c->job].classSkills & (1u<<i) ? 1 : 2;
}

static int skillBudget(const Creation *c) {
    int points=rules.jobs[c->job].points+modifier(c->stats[3]);
    return 4*(points<1 ? 1 : points);
}

int creationSkills(const Creation *c) {
    if ((unsigned)c->job>=JOBS || c->stats[3]<8 || c->stats[3]>18) return -1;
    int points=skillBudget(c);
    for (int i=0;i<8;++i) {
        int cost=creationSkillCost(c,i);
        if (c->skills[i]<0 || c->skills[i]>4/cost) return -1;
        points-=cost*c->skills[i];
    }
    return points;
}

void creationRecommendSkills(Creation *c) {
    const Jedi *job=rules.jobs+c->job;
    memset(c->skills,0,sizeof c->skills);
    int points=skillBudget(c);
    for (int n=0;n<8 && points>=4;++n,points-=4) {
        int i=job->priority[n];
        c->skills[i]=4/creationSkillCost(c,i);
    }
}

void creationQuick(Creation *c,int job) {
    const Jedi *j=rules.jobs+job;
    c->job=job;
    for (int i=0;i<6;++i) c->stats[i]=j->stats[i];
    c->feat=j->recommended;
    creationRecommendSkills(c);
}

bool creationChange(Creation *c,bool skill,int index,int delta) {
    if ((unsigned)c->job>=JOBS || (delta!=1 && delta!=-1) || (unsigned)index>=(skill ? 8u : 6u)) return false;
    int *value=skill ? &c->skills[index] : &c->stats[index];
    *value+=delta;
    if ((skill ? creationSkills(c) : creationAttributes(c))<0) {
        *value-=delta;
        return false;
    }
    if (!skill && index==3 && delta<0 && creationSkills(c)<0) memset(c->skills,0,sizeof c->skills);
    return true;
}

int creationFeats(const Creation *c,int *ids) {
    if ((unsigned)c->job>=JOBS) return 0;
    int count=0;
    for (int i=0;i<FEATS/32;++i) {
        uint32_t bits=rules.jobs[c->job].choices[i];
        for (;bits;bits&=bits-1) ids[count++]=32*i+__builtin_ctz(bits);
    }
    return count;
}

const char *creationFeatName(int id) {
    return (unsigned)id<FEATS && rules.feats[id].name ? worldText(rules.feats[id].name) : "";
}
const char *creationFeatDescription(int id) {
    return (unsigned)id<FEATS && rules.feats[id].description ? worldText(rules.feats[id].description) : "";
}

bool creationApply(const Creation *c,WorldObject *o) {
    if ((unsigned)c->job>=JOBS || creationAttributes(c)!=0) return false;
    const Jedi *job=rules.jobs+c->job;
    int left=creationSkills(c);
    if (left<0 || !selectable(job,c->feat)) return false;
    o->classes[0]=job->id;
    o->level=o->levels[0]=1;
    for (int i=0;i<6;++i) o->stats[i]=c->stats[i];
    for (int i=0;i<8;++i) o->skills[i]=c->skills[i];
    o->reserved=left;
    memcpy(o->feats,job->granted,sizeof o->feats);
    o->feats[c->feat/32]|=1u<<(c->feat%32);
    // War Veteran adds 25 once; Toughness adds one per level. Save checks
    // apply their own ability and Conditioning bonuses to the base values.
    o->hp=o->maxHP=25+job->hitDie+modifier(c->stats[2])+(c->feat==84);
    o->fp=o->maxFP=job->forceDie+modifier(c->stats[4])+modifier(c->stats[5]);
    for (int i=0;i<3;++i) o->saves[i]=job->saves[i];
    return true;
}
