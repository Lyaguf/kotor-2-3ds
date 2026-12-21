#include "paths.h"
#include "swoop_driver.h"

static unsigned recorded(const SwoopCourse *c,const char *prefix) {
    char key[32];
    const char *fields[]={"MIN","SEC","MSEC"};
    unsigned time=0;
    for (unsigned i=0;i<COUNT(fields);++i) {
        snprintf(key,sizeof(key),"%s%s%s",c->prefix,prefix,fields[i]);
        int part=worldNumber(key);
        assert(part>=0 && part<(i==2 ? 100 : 60));
        time=time*(i==2 ? 100 : 60)+part;
    }
    return time;
}
static void checkTime(const char *token,unsigned time) {
    String *s=worldString(token,false);
    char expected[24];
    snprintf(expected,sizeof(expected),"%u:%02u:%02u",time/6000,time/100%60,time%100);
    assert(s && !strcmp(s->text,expected));
}
static void runRace(enum Course id,bool forfeit) {
    const SwoopCourse *c=&courses[id];
    assert(!conversation && !strcasecmp(world.module,c->track) && directorRace(world.module));
    assert(!strcasecmp(world.previous,c->hub));
    uint32_t size;
    FILE *f=fixture(".swoop",&size);
    assert(swoopOpen(f,size,world.module));
    fclose(f);
    swoopCountdown();
    if (forfeit) {
        assert(!swoopStep(.5f,0,true,false,false));
        assert(!swoopStep(0,0,false,false,true));
        assert(swoopStep(0,0,true,false,false));
    } else driveSwoop(id);
    SwoopResult r=swoopResult();
    assert(r.centiseconds && r.forfeit==forfeit && (r.centiseconds==359999)==forfeit);
    assert(!strcmp(r.module,c->hub) && !strcmp(r.waypoint,c->waypoint));
    swoopApply(worldSetNumber,worldSetBoolean);
    assert(recorded(c,"")==r.centiseconds && worldNumber("FORFEIT_SWOOPRACE")==forfeit);
    worldTransition(r.module,r.waypoint);
    swoopClose();
    settle();
    assert(!strcasecmp(world.module,c->hub) && !strcasecmp(world.previous,c->track));
    // The hub consumes completed times and sets the announcer's display
    // tokens. A forfeit leaves the sentinel until the next run.
    assert(recorded(c,"")==(forfeit ? r.centiseconds : 0));
    if (!forfeit) {
        checkTime("CUSTOM55",r.centiseconds);
        // Iziz ranks against a different rival each round, not a PB.
        if (id!=ONDERON) {
            assert(recorded(c,"B_")==r.centiseconds);
            checkTime("CUSTOM54",r.centiseconds);
        }
    }
}
static void announcement(const char *tag,unsigned index) {
    assert(conversation && game.scriptObject==byTag(tag));
    const TalkNode *n=talk_current(conversation);
    assert(n && !n->reply && n->index==index);
}
static void station(void) {
    fresh("207tel"); settle(); world.credits=200;
    useTag("SwoopMC"); chooseText("I want to race"); chooseText("100 credits");
    assert(world.credits==100);
    runRace(TELOS,true);
    announcement("SwoopMC",41);
    assert(!worldNumber("207TEL_Swoop_Champ") && !worldNumber("FORFEIT_SWOOPRACE"));
    assert(!recorded(&courses[TELOS],"B_") && world.credits==100);
    chooseText("I want to race"); chooseText("100 credits");
    assert(!world.credits);
    runRace(TELOS,false);
    announcement("SwoopMC",34);
    chooseText("my prize"); chooseText("going now");
    assert(!conversation && world.credits==500 && worldNumber("207TEL_Swoop_Champ"));
}
static void gallery(void) {
    fresh("301nar"); settle();
    useTag("Modo"); chooseText("Can I race"); chooseText("Anything else"); chooseText("all the dangers");
    // C9-T9 always posts a faster time until Borna's job is complete.
    runRace(NAR_SHADDAA,false);
    announcement("Modo",14);
    assert(!worldNumber("301NAR_Swoop_Champ") && !world.credits);
    chooseText("Never mind");
    world.objects[worldPC()].skills[5]=20;
    useTag("Borna"); chooseText("Greetings"); chooseText("here to race"); chooseText("why is that");
    chooseText("A droid?"); chooseText("built a droid"); chooseText("formidable"); chooseText("How cunning");
    chooseText("scared away"); chooseText("how do I beat"); chooseText("tell me what"); chooseText("Go on");
    chooseText("how should we"); chooseText("give me the codes"); chooseText("[Repair]");
    expectStage("lupoadv",10);
    useTag("c9t9i"); chooseText("Sabotage"); chooseText("expired"); chooseText("exploded");
    chooseText("buy the gallery"); chooseText("Borna Lys");
    useTag("Borna"); expectStage("lupoadv",30);
    assert(!conversation && world.credits==2000);
    useTag("Modo"); chooseText("I want to race"); chooseText("Anything else"); chooseText("all the dangers");
    runRace(NAR_SHADDAA,false);
    announcement("Modo",9);
    chooseText("my reward"); chooseText("appreciate");
    assert(!conversation && world.credits==2500 && worldNumber("301NAR_Swoop_Champ"));
}
static void iziz(void) {
    fresh("503ond"); settle(); world.credits=100;
    useTag("qimtiq");
    // Panar, Panar's grudge match, M'sadaar, then Jonra Far. Accept the
    // next round straight from Qimtiq's automatically triggered results.
    const int prizes[]={500,500,2000,5000};
    const unsigned entries[]={56,54,52};
    for (unsigned i=0;i<COUNT(prizes);++i) {
        int before=world.credits;
        chooseText("I want to race"); chooseText("ready to race"); chooseText("100 credits");
        assert(world.credits==before-100);
        runRace(ONDERON,false);
        if (i<COUNT(entries)) announcement("qimtiq",entries[i]);
        assert(worldLocal(byTag("qimtiq"),12,false)==(int)i+1);
        assert(world.credits==before-100+prizes[i]);
        assert(worldNumber("503OND_Swoop_Champ")==(i+1==COUNT(prizes)));
    }
    assert(!conversation);
    useTag("qimtiq"); announcement("qimtiq",68);
    chooseText("going now");
    assert(!conversation && world.credits==7700);
}
void cases(void) {
    station(); iziz(); gallery();
}
