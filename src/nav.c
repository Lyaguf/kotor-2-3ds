#include "nav.h"
#include "engine.h"
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

// WOK faces share whole edges. Keep the triangle, not just XY, through every
// crossing: decks can overlap, and nearby faces need not be connected.
#define EPS 0.00001f
#define ROUTES 8
#define BLOCK_FACES 16

typedef struct { Vec2 low, high; } Bounds;

typedef struct {
    float inverseArea;
    int component;
    Vec2 low, high;
} Face;

// A lazy reverse breadth-first search shared by everyone chasing the same
// destination triangle. Each visited face records the exit towards the goal.
typedef struct {
    int goal, head, tail;
    int *queue;
    signed char *exit;
} Route;

static Face *faces;
static Bounds *blocks;
static Route routes[ROUTES];
static int replace, recent;

static Vec2 xy(Point p) { return (Vec2){p.x, p.y}; }
static Vec2 sub(Vec2 a, Vec2 b) { return (Vec2){a.x-b.x, a.y-b.y}; }
static Vec2 along(Vec2 a, Vec2 v, float t) { return (Vec2){a.x+t*v.x, a.y+t*v.y}; }
static float dot(Vec2 a, Vec2 b) { return a.x*b.x + a.y*b.y; }
static float cross(Vec2 a, Vec2 b) { return a.x*b.y - a.y*b.x; }
static float squared(Vec2 a) { return dot(a, a); }
static float clamp(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

static bool valid(int i) {
    return faces && i >= 0 && i < sector.count && faces[i].inverseArea != 0;
}

static Location ground(int i, Vec2 p) {
    const Point *v = sector.cells[i].p;
    Vec2 a = xy(v[0]), d = sub(p, a);
    float u = cross(d, sub(xy(v[2]), a)) * faces[i].inverseArea;
    float w = cross(sub(xy(v[1]), a), d) * faces[i].inverseArea;
    float z = v[0].z + u*(v[1].z-v[0].z) + w*(v[2].z-v[0].z);
    return (Location){{p.x, p.y, z}, i};
}

void navClose(void) {
    free(faces);
    faces = NULL;
    free(blocks);
    blocks = NULL;
    for (int i = 0; i < ROUTES; ++i) {
        free(routes[i].queue);
        routes[i] = (Route){.goal = -1};
    }
    replace = recent = 0;
}

bool navOpen(void) {
    navClose();
    if (!sector.cells || sector.count <= 0) return false;
    faces = calloc(sector.count, sizeof(*faces));
    if (!faces) return false;
    // Floor faces arrive grouped by room. Index contiguous runs so the
    // nearest-face tie order stays identical across decks and shared edges.
    blocks = malloc(((sector.count + BLOCK_FACES-1) / BLOCK_FACES) * sizeof(*blocks));
    if (!blocks) {
        navClose();
        return false;
    }
    for (int i = 0; i < ROUTES; ++i) {
        Route *r = &routes[i];
        r->queue = malloc(sector.count * (sizeof(*r->queue) + sizeof(*r->exit)));
        if (!r->queue) {
            navClose();
            return false;
        }
        r->exit = (signed char *)(r->queue + sector.count);
    }
    for (int i = 0; i < sector.count; ++i) {
        const Point *p = sector.cells[i].p;
        Vec2 a = xy(p[0]);
        float area = cross(sub(xy(p[1]), a), sub(xy(p[2]), a));
        if (area != 0) faces[i].inverseArea = 1 / area;
        Vec2 low = a, high = a;
        for (int j = 1; j < 3; ++j) {
            if (p[j].x < low.x) low.x = p[j].x;
            if (p[j].y < low.y) low.y = p[j].y;
            if (p[j].x > high.x) high.x = p[j].x;
            if (p[j].y > high.y) high.y = p[j].y;
        }
        faces[i].low = low;
        faces[i].high = high;
        Bounds *b = &blocks[i/BLOCK_FACES];
        if (i % BLOCK_FACES == 0) *b = (Bounds){low,high};
        else {
            if (low.x < b->low.x) b->low.x = low.x;
            if (low.y < b->low.y) b->low.y = low.y;
            if (high.x > b->high.x) b->high.x = high.x;
            if (high.y > b->high.y) b->high.y = high.y;
        }
    }
    int *queue = routes[0].queue, component = 0;
    for (int i = 0; i < sector.count; ++i) {
        if (!valid(i) || faces[i].component) continue;
        queue[0] = i;
        faces[i].component = ++component;
        int tail = 1;
        for (int head = 0; head < tail; ++head) {
            const Cell *cell = &sector.cells[queue[head]];
            for (int e = 0; e < 3; ++e) {
                int next = cell->next[e];
                if (!valid(next) || faces[next].component) continue;
                faces[next].component = component;
                queue[tail++] = next;
            }
        }
    }
    if (!component) navClose();
    return component != 0;
}

bool navConnected(Location a, Location b) {
    return valid(a.cell) && valid(b.cell) && faces[a.cell].component == faces[b.cell].component;
}

Location navLocate(Point position) {
    Location best = {position, -1};
    if (!faces) return best;
    Vec2 p = xy(position);
    float radius = FLT_MAX;
    // A repeated camera/actor lookup normally lands on the previous face.
    // Its distance also bounds the search for a nearer deck or room.
    for (int n = 0; n < sector.count; ++n) {
        // Face zero trades places with recent. Neither swapped block can
        // be rejected on the basis of its original bounds alone.
        if (n && !(n % BLOCK_FACES) && n/BLOCK_FACES != recent/BLOCK_FACES) {
            const Bounds *b = &blocks[n/BLOCK_FACES];
            if (p.x+radius < b->low.x || p.x-radius > b->high.x ||
                p.y+radius < b->low.y || p.y-radius > b->high.y) {
                n += BLOCK_FACES-1;
                continue;
            }
        }
        int i = n == 0 ? recent : n == recent ? 0 : n;
        const Face *f = &faces[i];
        if (p.x+radius < f->low.x || p.x-radius > f->high.x ||
            p.y+radius < f->low.y || p.y-radius > f->high.y || !f->inverseArea) continue;
        const Cell *cell = &sector.cells[i];
        bool inside = true;
        for (int e = 0; e < 3; ++e) {
            Point a = cell->p[e], b = cell->p[(e+1)%3];
            Vec2 edge = sub(xy(b), xy(a)), d = sub(p, xy(a));
            if (cross(edge, d) * f->inverseArea >= 0) continue;
            inside = false;
            // Only a boundary can be the nearest edge of a floor. Snapping
            // to internal edges would pull elevated spawns sideways on ramps.
            if (valid(cell->next[e])) continue;
            float dz = position.z-a.z, rise = b.z-a.z;
            float t = clamp((dot(edge, d)+dz*rise)/(squared(edge)+rise*rise), 0, 1);
            dz -= t*rise;
            float cost = squared(along(d, edge, -t)) + dz*dz;
            if (best.cell < 0 || cost < radius*radius) {
                radius = sqrtf(cost);
                best = ground(i, along(xy(a), edge, t));
            }
        }
        if (!inside) continue;
        Location candidate = ground(i, p);
        float distance = fabsf(candidate.pos.z - position.z);
        if (distance < radius) {
            best = candidate;
            radius = distance;
            if (radius <= EPS) break;
        }
    }
    if (best.cell >= 0) recent = best.cell;
    return best;
}

// Clip a segment to successive triangles. Measure all fractions on the
// original segment so rounding at one seam doesn't accumulate on the next.
typedef struct { int cell, wall; float t; } Hit;

static Hit trace(Location from, Vec2 end) {
    Vec2 start = xy(from.pos);
    int i = from.cell, previous = -1;
    float entered = 0;
    for (int n = 0; n < sector.count; ++n) {
        const Cell *cell = &sector.cells[i];
        float sign = faces[i].inverseArea > 0 ? 1 : -1;
        float t = 1;
        int exit = -1;
        for (int e = 0; e < 3; ++e) {
            if (previous >= 0 && cell->next[e] == previous) continue;
            Vec2 a = xy(cell->p[e]), edge = sub(xy(cell->p[(e+1)%3]), a);
            float b = sign * cross(edge, sub(end, a));
            if (b >= 0 || b*b <= EPS*EPS*squared(edge)) continue;
            float a0 = sign * cross(edge, sub(start, a));
            if (a0 <= b) continue;
            float fraction = clamp(a0/(a0-b), entered, 1);
            // At a vertex prefer the traversable edge. The next face still
            // has to accept the ray, even when the crossing took zero length.
            if (fraction < t || (fraction == t && (exit < 0 || valid(cell->next[e])))) {
                exit = e;
                t = fraction;
            }
        }
        if (exit < 0) return (Hit){i, -1, 1};
        int next = cell->next[exit];
        if (!valid(next)) return (Hit){i, exit, t};
        previous = i;
        i = next;
        entered = t;
    }
    return (Hit){i, -1, entered};
}

float navClearance(Location from, Vec2 dir, float distance) {
    if (!valid(from.cell) || distance <= 0) return 0;
    return distance * trace(from, along(xy(from.pos), dir, distance)).t;
}

// A target exactly on an edge or vertex may belong to a different face in
// the same fan. Only follow links touching that point, never a wall or gap.
static bool reaches(int i, Location goal) {
    if (i == goal.cell) return true;
    Vec2 p = xy(goal.pos);
    for (int first = 0; first < 3; ++first) {
        int current = i, e = first;
        for (int n = 0; e < 3 && n < sector.count; ++n) {
            const Cell *cell = &sector.cells[current];
            int next = cell->next[e];
            if (!valid(next) || next == i) break;
            Vec2 a = xy(cell->p[e]), edge = sub(xy(cell->p[(e+1)%3]), a);
            float h = cross(edge, sub(p, a));
            if (h*h > EPS*EPS*squared(edge)) break;
            if (next == goal.cell) return true;
            const Cell *other = &sector.cells[next];
            for (e = 0; e < 3; ++e) {
                if (other->next[e] == current) continue;
                Vec2 b = xy(other->p[e]), c = xy(other->p[(e+1)%3]);
                if (squared(sub(p, b)) <= EPS*EPS || squared(sub(p, c)) <= EPS*EPS) break;
            }
            current = next;
        }
    }
    return false;
}

bool navSight(Location from, Location to) {
    if (!navConnected(from, to)) return false;
    if (from.cell == to.cell) return true;
    Hit hit = trace(from, xy(to.pos));
    return hit.t == 1 && hit.wall < 0 && reaches(hit.cell, to);
}

bool navMove(Location *at, Vec2 delta) {
    if (!valid(at->cell)) return false;
    Vec2 start = xy(at->pos), p = start;
    // Keep only the unspent tangential displacement after each collision.
    for (int slide = 0; slide < 4 && squared(delta) > 0; ++slide) {
        Vec2 end = along(p, delta, 1);
        Hit hit = trace(*at, end);
        p = hit.t == 1 ? end : along(p, delta, hit.t);
        *at = ground(hit.cell, p);
        if (hit.wall < 0) break;
        const Point *v = sector.cells[hit.cell].p;
        Vec2 edge = sub(xy(v[(hit.wall+1)%3]), xy(v[hit.wall]));
        float t = (1-hit.t)*dot(delta, edge)/squared(edge);
        delta = (Vec2){edge.x*t, edge.y*t};
    }
    return p.x != start.x || p.y != start.y;
}

static const signed char *path(int start, int goal) {
    Route *r = NULL;
    for (int i = 0; i < ROUTES; ++i) {
        if (routes[i].goal == goal) {
            r = &routes[i];
            break;
        }
    }
    if (!r) {
        r = &routes[replace];
        replace = (replace+1) % ROUTES;
        r->goal = goal;
        r->head = 0;
        r->tail = 1;
        r->queue[0] = goal;
        memset(r->exit, -1, sector.count);
        r->exit[goal] = -2;
    }
    while (r->exit[start] < 0 && r->head < r->tail) {
        int i = r->queue[r->head++];
        for (int e = 0; e < 3; ++e) {
            int next = sector.cells[i].next[e];
            if (!valid(next) || r->exit[next] != -1) continue;
            const int *links = sector.cells[next].next;
            int back = links[0] == i ? 0 : links[1] == i ? 1 : 2;
            r->exit[next] = back;
            r->queue[r->tail++] = next;
        }
    }
    return r->exit[start] >= 0 ? r->exit : NULL;
}

// Pull a funnel from the actor through consecutive portals until one side
// crosses the other. Inset the endpoints to steer around, not into, corners.
static Vec2 steer(Location from, Location goal, const signed char *route) {
    Vec2 p = xy(from.pos), left = {0}, right = {0};
    int i = from.cell;
    while (i != goal.cell) {
        const Cell *cell = &sector.cells[i];
        int e = route[i];
        Vec2 a = sub(xy(cell->p[e]), p), b = sub(xy(cell->p[(e+1)%3]), p);
        Vec2 edge = sub(b, a);
        float inset = fminf(.2f, .08f/sqrtf(squared(edge)));
        Vec2 r = along(a, edge, inset), l = along(b, edge, -inset);
        if (faces[i].inverseArea < 0) { Vec2 swap = l; l = r; r = swap; }
        if (i == from.cell) {
            right = r;
            left = l;
        } else {
            if (cross(right, l) < 0) return right;
            if (cross(left, r) > 0) return left;
            if (cross(right, r) > 0) right = r;
            if (cross(left, l) < 0) left = l;
        }
        i = cell->next[e];
    }
    Vec2 target = sub(xy(goal.pos), p);
    if (cross(right, target) < 0) return right;
    if (cross(left, target) > 0) return left;
    return target;
}

bool navPursue(Location *at, Location goal, float stop, float step) {
    if (!navConnected(*at, goal) || step <= 0) return false;
    Vec2 start = xy(at->pos);
    const signed char *route = NULL;
    while (step > 0) {
        Vec2 p = xy(at->pos);
        if (navSight(*at, goal)) {
            Vec2 d = sub(xy(goal.pos), p);
            float distance = sqrtf(squared(d));
            if (distance > stop && distance > 0) {
                float scale = fminf(step, distance-stop)/distance;
                navMove(at, (Vec2){d.x*scale, d.y*scale});
            }
            break;
        }
        if (!route) route = path(at->cell, goal.cell);
        if (!route) break;
        const Cell *cell = &sector.cells[at->cell];
        int e = route[at->cell];
        Vec2 a = xy(cell->p[e]), edge = sub(xy(cell->p[(e+1)%3]), a);
        // Intersect the chosen heading with just the first portal. Consume
        // that crossing explicitly, including when starting on the seam.
        Vec2 aim = steer(*at, goal, route);
        float denom = cross(aim, edge);
        float t = denom ? clamp(cross(aim, sub(p, a))/denom, 0, 1) : .5f;
        Vec2 portal = along(a, edge, t), d = sub(portal, p);
        float distance = sqrtf(squared(d));
        if (distance > step) {
            *at = ground(at->cell, along(p, d, step/distance));
            break;
        }
        *at = ground(cell->next[e], portal);
        step -= distance;
    }
    return at->pos.x != start.x || at->pos.y != start.y;
}

static Location locate(WorldPos p) { return navLocate((Point){p.x,p.y,p.z}); }

bool navWorldSight(WorldPos a,WorldPos b) {
    return sector.count && !worldBlocking(a,b) && navSight(locate(a),locate(b));
}

bool navWorldMove(uint32_t id,WorldPos *at,WorldPos to,float distance) {
    Location here=locate(*at);
    if (!navPursue(&here,locate(to),0,distance)) return false;
    WorldPos next={here.pos.x,here.pos.y,here.pos.z,at->yaw};
    uint32_t door=worldBlocking(*at,next);
    if (door) { area.actors[id].blocker=door; return false; }
    *at=next; return true;
}
