#include "paths.h"

static void recruitAtton(void) {
    NcsValue args[]={{.type='i',.i=0},{.type='s',.s="p_atton"}},result={0};
    assert(membersAction(worldPC(),697,args,2,&result));
    assert(membersJoin(0));
}

static void defeat(const char *tag) {
    for (unsigned i=0;;++i) {
        uint32_t id=worldFind(tag,i,W_CREATURE);
        assert(worldGet(id));
        if (worldGet(id)->hp<=0) continue;
        assert(effectsDamage(worldPC(),id,1000,FX_UNIVERSAL,0)>0);
        settle();
        return;
    }
}

static void release(void) {
    fresh("202tel"); settle();
    for (int i=0;i<4;i++) choose(0);
    defeat("202_rem");
    for (int i=0;i<7;i++) choose(0);
    assert(!conversation && !strcmp(world.module,"203tel"));
    recruitAtton();
}

static void rescue(void) {
    warp("202tel",NULL); settle(); stepAt("tr_mercs");
    chooseText("What's going on here");
    chooseText("hear his side");
    chooseText("leave now");
    chooseText("You asked for it");
    defeat("merc01"); defeat("merc01");
    assert(worldNumber("202TEL_Mercs")==2);
    chooseText("some sort of reward");
    int credits=world.credits;
    chooseText("Is that all");
    chooseText("get out of here");
    // Entry 6 promises 200 in both editions, but vanilla passes 100 to a_givecredits.
    assert(!conversation && world.credits==credits+(restored ? 200 : 100));
}

static void exchange(void) {
    fresh("208tel"); settle(); recruitAtton();
    defeat("DrdBdyGrd"); defeat("DrdBdyGrd"); choose(0); choose(1); choose(2);
    defeat("GamGuardLux"); defeat("GamGuardLux"); defeat("GamGuardLuxB");
    defeat("hidden_turret"); defeat("hidden_turret"); defeat("203_Slusk"); defeat("203_Luxa");
    assert(worldNumber("203TEL_Total_Number")==7);
    chooseText("Why do you say that");
    chooseText("We can't worry about that now");
    assert(!conversation);
}

// The PC modules ship this trigger template but do not place it in the GIT.
// Exercise the script and its DLG as an isolated resource, not a campaign route.
static void warning(void) {
    assert(!conversation);
    uint32_t id=worldSpawn("newgeneric011",W_TRIGGER,position(worldPC()),0,1);
    assert(worldGet(id));
    assert(worldEvent(id,WE_ENTER,worldPC()));
    for (int i=0;i<20 && !conversation;i++) waitFrames(1);
    assert(conversation);
    const TalkNode *n=talk_current(conversation);
    assert(n && !strcasecmp(n->speaker,"Atton") && strstr(n->text,"Something doesn't feel right"));
    for (int i=0;i<100 && conversation && talk_current(conversation)->index!=0;i++) waitFrames(1);
    assert(conversation && talk_current(conversation)->index==0 && !talk_current(conversation)->reply);
    settle();
    assert(!conversation);
}

void cases(void) {
    release();
    rescue();
    exchange();

    release();
    worldSetNumber("203TEL_Merc_Attack",2);
    // c_fp checks FORCE_POWER_PRECOGNITION (spells.2da row 178).
    worldGet(worldPC())->spells[178/32]|=1u<<(178%32);
    warning();
    warp("209tel",NULL); settle();
    expectStage("merc_attack",10);
    warning();
}
