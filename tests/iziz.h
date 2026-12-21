#pragma once
#include "paths.h"

// PC ReplyList indices, not positions in the filtered menu. Every selected
// reply has to be visible; the two editions reorder several conversations.
static void answers(const unsigned *ids,unsigned count) {
    for (unsigned i=0;i<count;i++) {
        unsigned j=0;
        if (conversation) for (;j<talk_count(conversation);j++)
            if (talk_choice(conversation,j)->index==ids[i]) break;
        if (!conversation || j==talk_count(conversation)) {
            inspectScene(); fprintf(stderr,"Missing PC reply %u\n",ids[i]); abort();
        }
        choose(j);
    }
}
#define answer(...) answers((const unsigned[]){__VA_ARGS__},COUNT(((const unsigned[]){__VA_ARGS__})))

static void after(unsigned frames) { waitFrames(frames); settle(); }
static bool held(const char *tag) {
    for (uint32_t i=1;i<world.count;i++) {
        WorldObject *o=worldGet(i);
        if (o && o->type==W_ITEM && o->owner==worldPC() && !strcasecmp(o->tag,tag)) return true;
    }
    return false;
}
static void hit(uint32_t id) {
    assert(effectsDamage(worldPC(),id,2000,FX_UNIVERSAL,0)>0);
}
static void defeat(const char *tag) {
    unsigned killed=0;
    for (uint32_t i=W_FIRST;i<world.count;i++) {
        WorldObject *o=worldGet(i);
        if (!o || o->type!=W_CREATURE || strcasecmp(o->tag,tag) || o->hp<=0) continue;
        hit(i); assert(o->hp<=0); killed++;
    }
    assert(killed); settle();
}
static uint32_t carriedBy(const char *item,const char *ref) {
    uint32_t id=byTag(item);
    WorldObject *o=worldGet(world.objects[id].owner);
    assert(o && !strcasecmp(o->ref,ref));
    return id;
}
static void loot(uint32_t id) {
    assert(membersTransfer(id,worldPC())); settle();
}
static void mandalore(void) {
    expectStage("foutpost",90); expectStage("altroute",20);
    answer(42,53,56,58,54); // Shuttle, prove yourself, ask for a job, cache B-13
    expectStage("pricepassage",10); expectStage("explosivesit",10);
    assert(!conversation && worldNumber("403DXN_ES_Quest")==1);
}
static void huntScouts(bool reverse) {
    useTag("kelborn"); answer(39,44,48,60,56);
    expectStage("scouthunt",10);
    for (int i=0;i<2;i++) {
        bool patrol=reverse==(i!=0);
        stepAt(patrol ? "tr_firstscouts" : "tr_secondscouts");
        expectStage("scouthunt",patrol && !reverse ? 20 : 30);
        defeat(patrol ? "om_scout1" : "om_2scout1");
        defeat(patrol ? "om_scout2" : "om_2scout2");
    }
    expectStage("scouthunt",40); useTag("kelborn");
    if (reverse) answer(7); else answer(5,23,29,26);
    expectStage("scouthunt",99); assert(worldNumber("402DXN_ScoutHunt")==4);
}
static void openCache(void) {
    stepAt("es_visible"); expectStage("explosivesit",20);
    useTag("p_detonator_2"); answer(2); expectStage("explosivesit",30);
    assert(world.objects[byTag("DxunCache")].flags&WF_OPEN);
    assert(worldGet(byTag("boma_es")));
}
static void huntZakkeg(void) {
    uint32_t ear=carriedBy("zakkeg_ear","c_zakkeg002");
    defeat("zakkeg"); expectStage("zchallenge",20);
    loot(ear); expectStage("zchallenge",30);
    stepAt("To_403"); useTag("g_gate_guard"); answer(31,24);
    expectStage("zchallenge",99); assert(!held("zakkeg_ear"));
}
static void leaveCamp(bool postpone,bool rescuedKumus) {
    useTag("g_mandalore"); answer(32); expectStage("explosivesit",99);
    assert(worldNumber("403DXN_ES_Quest")==4);
    answer(20);
    if (postpone) {
        answer(23); expectStage("pricepassage",99);
        assert(!conversation && !worldNumber("403DXN_Sith_Attack"));
        useTag("g_mandalore"); answer(2);
    } else answer(24);
    expectStage("pricepassage",99); expectStage("missingm",rescuedKumus ? 70 : 50);
    assert(worldNumber("403DXN_Sith_Attack")==1);
    stepAt("tr_sith_att_1");
    // The second trigger is U-shaped. Its vertex average is outside the area.
    WorldPos approach={-44,60,24.7f,0};
    assert(worldInside(worldGet(byTag("tr_sith_att_2")),approach));
    world.objects[worldPC()].pos=approach; settle(); waitFrames(120);
    assert(worldLocal(byTag("To_402"),52,true));
    defeat("sith_ass_403"); after(300);
    assert(worldNumber("403DXN_Sith_Attack")==5);
    assert(interaction.kind==REQ_PARTY && !strcasecmp(interaction.name,"a_to_iziz2"));
    assert(membersJoin(2));
    // The camp's Mandalore may be gone by the time the party screen closes.
    assert(worldScript(interaction.name,worldGet(interaction.actor) ? interaction.actor : worldPC(),1,NULL));
    settle();
    assert(!strcasecmp(world.module,"501ond")); expectStage("master_palace",20);
}
static void streetFight(void) {
    defeat("thug_gun"); defeat("thug_melee"); defeat("thug_grenade"); defeat("th_lead");
}
static void backVaklu(void) {
    useTag("ponlar"); answer(51); assert(worldNumber("502OND_Vocal_Vaklu")==1);
    useTag("g_anda"); answer(20,23);
    answer(membersInParty(W_NPC+6) ? 35 : 46);
    expectStage("matter_leader",10);
}
static void persuadeGelesi(void) {
    useTag("gelesi"); answer(3,4,6,9,11,16); expectStage("matter_leader",20);
    assert(worldNumber("502OND_Gelesi_Cantina")==2);
}
static void investigateIziz(bool supportVaklu) {
    expectStage("master_palace",20);
    if (!strcmp(world.module,"501ond")) {
        stepAt("To_502"); stepAt("To_512"); streetFight();
    }
    assert(!strcmp(world.module,"512ond"));
    useTag("npc_dhagon_thug"); answer(2,4,5);
    expectStage("docalibi",10);
    stepAt("To_502"); useTag("g_riiken"); chooseText("man named Dhagon Ghent"); answer(54);
    expectStage("docalibi",20); expectStage("master_palace",30);
    stepAt("To_512"); stepAt("To_503"); useTag("npc_panar"); answer(27,36,28); expectStage("docalibi",30);
    useTag("npc_nikko"); answer(12,30); expectStage("docalibi",35);
    answer(25,28,39); expectStage("docalibi",40);
    // The cantina's To_502 actually opens onto Western Square (512OND).
    stepAt("To_502"); useTag("alibi_droid"); expectStage("docalibi",50);
    stepAt("To_503"); useTag("npc_panar"); answer(27,29,30,31,28); expectStage("docalibi",60);
    stepAt("To_502"); int before=world.credits;
    useTag("128"); answer(20,21,24); expectStage("docalibi",70);
    assert(world.credits==before-25);
    stepAt("To_503"); useTag("kiph"); answer(18,42,20); expectStage("docalibi",80);
    useTag("npc_nikko"); answer(12,16);
    assert(!strcasecmp(world.module,"502ond") && worldGet(byTag("npc_nikko")));
    // Returning with Nikko fires the alibi trigger on entry.
    assert(conversation);
    expectStage("master_palace",40);
    answer(46,47,40,14,18,27,6); // motive, direction of travel, recording, ask to meet Dhagon
    expectStage("docalibi",99); assert(!strcasecmp(world.module,"512ond"));
    answer(30,33,35,38); expectStage("cantinarats",10); answer(14);
    stepAt("To_503"); useTag("bakkel"); answer(2,6);
    uint32_t disks=carriedBy("pl_eholo","npc_bakkel");
    defeat("bakkel"); expectStage("cantinarats",20); loot(disks);
    assert(held("pl_eholo"));
    stepAt("To_502"); useTag("dhagon"); answer(16);
    expectStage("cantinarats",99); expectStage("master_palace",45); assert(!held("pl_eholo"));
    answer(21); expectStage("escape_merchant",10);
    answer(26,30);
    // TSLRCM gives each intervening companion separate reply indices.
    chooseText("That goes without saying"); expectStage("master_palace",50);
    if (supportVaklu) {
        hit(byTag("vaklu_troop")); settle();
        answer(8,11,12,15,17,22,35); expectStage("escape_merchant",15);
        expectStage("master_palace",55); assert(worldNumber("500OND_DarkSide_Iziz")==1);
    } else { defeat("vaklu_troop"); stepAt("To_502"); }
    assert(!strcasecmp(world.module,"512ond"));
    stepAt("To_502"); stepAt("tr_end_check1"); expectStage("escape_merchant",19);
    answer(12,16); expectStage("escape_merchant",supportVaklu ? 19 : 20);
    stepAt("To_501"); expectStage("escape_merchant",90);
    assert(!conversation && worldNumber("502OND_End_First")==2);
}
