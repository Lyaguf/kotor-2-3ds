// Exercise the real frame loop; observe the same public result delivered to
// the campaign. Access the packed tracks for predictive, hands-free aiming.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "turret_aim.h"

static TurretResult result;
static int callbacks;
static uint32_t length;
static FILE *archive;

static void finish(const TurretResult *r) {
    turretClose();
    result = *r;
    ++callbacks;
}

static void start(const char *module) {
    assert(!fseek(archive,7,SEEK_SET));
    assert(turretOpen(archive,length,module,finish));
    assert(turretActive());
    callbacks = 0;
}

static void accept(void) {
    assert(!callbacks && gunner.ended);
    float elapsed = gunner.elapsed;
    turretStep(.5f,0,0,false,true);
    turretStep(1,0,0,false,true);
    assert(callbacks == 1 && !turretActive());
    printf("%s: %d/%d killed, %d boarded, %d hp, %d XP, %s in %.1f s\n",result.module,
           result.kills,result.total,result.boarded,result.hp,result.xp,
           result.won ? "victory" : result.timedOut ? "timeout" : "loss",elapsed);
}

static void barrel(void) {
    start("107per");
    uint32_t i = 0;
    while (i < gunner.map.targets && gunner.targets[i].role != BARREL) ++i;
    assert(i < gunner.map.targets);
    V p = sub(gunner.targets[i].spawn,gunner.eye);
    for (int j = 0; j < 60 && gunner.actors[i].active; ++j)
        steer(atan2f(p.x,p.y),atan2f(p.z+.42f,hypotf(p.x,p.y)));
    assert(gunner.actors[i].dead && gunner.actors[i].effect && !gunner.result.kills);
    assert(!gunner.ended && !callbacks);
    turretClose();
}

static void hangar(int fireSeconds) {
    start("107PER");
    // Cover the shared approach between WP_TARGET_ENTER and the route split.
    for (int i = 0; i < fireSeconds*60 && !gunner.ended; ++i) steer(-1.54f,-.015f);
    for (int i = 0; i < 100 && !gunner.ended; ++i) turretStep(1,0,0,false,false);
    assert(gunner.elapsed >= 48.5f);  // Last spawn after twenty-four 2-second waves.
    accept();
    assert(result.total == 25 && result.kills+result.boarded == 25);
    assert(!strcmp(result.dialog,"turend") && !*result.destination && result.xp == 0);
    if (!fireSeconds) assert(!result.won && result.boarded == 25);
    else if (fireSeconds < 50) assert(!result.won && result.kills && result.boarded);
    else assert(result.won && !result.boarded);
}

static void air(const char *map, int stopAfter) {
    start(map);
    trackFighters(stopAfter);
    accept();
    assert(result.xp == 100*result.kills && !*result.dialog && !result.boarded);
    if (!strcmp(map,"421dxn")) {
        assert(result.total == 6 && !strcmp(result.destination,"003ebo") && !*result.waypoint);
    } else {
        assert(result.total == 8 && !strcmp(result.destination,"504ond"));
        assert(!strcmp(result.waypoint,"From_505OND"));
    }
    if (!stopAfter) assert(!result.won && !result.hp && !result.kills && !result.timedOut);
    else if (stopAfter >= result.total) assert(result.won && result.kills == result.total && result.hp > 0);
    else assert(!result.won && result.timedOut && result.kills >= stopAfter && result.hp > 0);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    setbuf(stdout,NULL);
    archive = fopen(argv[1],"rb");
    assert(archive && !fseek(archive,0,SEEK_END));
    length = (uint32_t)ftell(archive)-10;
    assert(!fseek(archive,7,SEEK_SET));
    assert(!turretOpen(archive,length-1,"505ond",finish) && !turretActive());
    assert(!fseek(archive,7,SEEK_SET));
    assert(!turretOpen(archive,length,"106per",finish) && !turretActive());
    barrel();
    hangar(0);
    hangar(15);
    hangar(55);
    for (int i = 0; i < 2; ++i) {
        const char *map = i ? "505ond" : "421dxn";
        air(map,0);
        air(map,i ? 5 : 4);
        air(map,8);
    }
    fclose(archive);
    return 0;
}
