// Exercise the real physics with scripted controller input, not a save edited
// to the finish. Inspect race state to steer the bike at each control point.
#undef NDEBUG
#include <assert.h>
#include "swoop_driver.h"
#include "../src/swoop.c"

const SwoopCourse courses[COURSE_COUNT] = {
    [TELOS] = {"211TEL", "207tel", "211TEL_Swoop_Return", "211TEL_SWOOP_"},
    [NAR_SHADDAA] = {"371nar", "301nar", "from_371", "371NAR_SWOOP_"},
    [ONDERON] = {"510ond", "503ond", "From_510OND", "510OND_SWOOP_"},
};

void swoopCountdown(void) {
    float start = race.y;
    swoopStep(4, 1, true, true, false);
    assert(race.gear == 0 && race.y == start && race.height == 0);
    swoopStep(1, 0, false, false, false);
    assert(!race.time);
}

typedef struct { float y, x; } Target;
static const Target telos[] = {
    {130,-11},{350,11},{550,0},{960,-11},{1350,0},{1550,11},{1945,0},{2070,-11},
    {2360,0},{2740,11},{2858,-11},{3150,0},{3400,-11},{3620,0},{4330,4},{4670,1},
    {5140,-11},{5470,0},{5740,-9},{INFINITY,0}};
static const Target nar[] = {
    {25,3},{115,-2},{180,1},{335,2},{410,8},{500,-6},{590,-1},{750,6},{950,-5},
    {1140,8},{1305,-9},{1520,9},{2080,6},{2230,8},{2360,0},{2480,9},{2910,0},
    {3050,-10},{3860,0},{4010,-4},{4250,0},{4710,6},{INFINITY,0}};
static const Target onderon[] = {
    {20,-7},{155,5},{197,-4},{270,3},{365,0},{615,-10},{710,0},{900,10},{1170,0},
    {2695,-4},{2930,0},{3055,8},{3110,0},{3340,12},{3490,-5},{3590,0},{3710,10},
    {3800,0},{4680,-5},{INFINITY,0}};
static const float telJumps[] = {882,1092,1687,1882,2718,2808,3992,4604,5025,INFINITY};
static const float narJumps[] = {530,1360,2113,2840,3920,4859,INFINITY};
static const float ondJumps[] = {485,3306,4332,4581,INFINITY};

void driveSwoop(enum Course course) {
    const Target *route = ((const Target *[]){telos,nar,onderon})[course];
    const float *jump = ((const float *[]){telJumps,narJumps,ondJumps})[course];
    int gear = 0;
    float lane = 0;
    bool airborne = false, boosted = false;
    for (int i = 0; i < 60*100 && !race.ended; ++i) {
        while (route->y <= race.y) lane = (route++)->x;
        float input = (lane-race.x)*.18f-race.vx*.028f;
        bool hop = race.y+race.speed*.36f >= *jump;
        if (hop) ++jump;
        bool shift = (!race.gear && race.speed >= 0) || (race.meter >= 8 && race.gear < 5);
        swoopStep(1.f/60, input, shift, hop, false);
        if (race.gear > gear) gear = race.gear;
        airborne |= race.height > 4;
        boosted |= race.boost > 0;
    }
    printf("%s: %u hundredths, hull %d\n",courses[course].track,(unsigned)race.time,race.hp);
    assert(race.ended && airborne && boosted && gear == 5 && race.y >= race.track.finish);
    assert(race.time < ((unsigned[]){4127,7000,4304})[course]);
    // A clean jump has to clear the complete track-width barriers on Telos
    // and Onderon. Nar Shaddaa also has crossing traffic on its own tracks.
    if (course != NAR_SHADDAA) assert(race.hp == (int)race.track.hp);
    assert(swoopStep(3, 0, false, false, false));
}
