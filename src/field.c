#include "field.h"
#include "actors.h"
#include "sector.h"
#include "ui.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

// The index into the GIT list is stable across model unloads. A return to the
// map releases the room cache, not the record of defeated creatures.
static bool cleared[256], nearby;
static struct {
    const Placement *actors;
    int count, foes, indices[TEAM_MAX], lead, tracked, aim;
    Location lastScan;
    Location *places;
    Location start[TEAM_MAX], at[FIELD_MAX];
    float heading, pitch, freeLook, steering, startHeading;
    bool engaged, stick;
} world;

void fieldReset(void) { memset(cleared,0,sizeof(cleared)); }
void fieldEntry(bool nearEnemies) { nearby = nearEnemies; }

void fieldClose(void) {
    free(world.places);
    navClose();
    sectorClose();
    memset(&world,0,sizeof(world));
}

static float distance2(Location a, Location b) {
    float x = b.pos.x-a.pos.x, y = b.pos.y-a.pos.y, z = b.pos.z-a.pos.z;
    return x*x+y*y+z*z;
}

// The camera heading is clockwise from +Y, as in walk.c. MDL rotation is
// counterclockwise, so negate only at the boundary with the actor renderer.
static float direction(Location a, Location b) {
    return atan2f(b.pos.x-a.pos.x,b.pos.y-a.pos.y);
}

static Vec2 forward(float angle, float length) {
    return (Vec2){sinf(angle)*length,cosf(angle)*length};
}

// The map can jump to the approach to a hostile patrol instead of the module
// entrance. Choose a clear stretch of original walkmesh; never move the patrol.
static Location approach(Location entrance) {
    int best = -1;
    float bestScore = -INFINITY;
    for (int i = 0; i < world.count; ++i) {
        if (cleared[i]) continue;
        Location a = world.places[i];
        int close = 0;
        for (int j = 0; j < world.count && close < TEAM_MAX; ++j)
            if (!cleared[j] && distance2(a,world.places[j]) < 72 && navSight(a,world.places[j])) ++close;
        float score = close*1000 - sqrtf(distance2(entrance,a));
        if (score > bestScore) { best = i; bestScore = score; }
    }
    if (best < 0) return entrance;
    Location foe = world.places[best], start = foe;
    bestScore = -INFINITY;
    for (int i = 0; i < 32; ++i) {
        float angle = i*(TAU/32);
        float clear = navClearance(foe,forward(angle,1),12);
        float length = fminf(8.5f,clear*.7f);
        Location candidate = foe;
        navMove(&candidate,forward(angle,length));
        int visible = 0;
        float nearest = 400;
        for (int j = 0; j < world.count; ++j) {
            if (cleared[j]) continue;
            float d = distance2(candidate,world.places[j]);
            if (d < nearest) nearest = d;
            if (d < 144 && navSight(candidate,world.places[j])) ++visible;
        }
        float score = fminf(visible,3)*2 + clear + fminf(6,sqrtf(nearest));
        if (score > bestScore) { start = candidate; bestScore = score; }
    }
    world.startHeading = direction(start,foe);
    return start;
}

// Scripted starts can be on an isolated prop (e.g. the kolto tank). Find
// the nearest usable triangle on a deck with an encounter, not a new arena.
static Location entrance(Location spawn) {
    for (int j = 0; j < world.count; ++j)
        if (!cleared[j] && navConnected(spawn,world.places[j])) return spawn;
    float best = INFINITY;
    Location start = spawn;
    for (int i = 0; i < sector.count; ++i) {
        const Point *p = sector.cells[i].p;
        Location floor = {{(p[0].x+p[1].x+p[2].x)/3, (p[0].y+p[1].y+p[2].y)/3,
                           (p[0].z+p[1].z+p[2].z)/3},i};
        float d = distance2(spawn,floor);
        if (d >= best) continue;
        for (int j = 0; j < world.count; ++j) {
            if (cleared[j] || !navConnected(floor,world.places[j])) continue;
            best = d;
            start = floor;
            break;
        }
    }
    Vec2 ahead = forward(world.startHeading,1);
    float room = navClearance(start,ahead,3);
    navMove(&start,forward(world.startHeading,room*.8f));
    return start;
}

bool fieldOpen(u32 stage, const Placement *actors, int count) {
    u32 offset = actorsAreaOffset(stage);
    if (!offset || !sectorOpen(offset) || !navOpen()) { fieldClose(); return false; }
    world.places = malloc(count*sizeof(Location));
    if (!world.places) { fieldClose(); return false; }
    world.actors = actors;
    world.count = count;
    for (int i = 0; i < count; ++i) world.places[i] = navLocate(actors[i].pos);
    Location start = navLocate(sector.spawn);
    world.startHeading = sector.yaw;
    start = nearby ? approach(start) : entrance(start);
    world.start[0] = start;
    for (int i = 1; i < squad.count; ++i) {
        world.start[i] = start;
        navMove(&world.start[i],forward(world.startHeading+(i == 1 ? -2.05f : 2.05f),1.22f));
    }
    return true;
}

int fieldEnemies(int *indices) {
    Location start = world.start[world.lead];
    world.lastScan = start;
    int n = 0;
    // Prefer enemies in sight. Once a patrol is found keep its members
    // together, rather than pulling unrelated hostiles through a bulkhead.
    while (n < TEAM_MAX) {
        int best = -1;
        float score = INFINITY;
        for (int i = 0; i < world.count; ++i) {
            if (cleared[i]) continue;
            int k = 0;
            while (k < n && indices[k] != i) ++k;
            if (k < n) continue;
            Location p = world.places[i];
            if (!navConnected(start,p)) continue;
            float d = distance2(start,p);
            if (n) {
                float gap = distance2(world.places[indices[0]],p);
                if (gap > 225 || (gap > 81 && !navSight(world.places[indices[0]],p))) continue;
                d += gap;
            }
            if (d < 400 && navSight(start,p)) d -= 400;
            if (d < score) { best = i; score = d; }
        }
        if (best < 0) break;
        indices[n] = world.indices[n] = best;
        ++n;
    }
    return world.foes = n;
}

static void checkpoint(void) {
    for (int i = 0; i < squad.count; ++i) world.start[i] = world.at[i];
    world.startHeading = world.heading;
}

void fieldWon(void) {
    for (int i = 0; i < world.foes; ++i) cleared[world.indices[i]] = true;
    checkpoint();
}

// Stream a different nearby patrol if the party takes another route. Do
// not swap an active enemy (or lose its HP) in the middle of combat.
bool fieldRediscover(int selected) {
    Location at = world.at[selected];
    if (distance2(at,world.lastScan) < 4) return false;
    world.lastScan = at;
    for (int i = 0; i < world.foes; ++i) {
        Location p = world.places[world.indices[i]];
        if (distance2(at,p) < 225 && navSight(at,p)) return false;
    }
    for (int i = 0; i < world.count; ++i) {
        if (cleared[i]) continue;
        Location p = world.places[i];
        if (distance2(at,p) < 196 && navSight(at,p)) {
            world.lead = selected;
            checkpoint();
            return true;
        }
    }
    return false;
}

void fieldPush(int attacker, int target, float meters) {
    if (!actorsMobile(target)) return;
    float angle = direction(world.at[attacker],world.at[target]);
    navMove(&world.at[target],forward(angle,meters));
}

void fieldSpawn(Formation *f) {
    world.engaged = world.stick = false;
    world.heading = world.startHeading;
    world.tracked = f->selected;
    world.aim = -1;
    world.pitch = .30f;
    world.freeLook = 0;
    for (int i = 0; i < f->count; ++i) {
        if (i < f->allies) {
            world.at[i] = world.start[i];
            f->yaw[i] = -world.heading;
        } else {
            int index = world.indices[i-f->allies];
            world.at[i] = world.places[index];
            f->yaw[i] = -world.actors[index].yaw;
        }
        f->position[i] = world.at[i].pos;
    }
}

bool fieldReady(int attacker, int target, bool ranged) {
    Location from = world.at[attacker], to = world.at[target];
    return distance2(from,to) <= (ranged ? 15*15 : 2.1f*2.1f) && navSight(from,to);
}

static bool playerMove(Location *at, float dt) {
    circlePosition pad = {0}, look = {0};
    hidCircleRead(&pad);
    hidCstickRead(&look);
    float turn = abs(look.dx) > 40 ? look.dx/145.f : 0;
    if (turn || abs(look.dy) > 40) {
        world.freeLook = 1.1f;
        world.heading = remainderf(world.heading + 2.4f*dt*turn,TAU);
        if (abs(look.dy) > 40) world.pitch = fminf(.86f,fmaxf(-.08f,world.pitch-look.dy*dt*.009f));
    } else world.freeLook = fmaxf(0,world.freeLook-dt);
    float length = hypotf(pad.dx,pad.dy);
    if (length < (world.stick ? 34 : 43)) { world.stick = false; return false; }
    if (!world.stick) world.steering = world.heading;
    else world.steering += 2.4f*dt*turn;
    world.stick = true;
    float angle = world.steering + atan2f(pad.dx,pad.dy);
    return navMove(at,forward(angle,dt*4.9f*fminf(1,(length-34)/115)));
}

static void separate(Formation *f, int i) {
    for (int j = 0; j < i; ++j) {
        if (!f->health[j] || distance2(world.at[i],world.at[j]) >= .9f*.9f) continue;
        float dx = world.at[i].pos.x-world.at[j].pos.x, dy = world.at[i].pos.y-world.at[j].pos.y;
        float d = hypotf(dx,dy);
        if (d < .001f) { dx = i & 1 ? .01f : -.01f; d = .01f; }
        float push = (.9f-d)/d;
        int who = (i == f->selected || !actorsMobile(i)) ? j : i;
        if (!actorsMobile(who)) continue;
        if (who == j) push = -push;
        navMove(&world.at[who],(Vec2){dx*push,dy*push});
    }
}

bool fieldStep(Formation *f, float dt, bool ordered) {
    int selected = f->selected;
    if (selected < 0 || selected >= f->allies) return false;
    Location *leader = world.at+selected;
    Location before = *leader;
    world.lead = selected;
    float speed = f->speedUntil[selected] > f->clock ? 2 : 1;
    bool manual = f->health[selected] && !f->stunned[selected] && playerMove(leader,dt*speed);
    if (ordered) world.engaged = true;
    for (int j = f->allies; j < f->count && !world.engaged; ++j)
        for (int i = 0; i < f->allies; ++i)
            if (!f->hidden[i] && f->health[i] && f->health[j] && distance2(world.at[i],world.at[j]) < 144 &&
                navSight(world.at[i],world.at[j])) { world.engaged = true; break; }
    for (int i = 0; i < f->count; ++i) {
        f->moving[i] = false;
        if (!f->health[i] || f->stunned[i]) continue;
        Location *here = world.at+i;
        Location prev = i == selected ? before : *here;
        const ActionTrack *track = f->action+i;
        int target = track->target;
        bool friendly = i < f->allies;
        bool attack = world.engaged && !f->disengaged[i] && target >= 0 && target < f->count &&
                      (target < f->allies) != friendly && f->health[target];
        bool executing = track->elapsed >= 0 && track->elapsed < HALF_ROUND;
        if (actorsMobile(i) && !(manual && i == selected) && !executing) {
            float step = friendly && f->speedUntil[i] > f->clock ? 2*dt : dt;
            if (attack && !fieldReady(i,target,track->ranged))
                navPursue(here,world.at[target],track->ranged ? 9.5f : 1.35f,step*(friendly ? 4.65f : 3.5f));
            else if (!attack && friendly && i != selected && !f->disengaged[i])
                navPursue(here,*leader,1.55f,step*5.1f);
        }
        if (distance2(prev,*here) > .000001f) {
            f->moving[i] = true;
            f->yaw[i] = -direction(prev,*here);
        } else if (attack) f->yaw[i] = -direction(*here,world.at[target]);
        separate(f,i);
    }
    for (int i = 0; i < f->count; ++i) f->position[i] = world.at[i].pos;
    int focus = f->target;
    bool lock = world.engaged && focus >= f->allies && focus < f->count && f->health[focus] &&
                !f->disengaged[selected] && navSight(*leader,world.at[focus]);
    if (!world.freeLook && (lock || f->moving[selected])) {
        float desired = lock ? direction(*leader,world.at[focus]) : -f->yaw[selected];
        float gap = remainderf(desired-world.heading,TAU);
        world.heading += fmaxf(-4.2f*dt,fminf(4.2f*dt,gap*(1-expf(-6*dt))));
    }
    return world.engaged;
}

void fieldDraw(Formation *f, C3D_Tex *shading, int transform) {
    Location lead = world.at[f->selected >= 0 ? f->selected : 0];
    if (world.tracked != f->selected || world.aim != f->target) {
        world.tracked = f->selected;
        world.aim = f->target;
        world.stick = false;
        if (f->target >= f->allies && navSight(lead,world.at[f->target]))
            world.heading = direction(lead,world.at[f->target]);
        else world.heading = -f->yaw[f->selected];
    }
    Vec2 back = forward(world.heading,-1);
    float limit = navClearance(lead,back,3.8f);
    float distance = fmaxf(.14f,fminf(3.55f,limit-.14f));
    float close = fmaxf(0,1.8f-distance);
    Point focus = lead.pos;
    focus.z += 1.05f;
    f->eye = (Point){focus.x+distance*back.x,focus.y+distance*back.y,
                     focus.z+fminf(1.48f,.23f+3.45f*sinf(world.pitch)+.45f*close)};
    focus.x -= back.x*1.25f;
    focus.y -= back.y*1.25f;
    focus.z += .14f-.8f*sinf(world.pitch);
    C3D_Mtx projection,view;
    Mtx_PerspTilt(&projection,C3D_AngleFromDegrees(58),C3D_AspectRatioTop,.09f,300,false);
    Mtx_LookAt(&view,FVec3_New(f->eye.x,f->eye.y,f->eye.z),FVec3_New(focus.x,focus.y,focus.z),FVec3_New(0,0,1),false);
    Mtx_Multiply(&f->vp,&projection,&view);
    sectorDraw(&f->vp,f->eye,lead.pos,shading,transform);
}

// Local travel radar. Project the same deck boundaries as movement, so
// entrances, narrow corridors and turns stay aligned on reused layouts.
void fieldMap(const Formation *f) {
    Location at = world.at[f->selected];
    uiRect(27,42,266,77,0x0985);
    for (int i = 0; i < sector.count; ++i) {
        const Cell *cell = &sector.cells[i];
        if (!navConnected(at,(Location){.cell=i})) continue;
        for (int k = 0; k < 3; ++k) {
            if (cell->next[k] >= 0) continue;
            Point a = cell->p[k], b = cell->p[(k+1)%3];
            int x = 160 + (int)((a.x-at.pos.x)*4), y = 80 - (int)((a.y-at.pos.y)*4);
            int endX = 160 + (int)((b.x-at.pos.x)*4), endY = 80 - (int)((b.y-at.pos.y)*4);
            if ((x < 27 && endX < 27) || (x >= 293 && endX >= 293) ||
                (y < 42 && endY < 42) || (y >= 119 && endY >= 119)) continue;
            int dx = abs(endX-x), dy = -abs(endY-y), error = dx+dy;
            for (;;) {
                if (x >= 27 && x < 293 && y >= 42 && y < 119) uiRect(x,y,1,1,0x3492);
                if (x == endX && y == endY) break;
                int e = error*2;
                if (e >= dy) { error += dy; x += x < endX ? 1 : -1; }
                if (e <= dx) { error += dx; y += y < endY ? 1 : -1; }
            }
        }
    }
    for (int i = 0; i < f->allies; ++i) {
        int x = 160 + (int)((world.at[i].pos.x-at.pos.x)*4);
        int y = 80 - (int)((world.at[i].pos.y-at.pos.y)*4);
        if (x > 29 && x < 291 && y > 44 && y < 117) uiRect(x-2,y-2,5,5,i == f->selected ? GOLD : MINT);
    }
    Vec2 dir = forward(world.heading,7);
    uiRect(159+(int)dir.x,79-(int)dir.y,3,3,PALE);
}
