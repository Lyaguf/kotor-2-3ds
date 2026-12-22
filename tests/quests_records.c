#include "paths.h"

// A return to the console alone does not tell us which recording played.
// Watch the entries actually presented by the director, retaining the harness
// tracer (including its fault checks).
static void (*trace)(const char *,const char *,int);
static const char *recording;
static int nextLine;

static void observe(const char *kind,const char *ref,int value) {
    trace(kind,ref,value);
    if (!strcmp(kind,"absent script")) {
        fprintf(stderr,"%s/%s: absent script %s\n",world.module,game.dialogue,ref);
        abort();
    }
    if (recording && !strcmp(kind,"entry") && !strcasecmp(ref,recording)) {
        assert(value==nextLine);
        ++nextLine;
    }
}

static void enter(const char *module) {
    fresh(module);
    trace=hooks.trace;
    hooks.trace=observe;
    settle();
}

static void play(const char *choice,const char *scene,int first,int last) {
    recording=scene;
    nextLine=first;
    chooseText(choice);
    recording=NULL;
    assert(nextLine==last+1);
    assert(conversation && talk_state(conversation)==TALK_CHOICES);
}

static void logOut(void) {
    chooseText("Log out");
    assert(!conversation && !worldFrozen());
}

static void readPage(const char *command,const char *clue) {
    for (unsigned j=0;j<talk_count(conversation);++j) {
        if (!strstr(talk_choice(conversation,j)->text,command)) continue;
        assert(directorAdvance(0,false,j)==TALK_PLAYING);
        assert(directorAdvance(16,false,-1)==TALK_PLAYING);
        assert(directorAdvance(30000,false,-1)==TALK_PLAYING);
        assert(strstr(talk_current(conversation)->text,clue));
        assert(directorAdvance(0,true,-1)==TALK_CHOICES);
        return;
    }
    inspectScene();
    abort();
}

static void medical(void) {
    enter("101per");
    useTag("MedCom");
    readPage("Access patient treatment","plasma burns");
    readPage("last treatment request","sedatives");
    readPage("Access medical logs","253-12");
    play("253-12","medoff",9,13);
    play("253-15","medoff",5,8);
    play("253-18","medoff",0,4);
    logOut();

    enter("152har");
    useTag("MedCon");
    chooseText("Check medical logs");
    play("Sith Wreckage Report","rmedoff",8,9);
    play("Sith Survivor","rmedoff",5,7);
    play("Emergency Broadcast","rmedoff",0,4);
    logOut();
}

static void recover(const char *tag,const char *container) {
    uint32_t item=byTag(tag),box=worldGet(item)->owner;
    assert(worldGet(box) && !strcasecmp(worldGet(box)->tag,container));
    WorldPos p=position(box); p.x-=.6f;
    worldGet(worldPC())->pos=p;
    worldUse(box); settle();
    assert(interaction.kind==REQ_CONTAINER && interaction.actor==box);
    assert(membersTransfer(item,worldPC()));
    worldEvent(box,WE_CLOSE,worldPC()); settle();
    assert(worldGet(item)->owner==worldPC());
}

static void dormitory(void) {
    enter("105per");
    worldGet(worldPC())->skills[0]=4;
    assert(worldGet(worldSpawn("g_i_progspike01",W_ITEM,position(worldPC()),worldPC(),2)));
    useTag("ShiftConsole"); chooseText("Slice the system"); chooseText("End dormitory");
    chooseText("Return to main"); chooseText("camera controls"); chooseText("Dormitory West");
    chooseText("Shut down the dormitory"); logOut();
    assert(worldNumber("105PER_Dorm_Door") && worldNumber("105PER_Poison_Gas"));
    recover("DatapadDockOff","LowCorpse");
    recover("DatapadMineForeman","Refresher");
    useTag("MinCon");
    chooseText("Insert dock officer hololog");
    play("Evacuation","dockoff",8,10);
    play("Fuel Depot Force Field","dockoff",5,7);
    play("Distress Transmission","dockoff",0,4);
    chooseText("Return to main");
    chooseText("Insert mine foreman hololog");
    play("Much Trouble","sien",10,13);
    play("Talk with Coorta Failure","sien",7,9);
    play("Must Take Action","sien",0,6);
    logOut();
}

// Unused global demo dialogue, not the campaign's 102atton. There is no
// encounter for it in the shipping mine. Use the existing comm actor and
// supply the demo's arrival gate (local 36) after the initial radio call;
// the demo's own dialogue must start and resolve EscapeMiningFacility.
static void demo(bool attack) {
    enter("102per");
    uint32_t atton=byTag("Atton");
    startTalk("Atton","attondem");
    expectStage("EscapeMiningFacility",10);
    chooseText("Are you one of the miners");
    chooseText("Explosion?");
    chooseText("Hang on");
    assert(!conversation);
    // The local marks the in-person meeting. The shipped radio actor
    // otherwise remains on the other side of the mine, outside attack range.
    worldSetLocal(atton,36,true,1);
    worldGet(atton)->pos=position(worldPC());
    worldGet(atton)->pos.x+=1;
    startTalk("Atton","attondem");
    interaction=(Request){0};
    int alignment=worldGet(worldPC())->alignment;
    if (attack) {
        chooseText("You survived?");
        expectStage("EscapeMiningFacility",90);
        chooseText("Prepare to die");
        assert(interaction.kind==REQ_COMBAT);
        assert(worldGet(worldPC())->alignment<alignment);
    } else {
        chooseText("I'm not interested");
        chooseText("It was my pleasure");
        expectStage("EscapeMiningFacility",91);
        assert(interaction.kind!=REQ_COMBAT);
        assert(worldGet(worldPC())->alignment>alignment);
    }
    assert(!conversation);
}

void cases(void) {
    medical();
    dormitory();
    demo(false);
    demo(true);
}
