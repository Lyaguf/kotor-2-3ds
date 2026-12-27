#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include "../src/skirmish.c"

static void reset(void) {
    skirmishExit();
    worldInit((WorldHooks){.kill=skirmishKill,.feat=skirmishFeat,.balance=skirmishBalance},147);
    strcpy(world.module,"101per");
    game.reputation[0][1]=game.reputation[1][0]=0;
    game.reputation[0][0]=game.reputation[1][1]=100;
}
static uint32_t actor(int faction,float x) {
    uint32_t id=world.count++;
    WorldObject *o=world.objects+id;
    *o=world.objects[W_EXILE];
    o->faction=faction; o->pos.x=x;
    o->hp=o->maxHP=50;
    return id;
}
static void start(uint32_t source,uint32_t target) {
    worldAttack(source,target);
    Request r;
    assert(worldPoll(&r) && r.kind==REQ_COMBAT);
    skirmishStart(r.actor,r.target);
}
static void step(int frames) {
    for (int i=0;i<frames;i++) {
        if (!skirmishPaused()) worldTick(.05f);
        skirmishStep(.05f);
    }
}
static void recovery(void) {
    reset();
    uint32_t pc=worldPC(), foe=actor(1,8);
    uint32_t med=worldSpawn("g_i_medeqpmnt01",W_ITEM,position(pc),pc,1);
    assert(skirmishItemSpell(med)==64);
    world.objects[pc].hp=1;
    start(foe,pc);
    assert(skirmishPaused() && skirmishTarget()==foe);
    assert(skirmishUse(pc,med,pc));
    assert(!skirmishUse(pc,med,pc));
    step(20);
    assert(worldGet(med) && world.objects[pc].hp==1 && position(foe).x==8);
    fight.pause=false;
    step(1);
    assert(!worldGet(med) && world.objects[pc].hp>1 && position(foe).x<8);
}
static void encounter(void) {
    reset();
    uint32_t pc=worldPC(),guard=actor(1,20),backup=actor(1,15);
    assert(world.objects[guard].race!=5);
    world.objects[guard].stats[0]=30;
    game.random=12832;
    worldAction(guard,37,pc,(WorldPos){0},0,0);
    step(8);
    skirmishFeat(guard,pc,28);
    assert(!world.combat && !worldBusy() && !area.actors[guard].attack);
    world.objects[guard].pos.x=1.5f;
    uint32_t door=world.count++;
    world.objects[door]=(WorldObject){.type=W_DOOR,.pos={.75f,0,0,0}};
    worldAttack(guard,pc);
    assert(!world.combat && !area.actors[guard].attack);
    world.objects[door].flags|=WF_OPEN;
    world.objects[backup].flags|=WF_PERCEIVED;
    start(guard,pc);
    skirmishFeat(backup,pc,28);
    assert(fight.targets==1 && !tracks[backup].active && !area.actors[backup].attack);
    fight.pause=false;
    fight.plan[pc].hold=true;
    area.actors[pc].attack=0;
    int hp=world.objects[pc].hp;
    step(8);
    assert(tracks[guard].swings);
    world.objects[door].flags&=~WF_OPEN;
    step(40);
    assert(!world.combat && world.objects[pc].hp==hp && !area.actors[guard].attack);
    world.objects[door].flags|=WF_OPEN;
    start(guard,pc);
    fight.pause=false;
    fight.plan[pc].hold=true;
    area.actors[pc].attack=0;
    step(20);
    assert(world.objects[pc].hp<hp && !area.actors[backup].attack);
    world.objects[backup].pos.x=8;
    step(6);
    assert(area.actors[backup].attack==pc && fight.targets==2);
}
static void miningLaser(void) {
    reset();
    uint32_t pc=worldPC(),id=actor(1,8);
    WorldObject *foe=world.objects+id;
    foe->race=5; foe->classes[0]=7; foe->levels[0]=1; foe->stats[1]=8;
    foe->combat.balance=2;
    memset(foe->feats,0,sizeof foe->feats);
    foe->feats[93/32]|=1u<<(93%32);
    world.objects[worldSpawn("mininglaser",W_ITEM,position(id),id,1)].slot=RIGHT;
    world.objects[worldSpawn("g_i_crhide015",W_ITEM,position(id),id,1)].slot=17;
    skirmishBalance(id);
    Gear a=equipped(id,pc),b=equipped(pc,id);
    Order basic={.move=BASIC,.target=pc};
    assert(a.ac==8 && accuracy(&a,&b,a.main,basic,false)==-3);
    int hp=world.objects[pc].hp;
    game.random=12832; // d20=17 against Defense 14, then 1 on the d8.
    strike(id,&(Track){.order=basic,.swings=1});
    assert(area.actors[id].attackResult==1 && world.objects[pc].hp==hp-1);
}
static void opponents(void) {
    reset();
    uint32_t pc=worldPC(),first=actor(1,2),second=actor(1,3);
    uint32_t loot=worldSpawn("w_blaste_01",W_ITEM,position(first),first,1);
    world.objects[loot].slot=RIGHT;
    world.objects[first].member.challenge=1;
    start(first,pc);
    worldAttack(second,pc);
    fight.pause=false;
    step(6);
    assert(fight.targets==2);
    effectsDamage(pc,first,100,FX_UNIVERSAL,0);
    int xp=world.objects[pc].xp;
    assert(xp==rules.xp[0][1] && world.objects[loot].owner==first && world.objects[loot].slot<0);
    step(6);
    assert(world.combat && skirmishTarget()==second);
    effectsDamage(pc,first,100,FX_UNIVERSAL,0);
    assert(world.objects[pc].xp==xp);
    effectsDamage(pc,second,100,FX_UNIVERSAL,0);
    step(30);
    assert(!world.combat && !area.actors[pc].attack);
}
static void scriptOrder(void) {
    reset();
    uint32_t a=actor(0,1),b=actor(0,2);
    world.objects[a].stats[0]=50;
    world.objects[b].flags|=WF_MIN_HP;
    start(a,b);
    assert(!skirmishEngaged() && !skirmishPaused());
    step(160);
    assert(world.objects[b].hp<50 && world.objects[b].hp>=1 && !area.actors[worldPC()].attack);
    area.actors[a].attack=0;
    step(30);
    assert(!world.combat);
}
static void scriptedParty(void) {
    reset();
    uint32_t pc=worldPC(),neutral=actor(0,1);
    world.objects[pc].stats[0]=50;
    world.objects[neutral].flags|=WF_MIN_HP;
    start(pc,neutral);
    step(160);
    assert(!skirmishPaused() && world.objects[neutral].hp<50);
    assert(area.actors[pc].attack==neutral && !area.actors[neutral].attack);
    clearCommands(pc,false);
    step(30);
    assert(!world.combat);
}
static void bash(void) {
    reset();
    uint32_t door=world.count++;
    world.objects[door]=(WorldObject){.type=W_DOOR,.flags=WF_LOCKED,.hp=14,.maxHP=14,.pos={1,0,0,0}};
    world.objects[worldPC()].stats[0]=10;
    start(worldPC(),door);
    step(20);
    assert(world.objects[door].hp<14 && (world.objects[door].flags&WF_LOCKED));
    assert(world.lastWeapon==W_INVALID && !skirmishPaused());
    step(450);
    assert(world.objects[door].flags&WF_OPEN);
    assert(!(world.objects[door].flags&WF_LOCKED) && !world.combat);
    assert(!area.actors[worldPC()].action);
    reset();
    uint32_t box=world.count++;
    WorldObject *o=world.objects+box;
    *o=(WorldObject){.type=W_PLACEABLE,.flags=WF_LOCKED|WF_KEY,.hp=4,.maxHP=4,.pos={1,0,0,0}};
    assert(!validTarget(box));
    strcpy(o->scripts[WE_DAMAGE],"k_contain_bash");
    strcpy(o->key,"key_locker");
    assert(!validTarget(box));
    o->key[0]=0;
    o->flags|=WF_PLOT;
    assert(!validTarget(box));
    o->flags&=~WF_PLOT;
    assert(validTarget(box));
    skirmishKill(worldPC(),box);
    assert(!(o->flags&WF_LOCKED));
}
static void spawnScaling(void) {
    reset();
    uint32_t foe=actor(1,2);
    WorldObject *o=world.objects+foe;
    o->combat.balance=3;
    world.objects[W_EXILE].level=15;
    skirmishBalance(foe);
    int hp=o->maxHP,level=o->level;
    assert(hp>50 && o->hp==hp && level>1);
    world.objects[W_EXILE].level=18;
    skirmishBalance(foe);
    assert(o->maxHP==hp && o->level==level);
}
static int shots, impacts;
static void heard(int event,int row,const char *ref) {
    assert(event==413 && row==0);
    if (!strcmp(ref,"cb_sh_blast1")) ++shots;
    if (!strcmp(ref,"cb_ht_blastmetal")) ++impacts;
}
static void rangedRound(bool droid) {
    reset();
    uint32_t pc=worldPC(),foe=actor(1,14);
    uint32_t gun=worldSpawn(droid ? "mininglaser" : "w_blaste_01",W_ITEM,position(pc),pc,1);
    world.objects[gun].slot=RIGHT;
    if (droid) world.objects[pc].race=world.objects[foe].race=5;
    shots=impacts=0;
    hooks.audio=heard;
    world.objects[pc].stats[1]=50;
    world.objects[pc].feats[0]|=1u<<30;
    area.actors[foe].noCommand=true;
    start(pc,foe);
    assert(enqueue(pc,(Order){.target=foe,.move=RAPID,.rank=1}));
    fight.pause=false;
    step(10);
    assert(world.objects[foe].hp==50 && shots==1 && !impacts);
    step(44);
    assert(shots==2 && (droid ? impacts>0 : impacts==0));
    assert(position(pc).x==0 && world.objects[foe].hp<50 && world.lastWeapon==gun);
    assert(tracks[pc].swings==2 && !fight.plan[pc].count);
    world.combat=false;
    skirmishStep(.05f);
    assert(!skirmishEngaged() && !area.actors[pc].attack && !area.actors[pc].action);
}
static unsigned arcs;
static void shockBeam(uint32_t source,int node,uint32_t target,WorldPos at,int effect,float duration) {
    assert(source!=worldPC() && worldGet(source) && node==BODY_HAND && target==worldPC());
    assert(at.x==position(target).x && effect==2066 && duration==1);
    ++arcs;
}
static void shock(void) {
    reset();
    hooks.beam=shockBeam;
    uint32_t caster=actor(1,5),target=worldPC();
    WorldObject *o=worldGet(caster),*victim=worldGet(target);
    o->spells[43/32]|=1u<<(43%32);
    o->level=o->levels[0]=10;
    o->fp=o->maxFP=100;
    victim->hp=victim->maxHP=100;
    int cost=effectsCost(caster,43);
    assert(cost>0 && effectsCast(caster,43,target));
    assert(arcs==1 && o->fp==100-cost && victim->hp<100);
    int hp=victim->hp;
    o->fp=0;
    assert(!effectsCast(caster,43,target) && arcs==1 && victim->hp==hp);
}
int main(int argc,char **argv) {
    assert(argc==2);
    FILE *f=fopen(argv[1],"rb");
    assert(f && plotLoad(f));
    const PlotResource *r=plotFind(3,"","skirmish");
    assert(r && skirmishLoad(plotRead(r)) && ftell(f)==(long)(r->offset+r->size));
    // 3C-FD and Mira share party slot 7, but never a portrait.
    const uint16_t *droid=skirmishPortrait(57), *mira=skirmishPortrait(456);
    assert(droid && mira && memcmp(droid,mira,32*32*sizeof(*droid)));
    recovery(); encounter(); miningLaser(); opponents(); scriptOrder(); scriptedParty();
    rangedRound(false); rangedRound(true); bash(); spawnScaling();
    shock();
    skirmishExit(); worldExit(); plotFree(); fclose(f);
    return 0;
}
