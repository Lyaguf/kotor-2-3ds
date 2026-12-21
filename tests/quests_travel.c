#include "paths.h"
#include "visas.h"

static WorldHooks hooksBefore;
static unsigned films;
static unsigned visas,ravager;
static unsigned atris,sisters;
static const char *flight[3];
static unsigned played;
static void record(const char *event,const char *name,int value) {
    hooksBefore.trace(event,name,value);
    if (!strcmp(event,"request") && value==REQ_DIALOG) {
        if (!strcasecmp(name,"atriscs1")) ++atris;
        if (!strcasecmp(name,"siscut1")) ++sisters;
    }
    if (!strcmp(event,"request") && value==REQ_DIALOG && !strcasecmp(name,"Nihilus")) {
        assert(restored && !strcasecmp(world.module,"853nih"));
        ++ravager;
    }
    if (!strcmp(event,"entry") && value==1 &&
        (!strcasecmp(name,"kor_int") || !strcasecmp(name,"attontmp"))) {
        // Phase one starts the flight. Its films must have left the queue
        // before the director plays the spoken introduction.
        assert(films&1);
        for (unsigned j=0;j<game.pending;++j) assert(game.requests[j].kind!=REQ_MOVIE);
    }
    if (!strcmp(event,"request") && value==REQ_MOVIE) {
        if (flight[0]) {
            assert(played<3 && !strcasecmp(name,flight[played]));
            ++played;
        }
        if (!strcasecmp(name,"NarMov04")) ++visas;
        if (!strcasecmp(name,"ScnMov01")) ++ravager;
        if (!strcasecmp(name,"HypMov01")) films|=1;
        if (!strcasecmp(name,"DanMov01")) films|=2;
        if (!strcasecmp(name,"KorMov01")) films|=4;
        if (!strcasecmp(name,"NarMov01")) films|=8;
        if (!strcasecmp(name,"TelMov01")) films|=16;
        if (!strcasecmp(name,"OndMov03")) films|=32;
        if (!strcasecmp(name,"NarMov03")) films|=64;
    }
}
static void crew(int id,const char *ref) {
    NcsValue a[]={{.type='i',.i=id},{.type='s',.s=ref}},result={0};
    assert(membersAction(worldPC(),697,a,2,&result) && result.i);
    a[1]=(NcsValue){.type='l',.o=worldLocation(position(worldPC()))};
    assert(membersAction(worldPC(),698,a,2,&result) && worldGet(result.o));
}
static void firstVisit(void) {
    // Preserve the actual bay trigger's local state across the return flight.
    fresh("201tel"); settle();
    choose(0); choose(0); choose(0);
    expectStage("arrested",10);
    assert(!strcasecmp(world.module,"202tel") && worldNumber("201_FIRST_ENTER"));
}
static void academy(void) {
    crew(0,"p_atton"); crew(6,"p_kreia"); crew(8,"p_t3m4");
    worldSetNumber("003EBO_Atton_Talk",5);
    worldSetNumber("CUT_FIRST_ATTON",1);
    worldSetNumber("CUT_SECOND_ATTON",1);
    worldSetNumber("003EBO_BACKGROUND",2);
    worldSetNumber("003EBO_RETURN_DEST",2);
    worldSetNumber("262TEL_Escape_Telos",1);
}
static void depart(int planet,int destination,int movie,const char *module) {
    if (planet==10) { firstVisit(); warp("003ebo",NULL); }
    else fresh("003ebo");
    settle();
    hooksBefore=hooks; hooks.trace=record; films=0;
    academy();
    // Dxun is only a destination in its own right on a return visit.
    if (planet==1) {
        worldSetNumber("401DXN_Visited",1);
        worldSetNumber("401_FIRST_ENTER",1);
        worldSetNumber("502OND_End_First",2);
    }
    useTag("Galaxymap");
    assert(interaction.kind==REQ_PLANETS && worldSelectable(planet));
    assert(!worldSelectable(4) && !worldSelectable(8));
    assert(worldSelectable(7)==(planet!=1) && worldSelectable(1)==(planet==1));
    directorPlanet(planet); waitFrames(180); settle();
    if (planet==3) {
        assert(conversation && !strcasecmp(game.dialogue,"kor_int"));
        chooseText("Let's head out");
        chooseText("Stay here and keep");
        expectStage("traces",10);
    }
    if (planet==6) {
        assert(conversation && !strcasecmp(game.dialogue,"attontmp"));
        chooseText("in for a landing");
        waitFrames(320); settle();
        // Atton sends the party straight through the G0-T0 cutaway to
        // the landing pad. Only the restored script includes NarMov03.
        assert((films&1) && (films&movie) && !!(films&64)==restored);
        assert(!strcasecmp(world.module,module) && worldNumber("301_FIRST_ENTER"));
        assert(conversation && !strcasecmp(game.dialogue,"Arrival"));
        chooseText("Then let's move on");
        chooseText("If Zez-Kai Ell is here");
        printf("Galaxy map %d arrived %s, movies %u\n",planet,world.module,films);
        return;
    }
    if (conversation) inspectScene();
    assert(worldNumber("003EBO_RETURN_DEST")==destination);
    assert((films&1) && (films&movie));
    assert(!conversation && !strcasecmp(world.module,"003ebo"));
    interaction=(Request){0}; stepAt("tr_leave_ebonhawk");
    assert(interaction.kind==REQ_PARTY && !strcasecmp(interaction.name,"check_party_gui"));
    assert(membersJoin(8));
    assert(worldScript(interaction.name,interaction.actor,1,NULL));
    waitFrames(100); settle();
    assert(!strcasecmp(world.module,module) && worldGet(worldPC()) && membersInParty(W_NPC+8));
    if (planet==10) assert(!conversation && worldNumber("201TEL_Spawned_Return"));
    printf("Galaxy map %d arrived %s, movies %u\n",planet,world.module,films);
}
// Fly without reinitializing the ship between legs. Each departure must
// use the previous landing, including when a remote scene intervenes.
static void leg(int planet,int background,const char *out,const char *in) {
    useTag("Galaxymap");
    assert(interaction.kind==REQ_PLANETS && worldSelectable(planet));
    flight[0]=out; flight[1]="HypMov01"; flight[2]=in; played=0;
    directorPlanet(planet); waitFrames(320); settle();
    assert(played==3 && !game.pending && !conversation && !strcasecmp(world.module,"003ebo"));
    flight[0]=NULL;
    assert(worldNumber("003EBO_BACKGROUND")==background && worldNumber("003EBO_RETURN_DEST")==background);
}
static void circuit(bool male) {
    prologue(!male); settle(); chooseText("Skip the Prologue");
    assert(!strcasecmp(world.module,"101per") && worldNumber("000_PLAYER_GENDER")==male);
    warp("003ebo",NULL); settle(); academy();
    worldSetBoolean("201_FIRST_ENTER",true);
    worldSetBoolean("701_FIRST_SCENE",true);
    worldSetBoolean("301_FIRST_ENTER",true);
    worldSetNumber("701_INTRO_SCENE",2);
    worldSetNumber("301_INTRO_SCENE",2);
    worldSetNumber("401DXN_Visited",1);
    worldSetNumber("401_FIRST_ENTER",1);
    worldSetNumber("502OND_End_First",2);
    hooksBefore=hooks; hooks.trace=record; atris=sisters=0;
    leg(10,1,"TelMov14","TelMov01");
    assert(!atris && !sisters);
    worldSetNumber("000_Jedi_Found",1);
    leg(0,5,"TelMov02","DanMov01");
    assert(atris==male && !sisters);
    if (male) {
        // Returning from Atris re-enters the ship, triggering the delayed
        // message from Kelborn before the next use of the galaxy map.
        waitFrames(160); settle();
        assert(conversation && !strcasecmp(game.dialogue,"t3kelbrn"));
        chooseText("A message from Kelborn"); chooseText("message from Kavar");
        expectStage("master_palace",60);
        chooseText("return to the Mandalorian Camp"); waitFrames(180); settle();
        assert(!conversation && worldNumber("403DXN_Second_Visit")==1);
    }
    leg(1,4,"DanMov02","OndMov03");
    assert(atris==male && !sisters);
    worldSetNumber("000_Jedi_Found",2);
    leg(3,6,"OndMov04","KorMov01");
    assert(atris==male && sisters==male);
    leg(6,3,"KorMov02","NarMov01");
    leg(10,1,"NarMov02","TelMov01");
    assert(atris==male && sisters==male);
}
static void points(int amount) {
    const int32_t params[]={abs(amount),0,0,0,0};
    game.scriptObject=worldPC();
    assert(worldTalkScript(NULL,amount>0 ? "a_givelight" : "a_givedark",params,"",false));
    game.scriptObject=0;
    assert(worldNumber("G_PC_Align_Val")==world.objects[W_EXILE].alignment);
}

static void encounter(int side) {
    firstVisit(); warp("207tel",NULL); settle();
    world.objects[worldPC()].pos.x+=.7f;
    assert(!conversation && worldNumber("G_PC_Align_Val")==50);
    hooksBefore=hooks; hooks.trace=record; visas=ravager=0;
    if (side==2) worldSetNumber("000_Jedi_Found",2);
    else if (side) points(side*24);
    else { points(23); points(-24); points(2); }
    waitFrames(144);
    assert(!visas && !worldNumber("000_Event_Movie"));
    WorldPos start=position(worldPC());
    world.combat=true;
    if (side==2) worldSetNumber("000_Jedi_Found",3);
    else points(side ? side : -1);
    waitFrames(144);
    assert(!visas && !worldNumber("000_Event_Movie"));
    world.combat=false;
    FILE *save=tmpfile();
    assert(save && worldSave(save)); rewind(save);
    assert(worldRestore(save)); fclose(save);
    assert(worldNumber("G_PC_Align_Val")== (side==2 ? 50 : 50+side*25));
    if (!side) assert(worldNumber("G_PC_Light_Total")==25 && worldNumber("G_PC_Dark_Total")==25);
    // The final Ravager reply schedules the trip back after a 12.2s fade.
    for (int i=0;i<3200 && (!ravager || strcasecmp(world.module,"207tel"));++i) waitFrames(1);
    settle();
    assert(visas==1 && ravager==1 && worldNumber("000_Event_Movie")==1);
    assert(worldNumber("003EBO_VISAS_ARRIVES") && !strcasecmp(world.module,"207tel"));
    assert(worldDistance(start,position(worldPC()))<.1f && !conversation);
    points(1); waitFrames(260);
    assert(visas==1 && ravager==1);
    if (side==2) return; // the neutral, third-Master fallback
    academy();
    warp("201tel","WP_from_ebonhawk"); settle();
    assert(!conversation);
    stepAt("to_ebonhawk"); waitFrames(140); settle();
    // Telos alone does not unlock the fight. Fly to a second world and
    // board again; do not set the arrival flag or start the fight by hand.
    assert(!strcasecmp(world.module,"003ebo") && worldNumber("003EBO_VISAS_ARRIVES"));
    assert(!worldNumber("003_IN_COMBAT"));
    useTag("Galaxymap");
    assert(interaction.kind==REQ_PLANETS && worldSelectable(0));
    directorPlanet(0); waitFrames(160); settle();
    stepAt("tr_leave_ebonhawk");
    assert(interaction.kind==REQ_PARTY && membersJoin(8));
    assert(worldScript(interaction.name,interaction.actor,1,NULL));
    waitFrames(100); settle();
    assert(!strcasecmp(world.module,"601dan") && worldNumber("601_FIRST_ENTER"));
    if (conversation) chooseText("I'll be going");
    stepAt("to_ebonhawk"); waitFrames(140); settle();
    recruitVisas(side>=0);
}
void cases(void) {
    encounter(1); encounter(-1); encounter(0); encounter(2);
    depart(0,5,2,"601dan");
    depart(3,6,4,"701kor");
    depart(10,1,16,"201tel");
    depart(1,4,32,"401dxn");
    depart(6,3,8,"301nar");
    circuit(false); circuit(true);
}
