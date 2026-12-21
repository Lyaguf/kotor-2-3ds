#include "matches.h"

static void recruit(int npc,const char *ref) {
    NcsValue args[]={{.type='i',.i=npc},{.type='s',.s=ref}},result={0};
    assert(membersAction(worldPC(),697,args,2,&result) && result.i && membersJoin(npc));
}
static void hub(bool female) {
    fresh("306nar");
    world.credits=1000;
    worldSetNumber("000_PLAYER_GENDER",!female);
    world.objects[worldPC()].gender=female;
    settle();
}
static void password(bool demand) {
    if (demand) world.objects[worldPC()].spells[0]|=1u<<6; // Affect Mind, not Dominate Mind
    stepAt("PazaakDenGuard"); expectStage("PaPass",10);
    if (demand) {
        chooseText("Force Persuade");
        assert(world.objects[byTag("PazaakDen")].flags&WF_LOCKED);
        expectStage("PaPass",10);
    }
    chooseText("leaving");
    useTag("Kaalanah"); chooseText("Give 5"); chooseText("know the password");
    chooseText(demand?"You will give":"Give 5");
    // Vanilla charges on the paid reply and on either answer; TSLRCM
    // charges only once for a purchase and waives the fee for a demand.
    expectStage("PaPass",20);
    assert(world.credits==995-(demand?0:5)-(restored?0:5));
    useTag("DoorGuard"); chooseText("holdout"); expectStage("PaPass",30);
    assert(!(world.objects[byTag("PazaakDen")].flags&WF_LOCKED));
}
static void play(const char *callback,uint32_t seed,bool win) {
    int index=-1;
    for (unsigned i=0;i<talk_count(conversation);i++) {
        const char *s=talk_choice(conversation,i)->text;
        if (strstr(s,"Let's play") || strstr(s,"ready to play") || strstr(s,"rules for pazaak")) {index=i; break;}
    }
    if (index<0) inspectScene();
    assert(index>=0);
    Request req=matchRequest(index);
    assert(!strcasecmp(req.name,callback));
    assert(*callback ? !req.c && req.b>0 : req.c && !req.b);
    int before=world.credits,wager=req.b;
    playMatch(&req,seed,win);
    assert(world.credits==before+(win?wager:-wager));
}
static void series(const char *tag,const char *quest,int stage,const char *callback) {
    useTag(tag); expectStage(quest,stage);
    if (!strcmp(tag,"Dahnis")) chooseText("just want to play");
    // Replay the same four deals against each opponent's own side deck.
    play(callback,14,false); expectStage(quest,stage);
    play(callback,109,true); expectStage(quest,stage);
    play(callback,148,true); expectStage(quest,stage);
    play(callback,271,true); expectStage(quest,stage+10);
    if (conversation) chooseText("going now");
    assert(!conversation);
}
static void ladder(void) {
    hub(true); password(false);
    series("Dahnis","PDdahn",10,"a_pazdah");
    series("Geredi","PDsv",10,"a_pazgeredi");
    series("drdplay","PDs4c8",10,"a_pazdrdplay");
    stepAt("tr_the_champ"); chooseText("Who are you");
    series("champ","PDchamp",20,"a_pazchamp");
    assert(world.objects[byTag("g_i_pazcard_021")].owner==worldPC());
}
static void rules(void) {
    hub(true); recruit(0,"p_atton"); useTag("Atton");
    chooseText("some questions"); chooseText("play pazaak"); chooseText("rules first");
    expectStage("pazaak_rules",90); play("",518,true); expectStage("pazaak_rules2",90);
    assert(!conversation);
}
static void sneak(const char *tag) {
    NcsValue invis={0},result={0};
    assert(effectsAction(worldPC(),457,(NcsValue[]){{.type='i',.i=1}},1,&invis));
    NcsValue args[]={{.type='i',.i=1},invis,{.type='o',.o=worldPC()},{.type='f',.f=60}};
    assert(effectsAction(worldPC(),220,args,4,&result) && effectsHas(worldPC(),FX_INVISIBLE));
    stepAt(tag);
}
static void dance(int stage) {
    fresh("303nar"); settle(); sneak("SneakVoggaThieves"); expectStage("VoggaHorde",10);
    warp("306nar",NULL); settle(); world.credits=1000;
    worldSetNumber("000_PLAYER_GENDER",stage!=23); world.objects[worldPC()].gender=stage==23;
    sneak("SneakVoggaThugs"); expectStage("VoggatheHutt",10);
    if (stage==21) world.objects[worldPC()].spells[0]|=1u<<14;
    if (stage==22) world.objects[worldPC()].skills[4]=25;
    useTag("Bartender"); chooseText("looking for enough");
    if (stage==21) chooseText("Force Persuade");
    else if (stage==22) { chooseText("hundred credits"); chooseText("more like it"); }
    else chooseText("Fair enough");
    int cost=stage==21?0:stage==22?50:100;
    assert(world.credits==1000-cost && world.objects[byTag("JumaJuiceCanister")].owner==worldPC());
    if (stage==21) recruit(7,"p_mira");
    if (stage==22) recruit(4,"p_handmaiden");
    // Bring the volunteer into earshot for the domo's party dialogue.
    if (stage!=23) world.objects[world.party[1]].pos=position(byTag("tr_domoconv"));
    stepAt("tr_domoconv"); chooseText("didn't look"); expectStage("dancer",10); chooseText("sort of arrangement");
    if (stage==23) { chooseText("What about me"); chooseText("I'll do it"); chooseText("if I have to"); }
    if (stage==22) { chooseText("Handmaiden"); chooseText("willing"); chooseText("thank you"); }
    if (stage==21) { chooseText("What about Mira"); chooseText("really need"); chooseText("beautiful"); }
    assert(!strcasecmp(world.module,"303nar") && !conversation);
    expectStage("dancer",stage);
    assert(world.credits==1300-cost && worldNumber("303NAR_Vogga_Asleep"));
    assert(world.objects[byTag("DancersOutfit")].owner==(stage==23?worldPC():world.party[1]));
    useTag("WaternUrn"); chooseText("Pour in"); assert(worldNumber("303NAR_Kath_Asleep"));
    stepAt("tr_antechamber");
    uint32_t door=0;
    for (uint32_t i=W_FIRST;i<world.count;i++)
        if (worldGet(i) && !strcasecmp(world.objects[i].ref,"door_narshad004")) door=i;
    world.objects[worldPC()].skills[6]=20;
    assert(worldPick(door,worldPC(),6,0));
    worldUse(door); settle(); expectStage("VoggaHorde",20);
    assert(!conversation && (world.objects[door].flags&WF_OPEN));
}
static void audience(void) {
    hub(true); sneak("SneakVoggaThugs"); expectStage("VoggatheHutt",10);
    warp("303nar",NULL); settle();
    useTag("VoggaThug1"); chooseText("speak with Vogga"); chooseText("about Goto");
    assert(!(world.objects[byTag("Vogga_Door")].flags&WF_LOCKED));
    useTag("Vogga"); expectStage("VoggatheHutt",20); chooseText("going now");
    assert(!conversation);
}
enum Route { THREAT, LIE, MIND };
static void shortcuts(enum Route route) {
    hub(route==MIND);
    if (route==THREAT) password(true);
    else {
        world.objects[worldPC()].spells[0]|=1u<<14;
        stepAt("PazaakDenGuard"); expectStage("PaPass",10); chooseText("Force Persuade");
        expectStage("PaPass",30); assert(!(world.objects[byTag("PazaakDen")].flags&WF_LOCKED));
    }
    if (route==MIND) {
        recruit(0,"p_atton"); world.objects[W_NPC].pos=position(byTag("Dahnis"));
    }
    useTag("Dahnis"); expectStage("PDdahn",10); chooseText("just want to play");
    expectStage("PDdahn",20); assert(!conversation);
    if (route==MIND) assert(membersLeave(0));
    useTag("twik"); chooseText("And if I am"); chooseText("pass along"); chooseText("see what I can do");
    world.objects[worldPC()].skills[0]=25;
    world.objects[worldPC()].skills[5]=25;
    world.objects[worldPC()].skills[4]=25;
    useTag("Geredi"); expectStage("PDsv",10); chooseText("friends");
    if (route==MIND) chooseText("Force Persuade");
    else if (route==LIE) chooseText("Persuade/Lie");
    else {
        chooseText("Some thugs"); chooseText("perhaps I should"); chooseText("deserve it"); chooseText("suddenly");
    }
    expectStage("PDsv",20); assert(!conversation);
    useTag("drdplay"); expectStage("PDs4c8",10); chooseText("Why so many"); chooseText("why do you play");
    chooseText("Repair");
    if (route==LIE) { chooseText("Computer"); chooseText("access your central"); }
    else { chooseText("Repair"); chooseText("Repair"); }
    expectStage("PDs4c8",20);
    if (route==MIND) chooseText("Leave the module");
    else {
        chooseText(route==THREAT?"Attempt to open":"Hook the module");
        assert(worldNumber("306NAR_Goto_Pazaak")==1 && worldNumber("000_Goto_Crimes")==1);
    }
    assert(!conversation);
    stepAt("tr_the_champ"); chooseText("Who are you");
    useTag("champ"); expectStage("PDchamp",20); chooseText("Who are you");
    if (route==MIND) chooseText("Force Persuade");
    else {
        chooseText("can't win"); chooseText("what fun");
        if (route==THREAT) { chooseText("Exactly"); chooseText("Yes"); }
        else { chooseText("Every time"); chooseText("Really"); }
        chooseText("Persuade");
    }
    expectStage("PDchamp",30);
    assert(!conversation && world.objects[byTag("g_i_pazcard_021")].owner==worldPC());
}
void cases(void) {
    rules();
    ladder();
    shortcuts(THREAT);
    shortcuts(LIE);
    shortcuts(MIND);
    audience();
    dance(21);
    dance(22);
    dance(23);
}
