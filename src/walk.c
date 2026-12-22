#include "scene.h"
#include "party.h"
#include <math.h>
#include <stdlib.h>

#define BOOM_LENGTH 2.55f

static float clamp(float x, float lo, float hi) {
    return fminf(hi, fmaxf(lo, x));
}

// Both sticks can report a small deflection after springing back to centre.
// Stop immediately inside the release radius; require a fresh push to restart.
static Vec2 stickVector(circlePosition raw, bool *active, float release) {
    float x = raw.dx, y = raw.dy;
    float threshold = *active ? release : release + 8;
    float radius2 = x*x + y*y;
    *active = radius2 > threshold*threshold;
    if (!*active) return (Vec2){0, 0};
    float radius = sqrtf(radius2);
    float strength = fminf(1, (radius-release)/(150-release));
    if (fabsf(x) < 18) x = 0;
    if (fabsf(y) < 18) y = 0;
    return (Vec2){x*strength/radius, y*strength/radius};
}

// WOK coordinates are already in world space. Keep the current room on seams.
static bool ground(const Scene *scene, Point *p, u32 *room) {
    u32 candidates = scene->rooms[*room].neighbors;
    for (u32 n = 0; n < ROOM_COUNT; ++n) {
        u32 index = (*room + n) % ROOM_COUNT;
        if (!(candidates & BIT(index))) continue;
        const Room *r = &scene->rooms[index];
        for (u32 i = r->floor; i < r->floor + r->floorCount; ++i) {
            const Floor *f = &scene->floors[i];
            float bx = f->b.x-f->a.x, by = f->b.y-f->a.y;
            float cx = f->c.x-f->a.x, cy = f->c.y-f->a.y;
            float dx = p->x-f->a.x, dy = p->y-f->a.y;
            float det = bx*cy - by*cx;
            if (fabsf(det) < 1e-7f) continue;
            float u = (dx*cy - dy*cx) / det, v = (dy*bx - dx*by) / det;
            if (u < -0.0001f || v < -0.0001f || u+v > 1.0001f) continue;
            p->z = f->a.z + u*(f->b.z-f->a.z) + v*(f->c.z-f->a.z);
            *room = index;
            return true;
        }
    }
    return false;
}

bool jumpTo(const Scene *scene, Camera *camera, int room) {
    bool entry = room < 0;
    camera->room = entry ? ROOM_COUNT-1 : room;
    const Room *r = &scene->rooms[camera->room];
    camera->pos.x = entry ? scene->header.x : r->x;
    camera->pos.y = entry ? scene->header.y : r->y;
    camera->yaw = camera->facing = entry ? scene->header.yaw : 0;
    camera->pitch = camera->lookDelay = 0;
    camera->steering = camera->moving = camera->looking = false;
    camera->adjusting = true;
    camera->boom = BOOM_LENGTH;
    return ground(scene, &camera->pos, &camera->room);
}

bool restoreCamera(const Scene *scene, Camera *camera) {
    u32 room = camera->room;
    camera->boom = BOOM_LENGTH;
    return ground(scene, &camera->pos, &room) && room == camera->room;
}

void updateDoors(Scene *scene, const Camera *camera, float dt) {
    for (u32 i = 0; i < scene->header.doors; ++i) {
        Door *d = &scene->doors[i];
        if (scene->hold && i < 32 && (scene->lockedDoors & BIT(i))) {
            d->open = 0;
            continue;
        }
        if (d == scene->hold) {
            if (scene->holdUnlocked) d->open = fminf(1, d->open + 2.2f*dt);
            continue;
        }
        float x = camera->pos.x-d->pos.x, y = camera->pos.y-d->pos.y;
        float dist2 = x*x + y*y;
        // Hysteresis keeps panels from chattering at the trigger radius.
        if (dist2 < 3.6f*3.6f) d->open = fminf(1, d->open + 2.2f*dt);
        else if (dist2 > 4.1f*4.1f) d->open = fmaxf(0, d->open - 1.6f*dt);
    }
}

// Push the droid's footprint away from WOK boundaries and placeable PWKs.
// A step is shorter than the radius, so it cannot jump through a wall.
static void step(const Scene *scene, Camera *camera, float dx, float dy) {
    Point p = camera->pos;
    p.x += dx;
    p.y += dy;
    const float radius = 0.30f;
    u32 mask = scene->rooms[camera->room].neighbors;
    for (u32 i = 0; i < scene->header.walls; ++i) {
        const Wall *w = &scene->walls[i];
        if (!(w->mask & mask)) continue;
        float vx = w->b.x-w->a.x, vy = w->b.y-w->a.y;
        float x = p.x-w->a.x, y = p.y-w->a.y;
        float t = clamp((x*vx+y*vy)/(vx*vx+vy*vy), 0, 1);
        x -= t*vx;
        y -= t*vy;
        float d2 = x*x+y*y;
        if (d2 >= radius*radius || d2 < 1e-9f) continue;
        float push = radius/sqrtf(d2)-1;
        p.x += x*push;
        p.y += y*push;
    }
    for (u32 i = 0; i < scene->header.doors; ++i) {
        const Door *d = &scene->doors[i];
        if (d->open >= .75f || !(mask & d->mask)) continue;
        float x = p.x-d->pos.x, y = p.y-d->pos.y;
        if (x*x+y*y > 3.6f) continue;
        float c = cosf(d->angle), s = sinf(d->angle);
        if (fabsf(x*c+y*s) < 1.8f && fabsf(y*c-x*s) < .52f) return;
    }
    if (ground(scene, &p, &camera->room)) camera->pos = p;
}

Vec2 travelInput(Camera *camera, u32 held, float dt) {
    circlePosition pad = {0}, stick = {0};
    hidCircleRead(&pad);
    hidCstickRead(&stick);
    Vec2 move = stickVector(pad, &camera->moving, 34);
    Vec2 look = stickVector(stick, &camera->looking, 42);
    float turn = look.x + !!(held & (KEY_R | KEY_DRIGHT)) - !!(held & (KEY_L | KEY_DLEFT));
    float tilt = look.y + !!(held & KEY_DUP) - !!(held & KEY_DDOWN);
    camera->adjusting = camera->moving || turn || tilt;
    float manual = clamp(turn, -1, 1)*dt*2.1f;
    camera->yaw = remainderf(camera->yaw + manual, TAU);
    camera->pitch = clamp(camera->pitch + clamp(tilt, -1, 1)*dt*1.5f, -1.25f, 1.25f);
    camera->lookDelay = turn || tilt ? .55f : fmaxf(0, camera->lookDelay-dt);
    float right = move.x, forward = move.y;
    if (!camera->moving) {
        camera->steering = false;
        return (Vec2){0, 0};
    }

    // Auto-follow must not feed back into movement: a held sideways stick
    // should travel in a straight line, not keep turning with the camera.
    float angle = atan2f(right, forward);
    if (!camera->steering) {
        camera->moveYaw = camera->yaw;
        camera->stickAngle = angle;
        camera->steering = true;
    } else {
        camera->moveYaw = remainderf(camera->moveYaw + manual, TAU);
        float change = fabsf(remainderf(angle-camera->stickAngle, TAU));
        if (change > .10f) {
            // Reorient the input basis only as the player redirects the pad.
            float gap = remainderf(camera->yaw-camera->moveYaw, TAU);
            camera->moveYaw += clamp(gap, -change, change);
            camera->stickAngle = angle;
        }
    }

    float s = sinf(camera->moveYaw), c = cosf(camera->moveYaw);
    return (Vec2){s*forward + c*right, c*forward - s*right};
}

void followTravel(Camera *camera, Point before, float dt) {
    // Follow actual travel along obstacles, not the requested motion into a wall.
    float dx = camera->pos.x-before.x, dy = camera->pos.y-before.y;
    if (dx*dx + dy*dy < 1e-8f) return;
    float delta = remainderf(atan2f(dx, dy)-camera->facing, TAU);
    camera->facing = remainderf(camera->facing + clamp(delta, -9*dt, 9*dt), TAU);
    if (camera->lookDelay > 0) return;

    float gap = remainderf(camera->facing-camera->yaw, TAU);
    float follow = gap * (1.0f-expf(-5.0f*dt));
    camera->yaw = remainderf(camera->yaw + clamp(follow, -3.4f*dt, 3.4f*dt), TAU);
}

void moveCamera(const Scene *scene, Camera *camera, u32 held, float dt) {
    Vec2 travel = travelInput(camera, held, dt);
    if (!camera->moving) return;
    float distance = dt * ((held & KEY_B) ? 5.0f : 2.6f);
    Point before = camera->pos;
    step(scene, camera, distance*travel.x, distance*travel.y);
    followTravel(camera, before, dt);
}

View cameraView(const Scene *scene, Camera *camera, float dt) {
    Point p = camera->pos;
    float s = sinf(camera->yaw), c = cosf(camera->yaw);
    if (camera->firstPerson) {
        p.z += hero.human ? 1.56f : 1.38f;
        return (View){p, {p.x+s, p.y+c, p.z+tanf(camera->pitch)}, camera->room};
    }
    // Shorten the boom at the first wall, not just when its endpoint is off
    // the floor. This also handles two corridors separated by a thin wall.
    float pitch = clamp(.31f-camera->pitch, -.14f, .92f);
    float back = BOOM_LENGTH*cosf(pitch);
    u32 mask = scene->rooms[camera->room].neighbors;
    for (u32 i = 0; i < scene->header.walls; ++i) {
        const Wall *w = &scene->walls[i];
        if (!(mask & w->mask)) continue;
        float ax = w->a.x-p.x, ay = w->a.y-p.y;
        float vx = w->b.x-w->a.x, vy = w->b.y-w->a.y;
        float det = c*vx-s*vy;
        if (fabsf(det) < 1e-6f) continue;
        float t = (ax*vy-ay*vx)/det, u = (s*ay-c*ax)/det;
        if (u >= 0 && u <= 1 && t > 0) back = fminf(back, fmaxf(.08f, t-.16f));
    }
    // Retract immediately at a wall, but ease back out when it clears.
    if (back > camera->boom)
        back = camera->adjusting ? camera->boom + (back-camera->boom)*(1.0f-expf(-7.0f*dt)) : camera->boom;
    camera->boom = back;
    Point eye = {p.x-back*s, p.y-back*c, 0};
    u32 room = camera->room;
    ground(scene, &eye, &room);
    // Lift the eye and lower the aim when a wall pushes the boom in, keeping
    // the droid in frame rather than driving the camera through its hull.
    float close = clamp(1.65f-back, 0, 1);
    eye.z = p.z + clamp(.96f + BOOM_LENGTH*sinf(pitch) + .50f*close, .6f + 1.36f*close, 2.18f);
    p.z += hero.human ? 1.15f-.12f*close : .90f-.32f*close;
    return (View){eye, p, room};
}
