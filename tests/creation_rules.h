#pragma once
#include "creation.h"
#include "plot.h"
#include <assert.h>
#include <string.h>

static bool creationHasFeat(const WorldObject *o,int id) {
    return o->feats[id/32] & (1u<<(id%32));
}

static void creationRulesTest(void) {
    WorldObject o;
    plotExile(&o);
    strcpy(o.name,"Jedi"); o.gender=1; o.appearance=99;

    Creation c={.stats={8,8,8,8,8,8},.feat=4}; // Guardian, Heavy Armor
    assert(creationAttributes(&c)==30 && creationSkills(&c)==4);
    assert(!creationChange(&c,false,0,-1));
    for (int i=0;i<10;++i) assert(creationChange(&c,false,0,1));
    assert(creationAttributes(&c)==14 && !creationChange(&c,false,0,1));
    for (int i=0;i<9;++i) assert(creationChange(&c,false,1,1));
    assert(creationAttributes(&c)==1 && !creationChange(&c,false,1,1));
    assert(c.stats[1]==17 && !creationApply(&c,&o));
    assert(creationChange(&c,false,2,1) && creationAttributes(&c)==0);

    // At INT 8 a Guardian still gets four points. They buy two ranks
    // cross-class, or can be held over to the first level-up.
    assert(creationChange(&c,true,0,1) && creationChange(&c,true,0,1));
    assert(!creationChange(&c,true,1,1) && creationSkills(&c)==0);
    assert(creationChange(&c,true,0,-1) && creationApply(&c,&o));
    assert(o.skills[0]==1 && o.reserved==2 && o.hp==34 && o.fp==2);
    assert(o.gender==1 && o.appearance==99 && !strcmp(o.name,"Jedi"));
    assert(creationHasFeat(&o,4) && creationHasFeat(&o,6) && creationHasFeat(&o,101));
    assert(creationHasFeat(&o,11) && creationHasFeat(&o,206) && !creationHasFeat(&o,205));
    assert(!creationHasFeat(&o,98)); // No leftover Sentinel immunity.

    creationQuick(&c,1);
    assert(c.skills[6]==4 && !creationSkills(&c));
    assert(creationChange(&c,false,3,-1) && creationSkills(&c)==16);
    creationRecommendSkills(&c);
    assert(c.skills[2]==4 && c.skills[0]==4 && c.skills[4]==4 && c.skills[3]==4 && !c.skills[6]);
    assert(creationChange(&c,false,3,-1) && !creationSkills(&c)); // Same INT modifier.
    c.stats[0]=c.stats[1]=8; c.stats[3]=18;
    creationRecommendSkills(&c);
    assert(c.skills[1]==2 && !creationSkills(&c));
    assert(creationChange(&c,true,6,-1) && creationChange(&c,true,6,-1));
    assert(!creationChange(&c,true,0,1) && !creationChange(&c,true,1,1)); // Both rank caps.
    assert(creationSkills(&c)==2 && creationApply(&c,&o));
    assert(o.hp==36 && o.reserved==2 && creationHasFeat(&o,84));

    creationQuick(&c,2);
    int ids[384],count=creationFeats(&c,ids);
    bool available[384]={0};
    for (int i=0;i<count;++i) {
        assert(!i || ids[i]>ids[i-1]);
        available[ids[i]]=true;
    }
    // Consular has Light, can take Medium, but cannot skip to Heavy or
    // take Improved Flurry just because Flurry was granted at creation.
    assert(!available[5] && available[6] && !available[4] && !available[91]);
    assert(available[113] && c.feat==113 && creationApply(&c,&o));
    assert(o.saves[1]==1 && o.saves[2]==2 && o.fp==12 && o.hp==33);
    c.feat=4;
    assert(!creationApply(&c,&o) && creationHasFeat(&o,113) && !creationHasFeat(&o,4));
    c.feat=-1;
    assert(!creationApply(&c,&o));
}
