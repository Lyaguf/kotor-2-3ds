#pragma once
#include "paths.h"

static void done(void) { assert(!conversation && !worldBusy()); }

static void defeat(const char *tag) {
    unsigned hits=0;
    for (unsigned i=W_FIRST;i<world.count;i++) {
        WorldObject *o=worldGet(i);
        if (!o || o->type!=W_CREATURE || strcasecmp(tag,o->tag) || o->flags&WF_DEAD) continue;
        assert(effectsDamage(worldPC(),i,o->hp,FX_UNIVERSAL,0)>0);
        ++hits;
    }
    assert(hits);
}

static void loot(const char *container,const char *item) {
    useTag(container);
    uint32_t id=byTag(item);
    assert(worldGet(id)->owner==byTag(container));
    assert(membersTransfer(id,worldPC())); settle();
}

static void administrator(void) {
    useTag("npc_terena");
    chooseText("I came in that ship"); chooseText("I'd prefer"); chooseText("What do you mean by that");
    expectStage("lostshad",10);
    chooseText("Master Vrook was here"); chooseText("first priority");
    expectStage("relicpast",20); assert(worldNumber("605DAN_Enclave_Open")==1);
    chooseText("Do the people"); chooseText("Can anything be done");
    expectStage("redemption",10); chooseText("I'll be going"); done();
}

static void meetDisciple(bool male) {
    stepAt("tr_enter_610"); expectStage("relicpast",90);
    defeat("c_laigrek"); defeat("c_laigrek_deadly"); settle();
    stepAt("tr_disciple"); chooseText("Who are you"); chooseText("I'll be going"); chooseText("don't want to talk");
    if (!male) {
        chooseText("welcome your company"); assert(interaction.kind==REQ_PARTY);
    }
    done(); assert(worldNumber("000_Disc_End_1")==1 && worldNumber("000_Disciple_Joined")==!male);
}

static void findDatapad(bool male) {
    // Two single-point markers share the trigger tag. Cross the actual
    // five-point region between the bodies, not the first marker.
    world.objects[worldPC()].pos=(WorldPos){.x=0,.y=-171}; settle(); done();
    loot("deadmerc_cont","datapad_merc"); expectStage("lostshad",20);
    stepAt("tr_gere_spawn"); stepAt("tr_gere_talk"); chooseText(male?"your death":"negotiate");
    assert(worldNumber("602DAN_Gerevick")==3); defeat("npc_gerevick"); defeat("npc_goon"); settle(); done();
}

static void rescueVrook(void) {
    stepAt("tr_merc_cave"); chooseText("here to rescue"); chooseText("Defend yourself");
    defeat("g_merc_capt"); defeat("g_merc"); waitFrames(55); settle(); expectStage("lostshad",90);
    chooseText("help in a cage"); chooseText("How can I help"); expectStage("khoondad",10);
    assert(worldNumber("604DAN_Vrook_Status")==3); done();
}

static void rejectAzkul(void) {
    chooseText("nothing to say"); chooseText("not interested");
    chooseText("cannot allow"); assert(worldNumber("601DAN_Azkul")==2); done();
    defeat("g_merc_east"); waitFrames(70); settle();
}

static void helpKhoonda(void) {
    useTag("npc_terena"); chooseText("I'll check out");
    expectStage("khoondad",20); assert(worldGet(byTag("pl_khoonda_key"))->owner==worldPC()); done();
    useTag("npc_zherron"); chooseText("Any ideas"); chooseText("What kind of things");
    expectStage("khoonda_guns",10); expectStage("khoonda_medic",10); expectStage("khoonda_traps",15);
    expectStage("khoonda_doors",10); expectStage("khoonda_droids",10); expectStage("khoonda_morale",10);
    chooseText("going to see"); done();
}

static void field(const char *callback,const char *death) {
    // Confirm the current party at the battle's party-selection screen.
    assert(interaction.kind==REQ_PARTY && !strcasecmp(interaction.name,callback));
    assert(worldScript(interaction.name,interaction.actor,0,NULL)); settle();
    while (worldNumber("601DAN_Battle_Mili")==1) {
        unsigned hits=0;
        for (unsigned i=W_FIRST;i<world.count && worldNumber("601DAN_Battle_Mili")==1;i++) {
            WorldObject *o=worldGet(i);
            if (!o || o->type!=W_CREATURE || strcasecmp(o->scripts[WE_DIE],death) || o->flags&WF_DEAD) continue;
            if (effectsDamage(worldPC(),i,o->hp,FX_UNIVERSAL,0)>0) hits++;
        }
        assert(hits);
        waitFrames(150); settle();
    }
}

static void mobilize(bool speech) {
    useTag("npc_zherron"); chooseText("ready to finalize"); chooseText("I'm certain");
    chooseText("what's the plan");
    if (restored) {
        chooseText("Main entrance"); chooseText("by the garage"); chooseText("Inside by"); chooseText("take the front");
        assert(worldNumber("601DAN_1Squad")==1 && worldNumber("601DAN_2Squad")==2 && worldNumber("601DAN_3Squad")==4);
    }
    if (speech) {
        chooseText("talked with the men"); chooseText("encouragement"); chooseText("their chance");
        chooseText("short history"); chooseText("your chapter"); chooseText("risks are great"); chooseText("our day");
    } else chooseText("I'm ready");
    if (restored) field("defend_on","k_merc_death");
    assert(!strcasecmp(world.module,"602dan"));
    assert(worldNumber("601DAN_Side")==1 && worldNumber("601DAN_Battle_Mili")==2);
}

static void saveAdministrator(void) {
    chooseText("I won't let you kill"); defeat("npc_azkul"); defeat("npc_dopak"); defeat("g_merc");
    waitFrames(120); settle(); assert(worldNumber("602DAN_End")==1); expectStage("khoondad",90);
    int before=world.credits; chooseText("happy to help"); chooseText("Take the 4000 credits");
    assert(world.credits==before+4000); expectStage("redemption",90);
    chooseText("I'll be going"); expectStage("LostJedi",77); done();
}
