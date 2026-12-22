#include "paths.h"
#include "cast.h"
#include "nav.h"
#include "sheets.h"
#include "skirmish.h"

Sector sector;
static unsigned swings;
enum { A=1,B=2,DOWN=128,X=1024 };
static bool key(unsigned k) { return sheetsInput(k,(touchPosition){0}); }
static void animate(uint32_t actor,int animation,float rate,float duration) {
    (void)duration;
    if (actor==worldPC() && animation==CAST_SWING && rate>0) ++swings;
}
static void terrain(const char *suffix) {
    uint32_t size;
    FILE *f=fixture(suffix,&size);
    assert(size%sizeof(Cell)==0);
    sector.count=size/sizeof(Cell);
    sector.cells=malloc(size);
    assert(sector.cells && fread(sector.cells,size,1,f));
    fclose(f);
    assert(navOpen());
    hooks.sight=navWorldSight;
    hooks.move=navWorldMove;
    hooks.animate=animate;
    hooks.kill=skirmishKill;
}
static void leave(void) {
    navClose(); free(sector.cells); sector=(Sector){0};
}
static void bash(uint32_t id,bool refused) {
    uint32_t pc=worldPC();
    WorldObject *lock=worldGet(id);
    assert(lock && (lock->flags&WF_LOCKED) && worldTarget(id,false)==id);
    int hp=lock->hp;
    Request r;
    worldUse(id);
    assert(worldPoll(&r) && r.kind==REQ_UNLOCK && r.actor==id);
    sheetsRequest(r); key(DOWN); assert(key(A));
    assert(worldPoll(&r) && r.kind==REQ_COMBAT && r.target==id);
    skirmishStart(r.actor,r.target);
    swings=0;
    bool bark=false,damaged=false;
    for (int i=0;i<600 && world.combat;++i) {
        assert(!skirmishPaused());
        skirmishStep(.05f); worldTick(.05f);
        if (lock->hp<hp && lock->hp>0) damaged=true;
        while (worldPoll(&r)) {
            assert(refused && !bark && r.kind==REQ_MESSAGE && strstr(worldText(r.a),"plasma torch"));
            bark=true;
        }
    }
    assert(!world.combat && !area.actors[pc].attack && !area.actors[pc].action);
    if (refused) {
        assert(bark && swings==1 && lock->hp==hp && (lock->flags&WF_LOCKED) && !(lock->flags&WF_OPEN));
    } else {
        assert(swings>=2 && damaged && !(lock->flags&WF_LOCKED));
    }
}
static void footlocker(void) {
    prologue(false); settle(); chooseText("Continue the Prologue");
    useTag("PlsCylSpk"); sheetsRequest(interaction); assert(key(X)); settle();
    useTag("comcon"); chooseText("Slice the system"); chooseText("Open the Main Hold"); chooseText("Log out");
    waitFrames(40); settle();
    assert(!worldBashable(worldGet(byTag("engine_door"))) && !worldBashable(worldGet(byTag("locker_locked"))));
    terrain(".001ebo.nav");
    uint32_t box=byTag("fl_spikes");
    worldGet(worldPC())->pos=(WorldPos){43.6f,46.1f,1.8f,180};
    settle();
    bash(box,false);
    assert(worldLocal(box,55,true));
    worldUse(box);
    Request r;
    assert(worldPoll(&r) && r.kind==REQ_CONTAINER && r.actor==box);
    sheetsRequest(r); assert(key(X));
    assert(worldGet(byTag("brokenitem"))->owner==world.members.player);
    leave();
}
static void medicalBay(void) {
    prologue(false); settle(); chooseText("Skip the Prologue");
    assert(!strcmp(world.module,"101per"));
    assert(!worldBashable(worldGet(byTag("MorgueDoor"))) && !worldBashable(worldGet(byTag("MedClosetDoor"))));
    useTag("MedCom"); chooseText("medical bay functions"); chooseText("unlock door to morgue"); chooseText("log out");
    uint32_t torch=byTag("PlasmaTorch");
    uint32_t corpse=worldGet(torch)->owner;
    worldGet(worldPC())->pos=position(corpse);
    useObject(corpse); assert(interaction.kind==REQ_CONTAINER);
    sheetsRequest(interaction); assert(key(X)); settle();
    for (int i=0;i<3;i++) choose(0);
    chooseText("Harbinger");
    for (int i=0;i<6;i++) choose(0);
    chooseText("return soon");
    assert(worldNumber("101PER_Talk_Kreia") && worldGet(torch)->owner==worldPC());
    expectStage("RecoverEbonHawk",10);
    terrain(".101per.nav");
    uint32_t door=byTag("MedBayDoor"),pc=worldPC();
    WorldPos start={-20.9f,-7.1f,9.05f,-125};
    worldGet(pc)->pos=start; settle();
    assert(worldBlocking(start,position(door))==door && !navWorldSight(start,position(door)));
    assert(membersSlot(pc,4)==W_INVALID);
    bash(door,true);
    assert(worldDistance(position(pc),start)>.2f);
    sheetsOpen(1); key(X); key(A); assert(key(B));
    assert(membersSlot(pc,4)==torch);
    FILE *save=tmpfile();
    assert(save && worldSave(save)); rewind(save); assert(worldRestore(save)); fclose(save);
    int xp=worldGet(pc)->xp;
    bash(door,false);
    assert(world.lastWeapon==torch && worldGet(pc)->xp==xp+100);
    assert((worldGet(door)->flags&WF_OPEN) && !worldBlocking(start,position(door)));
    WorldPos exit={-23.1f,-10.2f,9.05f,0};
    assert(navWorldSight(start,exit));
    worldWalk(pc,exit,4);
    assert(worldDistance(position(pc),exit)<.15f);
    leave();
}
void cases(void) {
    uint32_t size;
    FILE *rules=fixture(".skirmish",&size); assert(skirmishLoad(rules)); fclose(rules);
    FILE *sheet=fixture(".sheets",&size); assert(sheetsLoad(sheet,size));
    medicalBay(); footlocker();
    sheetsExit(); fclose(sheet);
}
