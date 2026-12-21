#include "swoop_driver.c"

static int course, minutes, seconds, hundredths, forfeited, reset;

static void variable(const char *name, int v) {
    const char *prefix = courses[course].prefix;
    if (strncmp(name, prefix, strlen(prefix))) return;
    const char *part = name+strlen(prefix);
    if (!strcmp(part,"MIN")) minutes = v;
    if (!strcmp(part,"SEC")) seconds = v;
    if (!strcmp(part,"MSEC")) hundredths = v;
}
static void flag(const char *name, bool v) {
    if (!strcmp(name,"FORFEIT_SWOOPRACE")) forfeited = v;
    if (!strcmp(name,"GBL_QUIT_SWOOP")) reset = !v;
}
static void outcome(bool abort, bool dnf) {
    SwoopResult result = swoopResult();
    assert(!strcmp(result.module, courses[course].hub) && !strcmp(result.waypoint, courses[course].waypoint));
    assert((result.centiseconds == 359999) == dnf && result.forfeit == abort);
    minutes = seconds = hundredths = forfeited = reset = -1;
    swoopApply(variable, flag);
    assert(minutes >= 0 && seconds >= 0 && hundredths >= 0 && reset == 1 && forfeited == abort);
    assert((unsigned)(minutes*6000 + seconds*100 + hundredths) == result.centiseconds);
    swoopClose();
}

static void enter(FILE *f, uint32_t length) {
    assert(!fseek(f, 9, SEEK_SET));
    assert(swoopOpen(f, length, courses[course].track));
    swoopCountdown();
}

int main(int argc, char **argv) {
    assert(argc == 2);
    setvbuf(stdout, NULL, _IONBF, 0);
    FILE *f = fopen(argv[1], "rb");
    assert(f && !fseek(f,0,SEEK_END));
    uint32_t length = (uint32_t)ftell(f)-9;
    for (course = 0; course < COURSE_COUNT; ++course) {
        enter(f, length);
        swoopStep(.1f, 0, true, false, false);
        swoopStep(.1f, 0, true, true, false);
        assert(race.gear == 1 && race.height > 0);
        swoopStep(0, 0, false, false, true);
        float position = race.y;
        swoopStep(2, 0, false, false, false);
        assert(race.y == position && race.time == 20);
        swoopStep(0, 0, false, true, false);
        swoopStep(.1f, 0, false, true, false);
        assert(race.y > position && race.vz < 20);
        swoopStep(0, 0, false, false, true);
        assert(swoopStep(0, 0, true, false, false));
        outcome(true, true);
        enter(f, length);
        driveSwoop(course);
        outcome(false, false);
        enter(f, length);
        for (int i = 0; i < 120*30 && !race.ended; ++i)
            swoopStep(1.f/30, 0, !race.gear || race.meter >= 8, false, false);
        assert(race.ended && !race.hp);
        outcome(false, true);
    }
    assert(!fseek(f,9,SEEK_SET));
    assert(!swoopOpen(f,length-1,"510ond"));
    fclose(f);
    return 0;
}
