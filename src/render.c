#include "scene.h"
#include "party.h"
#include "actors.h"
#include <math.h>

// Normalized device coordinates, including the 3DS display's quarter turn.
typedef struct { float xmin, ymin, xmax, ymax; } Window;
typedef struct {
    Window windows[ROOM_COUNT];
    u32 visible;
    Point eye;
} Visibility;

static Window intersect(Window a, Window b) {
    return (Window){fmaxf(a.xmin,b.xmin), fmaxf(a.ymin,b.ymin),
                    fminf(a.xmax,b.xmax), fminf(a.ymax,b.ymax)};
}

static Window projectPortal(const C3D_Mtx *vp, const Portal *portal) {
    Window rect = {1, 1, -1, -1};
    int behind = 0;
    for (int i = 0; i < 4; ++i) {
        Vec2 p = i & 1 ? portal->left : portal->right;
        C3D_FVec v = Mtx_MultiplyFVecH(vp, FVec3_New(p.x, p.y, i & 2 ? 5.55f : 1.45f));
        if (v.w < .01f) {
            ++behind;
            continue;
        }
        float x = v.x/v.w, y = v.y/v.w;
        rect.xmin = fminf(rect.xmin, x);
        rect.xmax = fmaxf(rect.xmax, x);
        rect.ymin = fminf(rect.ymin, y);
        rect.ymax = fmaxf(rect.ymax, y);
    }
    // Crossing the aperture: projection across w=0 has no finite bound.
    if (behind && behind != 4) return (Window){-1,-1,1,1};
    return rect;
}

// Two bulkheads are inside corridors rather than at room seams. A closed
// panel hides a farther portal if both of its edge rays hit the panel first.
static bool blocked(const Scene *scene, const Portal *p, u32 room, Point eye) {
    for (u32 i = 0; i < scene->header.doors; ++i) {
        const Door *d = &scene->doors[i];
        if (d->mask != BIT(room) || d->open > 0) continue;
        float c = cosf(d->angle), s = sinf(d->angle);
        float x = eye.x-d->pos.x, y = eye.y-d->pos.y;
        float side = y*c-x*s;
        bool covered = true;
        for (int j = 0; j < 2; ++j) {
            Vec2 end = j ? p->left : p->right;
            float dx = end.x-eye.x, dy = end.y-eye.y;
            float den = dx*s-dy*c;
            if (fabsf(den) < 1e-5f) { covered = false; break; }
            float t = side/den;
            if (t <= 0 || t >= 1 || fabsf((x+t*dx)*c+(y+t*dy)*s) > 1.8f) {
                covered = false;
                break;
            }
        }
        if (covered) return true;
    }
    return false;
}

static void visit(const Scene *scene, const C3D_Mtx *vp, Visibility *vis,
                  u32 room, u32 path, Window window) {
    Window *r = &vis->windows[room];
    if (vis->visible & BIT(room)) {
        if (r->xmin <= window.xmin && r->ymin <= window.ymin &&
            r->xmax >= window.xmax && r->ymax >= window.ymax) return;
        r->xmin = fminf(r->xmin, window.xmin);
        r->ymin = fminf(r->ymin, window.ymin);
        r->xmax = fmaxf(r->xmax, window.xmax);
        r->ymax = fmaxf(r->ymax, window.ymax);
    } else {
        vis->visible |= BIT(room);
        *r = window;
    }
    path |= BIT(room);
    for (u32 i = 0; i < scene->header.portals; ++i) {
        const Portal *p = &scene->portals[i];
        if (p->a != room && p->b != room) continue;
        u32 next = p->a == room ? p->b : p->a;
        if (path & BIT(next)) continue;
        if (p->gate >= 0 && scene->doors[p->gate].open == 0) continue;
        Window clipped = intersect(window, projectPortal(vp, p));
        if (clipped.xmin < clipped.xmax && clipped.ymin < clipped.ymax && !blocked(scene, p, room, vis->eye))
            visit(scene, vp, vis, next, path, clipped);
    }
}

static void planesFor(C3D_FVec planes[4], const C3D_Mtx *vp, Window rect) {
    planes[0] = FVec4_Subtract(vp->r[0], FVec4_Scale(vp->r[3], rect.xmin));
    planes[1] = FVec4_Subtract(FVec4_Scale(vp->r[3], rect.xmax), vp->r[0]);
    planes[2] = FVec4_Subtract(vp->r[1], FVec4_Scale(vp->r[3], rect.ymin));
    planes[3] = FVec4_Subtract(FVec4_Scale(vp->r[3], rect.ymax), vp->r[1]);
}

static bool inView(Point low, Point high, const C3D_FVec planes[4]) {
    for (int i = 0; i < 4; ++i) {
        C3D_FVec p = planes[i];
        if (p.x * (p.x > 0 ? high.x : low.x) + p.y * (p.y > 0 ? high.y : low.y) +
            p.z * (p.z > 0 ? high.z : low.z) + p.w < 0) return false;
    }
    return true;
}

static void bindVertices(const Scene *scene, u32 base) {
    C3D_BufInfo *buf = C3D_GetBufInfo();
    BufInfo_Init(buf);
    BufInfo_Add(buf, scene->vertices + base, sizeof(Vertex), 3, 0x210);
}

static void submit(const Scene *scene, const Batch *batch, u32 count, DrawStats *stats) {
    C3D_TexBind(0, &scene->textures[batch->diffuse]);
    C3D_TexBind(1, &scene->textures[batch->light]);
    C3D_DrawElements(GPU_TRIANGLES, count, C3D_UNSIGNED_SHORT, scene->indices + batch->start);
    stats->calls++;
    stats->triangles += count / 3;
}

static void drawModels(const Scene *scene, const Camera *camera, const C3D_Mtx *vp,
                       int transform, u32 visible, DrawStats *stats) {
    if (hero.human && !camera->firstPerson)
        actorsPlayer(vp,camera,&scene->textures[scene->batches[scene->header.droidFirst].light],transform);
    bindVertices(scene, scene->header.dynamicBase);
    if (!hero.human && !camera->firstPerson) {
        C3D_Mtx body = *vp;
        Point p = camera->pos;
        Mtx_Translate(&body, p.x, p.y, p.z, true);
        Mtx_RotateZ(&body, -camera->facing, true);
        float aim = remainderf(camera->yaw-camera->facing, TAU);
        for (u32 i = scene->header.droidFirst; i < scene->header.batches; ++i) {
            const Batch *batch = &scene->batches[i];
            if (i == scene->header.droidFirst+1)
                Mtx_RotateZ(&body, -fmaxf(-.85f, fminf(.85f, aim)), true);
            C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, transform, &body);
            submit(scene, batch, batch->count, stats);
        }
    }
    C3D_FVec planes[4];
    planesFor(planes, vp, (Window){-1,-1,1,1});
    const Room *last = &scene->rooms[ROOM_COUNT-1];
    for (u32 i = 0; i < scene->header.doors; ++i) {
        const Door *door = &scene->doors[i];
        if (!(door->mask & visible) || door->open == 1) continue;
        Point p = door->pos;
        Point low = {p.x-1.9f, p.y-1.9f, p.z-.5f}, high = {p.x+1.9f, p.y+1.9f, p.z+3.4f};
        if (!inView(low, high, planes)) continue;
        C3D_Mtx base = *vp;
        Mtx_Translate(&base, p.x, p.y, p.z, true);
        Mtx_RotateZ(&base, door->angle, true);
        float t = door->open*door->open*(3-2*door->open);
        for (u32 j = last->first+last->count; j < scene->header.droidFirst; ++j) {
            const Batch *batch = &scene->batches[j];
            C3D_Mtx panel = base;
            Mtx_Translate(&panel, 0, 0, t*batch->travel, true);
            C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, transform, &panel);
            submit(scene, batch, batch->count, stats);
        }
    }
}

DrawStats draw(const Scene *scene, const Camera *camera, const View *v, const C3D_Mtx *projection, int transform) {
    C3D_Mtx view, vp;
    Mtx_LookAt(&view, FVec3_New(v->eye.x, v->eye.y, v->eye.z),
               FVec3_New(v->target.x, v->target.y, v->target.z), FVec3_New(0, 0, 1), false);
    Mtx_Multiply(&vp, projection, &view);
    Visibility vis = {.eye = v->eye};
    visit(scene, &vp, &vis, v->room, 0, (Window){-1,-1,1,1});
    DrawStats stats = {0};
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
    drawModels(scene, camera, &vp, transform, vis.visible, &stats);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, transform, &vp);
    for (u32 pass = 0; pass < 2; ++pass) {
        if (pass) {
            C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ONE, GPU_ONE, GPU_ZERO);
            C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_COLOR);
        }
        for (u32 n = 0; n < ROOM_COUNT; ++n) {
            u32 index = (v->room+n) % ROOM_COUNT;
            if (!(vis.visible & BIT(index))) continue;
            const Room *room = &scene->rooms[index];
            if (!pass) stats.rooms++;
            C3D_FVec planes[4];
            planesFor(planes, &vp, vis.windows[index]);
            bool bound = false;
            for (u32 i = room->first; i < room->first+room->count; ++i) {
                const Batch *batch = &scene->batches[i];
                if (batch->additive != pass || !inView(batch->low, batch->high, planes)) continue;
                if (!bound) {
                    bindVertices(scene, room->base);
                    bound = true;
                }
                // Rejoin consecutive visible clusters that use the same material.
                u32 count = batch->count;
                while (i+1 < room->first+room->count) {
                    const Batch *next = &scene->batches[i+1];
                    if (next->diffuse != batch->diffuse || next->light != batch->light ||
                        !inView(next->low, next->high, planes)) break;
                    count += next->count;
                    ++i;
                }
                submit(scene, batch, count, &stats);
            }
        }
    }
    return stats;
}
