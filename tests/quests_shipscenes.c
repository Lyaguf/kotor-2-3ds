#include "paths.h"

static WorldHooks original;
static const char *scene;
static int firstEntry,lastEntry;

// Keep the harness's fault checks and --trace output, including for follow-on
// cutscenes. Count only the requested DLG, not a_next_scene's next selection.
static void record(const char *kind,const char *ref,int value) {
    original.trace(kind,ref,value);
    if (!strcmp(kind,"entry") && !strcasecmp(ref,scene)) {
        if (firstEntry<0) firstEntry=value;
        lastEntry=value;
    }
}

static void aboard(const char *ref) {
    fresh("003ebo"); settle();
    scene=ref;
    firstEntry=lastEntry=-1;
    original=hooks;
    hooks.trace=record;
}

static void actor(const char *ref) {
    assert(worldGet(worldSpawn(ref,W_CREATURE,position(worldPC()),0,1)));
}

static void atChoice(int entry,int reply,const char *fragment) {
    assert(firstEntry==entry && conversation && !strcasecmp(game.dialogue,scene));
    assert(talk_state(conversation)==TALK_CHOICES);
    assert(talk_count(conversation)>(unsigned)reply);
    assert(strstr(talk_choice(conversation,reply)->text,fragment));
}

// Check both alignment gates using the actual party adjustment. These are
// DLG playback checks, not evidence that the ship dispatcher selects them.
static void alignmentScene(const char *ref,bool light) {
    aboard(ref); actor("p_baodur");
    membersAlignment(light ? 30 : -45);
    startTalk("BaoDur",ref);
    if (light) atChoice(19,0,"What are you talking about");
    else atChoice(13,0,"What is it?");
}

static void recruit(int slot,const char *ref,int influence) {
    NcsValue args[]={{.type='i',.i=slot},{.type='s',.s=ref}},result={0};
    assert(membersAction(worldPC(),697,args,2,&result) && result.i);
    args[1]=(NcsValue){.type='l',.o=worldLocation(position(worldPC()))};
    assert(membersAction(worldPC(),698,args,2,&result) && worldGet(result.o));
    world.influence[slot]=influence;
}

static void mandalore(void) {
    aboard("mand2");
    recruit(1,"p_baodur",90); recruit(2,"p_mand",80);
    worldSetBoolean("CUT_BAO_VS_MAND_1",true);
    startTalk("Mand",scene);
    assert(firstEntry==0 && lastEntry==9);
    // The final reply runs a_next_scene. Bao-Dur's influence now unlocks
    // the Malachor conversation rather than returning immediately to play.
    assert(worldNumber("CUT_BAO_MALACHOR") && conversation);
    assert(!strcasecmp(game.dialogue,"bao_malv") && talk_current(conversation)->index==0);
    assert(talk_state(conversation)==TALK_CHOICES && talk_count(conversation)==3);
    assert(strstr(talk_choice(conversation,0)->text,"What are you doing up"));
}

static void remote(void) {
    aboard("remote"); actor("p_remote");
    useTag("Remote");
    atChoice(0,1,"stop flying around");
    chooseText("stop flying around");
    assert(!conversation && worldNumber("003EBO_REMOTE_MOVE"));
}

static void betrayal(void) {
    aboard("kreia_t3"); actor("p_kreia"); actor("p_t3m4");
    worldSetNumber("003EBO_T3_Holo_Seq",1);
    startTalk("Kreia",scene);
    assert(firstEntry==0 && lastEntry==4 && !conversation);
    assert(worldNumber("003EBO_T3_Holo_Seq")==2);
}

static void training(void) {
    aboard("vissparrpc"); actor("p_kreia"); actor("p_visas");
    worldSetNumber("003_Visas_Training",1);
    worldSetNumber("003_PC_died_Vis",1);
    startTalk("Kreia",scene);
    atChoice(3,2,"catch my breath");
    assert(!worldNumber("003_PC_died_Vis"));
}

static void ratrin(void) {
    // The restored 003EBO copy is identical to 004EBO's DLG but lacks that
    // area's Ratrin template and exit scripts. Probe only its opening choices.
    aboard("ratrin");
    worldSetNumber("301NAR_Red_Eclipse_At",2);
    startTalk(NULL,scene);
    atChoice(0,0,"Get off my ship");
}

void cases(void) {
    alignmentScene("bao_ls_1",true); alignmentScene("bao_ls_2",true);
    alignmentScene("bao_ds_1",false); alignmentScene("bao_ds_2",false);
    mandalore();
    if (restored) { betrayal(); training(); ratrin(); }
    else remote();
}
