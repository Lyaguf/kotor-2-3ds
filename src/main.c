#include "story.h"
#include "journey.h"
#include "ui.h"
#include "title.h"
#include "battle.h"
#include "actors.h"
#include "party.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TRANSFER (GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8))
#define SWEEP_SECONDS 12.0f

static Scene scene;
static FILE *assets;
static Camera camera;
static shaderProgram_s program;
static DVLB_s *shader;
static u32 shaderData[1024];
static int transform;
static C3D_Mtx projection;

static bool validRanges(const Scene *s) {
    const Header *h = &s->header;
    if (h->dynamicBase >= h->vertices || h->droidFirst >= h->batches) return false;
    for (u32 i = 0; i < h->rooms; ++i) {
        const Room *r = &s->rooms[i];
        if (r->first+r->count < r->first || r->first+r->count > h->droidFirst ||
            r->floor+r->floorCount < r->floor || r->floor+r->floorCount > h->floors ||
            r->base >= h->dynamicBase) return false;
    }
    for (u32 i = 0; i < h->portals; ++i) {
        const Portal *p = &s->portals[i];
        if (p->a >= h->rooms || p->b >= h->rooms || p->gate >= (s32)h->doors) return false;
    }
    u32 start = 0, room = 0;
    for (u32 i = 0; i < h->batches; ++i) {
        const Batch *b = &s->batches[i];
        if (b->diffuse >= h->textures || b->light >= h->textures || b->start != start ||
            !b->count || b->count % 3 || b->count > h->indices-start) return false;
        while (room < h->rooms && i >= s->rooms[room].first+s->rooms[room].count) ++room;
        u32 base = room < h->rooms ? s->rooms[room].base : h->dynamicBase;
        for (u32 j = start; j < start+b->count; ++j)
            if (base+s->indices[j] >= h->vertices) return false;
        start += b->count;
    }
    return start == h->indices;
}

static bool loadScene(FILE *f) {
    Header *h = &scene.header;
    if (!fread(h, sizeof(*h), 1, f) || (memcmp(h->magic, "EB12", 4) && memcmp(h->magic, "EB13", 4)) ||
        h->rooms != ROOM_COUNT ||
        h->batches > 2048 || h->floors > 2048 || h->vertices > 300000 || h->indices > 600000 ||
        h->textures > 256 || h->portals > 64 || h->walls > 4096 || h->doors > 64)
        return false;
    if (!uiLoad(f) || !titleLoad(f)) return false;
    scene.rooms = malloc(h->rooms * sizeof(Room));
    scene.batches = malloc(h->batches * sizeof(Batch));
    scene.floors = malloc(h->floors * sizeof(Floor));
    scene.portals = malloc(h->portals * sizeof(Portal));
    scene.walls = malloc(h->walls * sizeof(Wall));
    scene.doors = malloc(h->doors * sizeof(Door));
    scene.vertices = linearAlloc(h->vertices * sizeof(Vertex));
    scene.indices = linearAlloc(h->indices * sizeof(u16));
    scene.textures = calloc(h->textures, sizeof(C3D_Tex));
    if (!scene.rooms || !scene.batches || !scene.floors || !scene.portals || !scene.walls ||
        !scene.doors || !scene.vertices || !scene.indices || !scene.textures)
        return false;
    if (fread(scene.rooms, sizeof(Room), h->rooms, f) != h->rooms ||
        fread(scene.batches, sizeof(Batch), h->batches, f) != h->batches ||
        fread(scene.floors, sizeof(Floor), h->floors, f) != h->floors ||
        fread(scene.portals, sizeof(Portal), h->portals, f) != h->portals ||
        fread(scene.walls, sizeof(Wall), h->walls, f) != h->walls ||
        fread(scene.doors, sizeof(Door), h->doors, f) != h->doors ||
        fread(scene.vertices, sizeof(Vertex), h->vertices, f) != h->vertices ||
        fread(scene.indices, sizeof(u16), h->indices, f) != h->indices || !validRanges(&scene))
        return false;
    GSPGPU_FlushDataCache(scene.vertices, h->vertices * sizeof(Vertex));
    GSPGPU_FlushDataCache(scene.indices, h->indices * sizeof(u16));
    for (u32 i = 0; i < h->textures; ++i) {
        struct { u16 w, h, light, alpha; } t;
        C3D_Tex *tex = &scene.textures[i];
        if (!fread(&t, sizeof(t), 1, f) || !C3D_TexInit(tex, t.w, t.h, t.alpha ? GPU_RGBA5551 : GPU_RGB565))
            return false;
        scene.loaded++;
        if (!fread(tex->data, tex->size, 1, f)) return false;
        C3D_TexFlush(tex);
        C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
        GPU_TEXTURE_WRAP_PARAM wrap = t.light ? GPU_CLAMP_TO_EDGE : GPU_REPEAT;
        C3D_TexSetWrap(tex, wrap, wrap);
    }
    return storyLoad(f, &scene);
}

static void releaseScene(void) {
    storyExit();
    if (assets) fclose(assets);
    titleExit();
    for (u32 i = 0; i < scene.loaded; ++i) C3D_TexDelete(&scene.textures[i]);
    free(scene.textures);
    if (scene.indices) linearFree(scene.indices);
    if (scene.vertices) linearFree(scene.vertices);
    free(scene.doors);
    free(scene.walls);
    free(scene.portals);
    free(scene.floors);
    free(scene.batches);
    free(scene.rooms);
    if (shader) {
        shaderProgramFree(&program);
        DVLB_Free(shader);
    }
}

static bool setup(void) {
    assets = fopen(SCENE_PATH, "rb");
    if (!assets || !loadScene(assets)) return false;
    FILE *f = fopen("romfs:/scene.shbin", "rb");
    if (!f) return false;
    size_t size = fread(shaderData, 1, sizeof(shaderData), f);
    fclose(f);
    if (!size || size == sizeof(shaderData)) return false;
    shader = DVLB_ParseFile(shaderData, size);
    if (!shader) return false;
    shaderProgramInit(&program);
    if (R_FAILED(shaderProgramSetVsh(&program, &shader->DVLE[0]))) return false;
    C3D_BindProgram(&program);
    transform = shaderInstanceGetUniformLocation(program.vertexShader, "viewProjection");
    C3D_AttrInfo *attrs = C3D_GetAttrInfo();
    AttrInfo_Init(attrs);
    AttrInfo_AddLoader(attrs, 0, GPU_FLOAT, 3);
    AttrInfo_AddLoader(attrs, 1, GPU_FLOAT, 2);
    AttrInfo_AddLoader(attrs, 2, GPU_FLOAT, 2);
    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, GPU_TEXTURE1, 0);
    C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);
    C3D_AlphaTest(true, GPU_GREATER, 127);
    C3D_CullFace(GPU_CULL_BACK_CCW);
    Mtx_PerspTilt(&projection, C3D_AngleFromDegrees(65.0f), C3D_AspectRatioTop, 0.06f, 85.0f, false);
    return transform >= 0;
}

static void benchmarkHud(void) {
    consoleClear();
    printf("\x1b[1;2H\x1b[36mEBON HAWK  /  001EBO\x1b[0m"
           "\x1b[3;2HNEW 3DS   |   400 x 240   |   MONO"
           "\x1b[15;2H\x1b[36mCONTROLS\x1b[0m"
           "\x1b[17;2HCircle Pad    Move / strafe"
           "\x1b[18;2HC-Stick       Look around"
           "\x1b[19;2HD-Pad         Look around"
           "\x1b[20;2HL / R         Turn"
           "\x1b[21;2HB             Hold to run"
           "\x1b[22;2HX             Next room"
           "\x1b[23;2HB + X         Return to cockpit"
           "\x1b[24;2HA             Run 12s sweep / cancel"
           "\x1b[25;2HSELECT        Switch camera"
           "\x1b[26;2HY / Touch     Return to prologue"
           "\x1b[27;2HSTART         Exit");
    printf("\x1b[13;2HDSP: %s", storySound() ? "Ready" : "Unavailable - subtitles only");
}

static void run(C3D_RenderTarget *top) {
    Camera saved = camera;
    Door *hold = scene.hold;
    bool benchmark = false;
    storyStart();
    u64 last = svcGetSystemTick(), sample = last, start = 0;
    u32 frames = 0, sweepFrames = 0;
    float fps = 0, worst = 0, result = 0, initialYaw = 0;
    while (aptMainLoop()) {
        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
        u64 now = svcGetSystemTick();
        float elapsed = (now - last) / (float)SYSCLOCK_ARM11;
        last = now;
        hidScanInput();
        u32 down = hidKeysDown();
        touchPosition point = {0};
        if (down & KEY_TOUCH) {
            hidTouchRead(&point);
            down |= benchmark ? KEY_Y : storyTouch(point);
        }
        if (benchmark && (down & KEY_START)) {
            C3D_FrameEnd(0);
            break;
        }
        float dt = fminf(.05f, elapsed);
        bool debugChord = (down & KEY_Y) && (hidKeysHeld() & (KEY_L | KEY_R)) == (KEY_L | KEY_R);
        bool paused = !benchmark && storyInput(&scene, &camera, debugChord ? down & ~KEY_Y : down, point, dt);
        if (storyQuit()) {
            C3D_FrameEnd(0);
            break;
        }
        C3D_RenderTargetClear(top, C3D_CLEAR_ALL, 0x050812ff, 0);
        C3D_FrameDrawOn(top);
        if (storyTitle()) {
            titleDraw(transform);
            C3D_FrameEnd(0);
            continue;
        }
        C3D_Tex *shading = &scene.textures[scene.batches[scene.header.droidFirst].light];
        if (journeyActive()) {
            journeyDraw(shading,transform);
            // Campaign uploads flush their own buffers. Flush the command
            // list here instead of flushing the entire linear heap again.
            C3D_FrameEnd(GX_CMDLIST_FLUSH);
            continue;
        }
        if (battleDraw(shading,transform) || storyPanel(transform,down != 0)) {
            storyHud(&camera,false);
            C3D_FrameEnd(0);
            continue;
        }
        Point before = camera.pos;
        bool toggle = !paused && (benchmark ? (down & KEY_Y) != 0 : debugChord);
        if (toggle) {
            benchmark = !benchmark;
            start = 0;
            result = 0;
            if (benchmark) {
                saved = camera;
                scene.hold = NULL;
                consoleInit(GFX_BOTTOM, NULL);
                benchmarkHud();
            } else {
                gfxSetDoubleBuffering(GFX_BOTTOM, true);
                camera = saved;
                scene.hold = hold;
                hold->open = scene.holdUnlocked ? 1 : 0;
            }
            paused = true;
        }
        if (!paused && (down & (KEY_SELECT | (benchmark ? KEY_X | KEY_A : 0)))) {
            camera.steering = false;
            camera.lookDelay = 0;
            bool sweep = (down & KEY_A) && !start;
            start = 0;
            result = 0;
            if (benchmark && (down & KEY_X))
                jumpTo(&scene, &camera, (hidKeysHeld() & KEY_B) ? -1 : (int)((camera.room+1) % ROOM_COUNT));
            else if (down & KEY_SELECT) {
                camera.firstPerson = !camera.firstPerson;
                camera.pitch = 0;
                camera.boom = 4;
            } else if (sweep) {
                initialYaw = camera.yaw;
                start = now;
                sweepFrames = 0;
                worst = 0;
            }
        }
        float seconds = start ? (now - start) / (float)SYSCLOCK_ARM11 : 0;
        if (start) {
            if (sweepFrames) worst = fmaxf(worst, elapsed * 1000);
            if (seconds >= SWEEP_SECONDS) {
                result = sweepFrames / seconds;
                start = 0;
                camera.yaw = initialYaw;
            } else {
                camera.yaw = initialYaw + TAU * seconds / SWEEP_SECONDS;
                sweepFrames++;
            }
        } else if (!paused) moveCamera(&scene, &camera, hidKeysHeld(), dt);
        else camera.steering = camera.adjusting = false;
        updateDoors(&scene, &camera, dt);
        View view;
        C3D_Mtx shot;
        bool cinematic = !benchmark && storyShot(&view, &shot);
        if (!cinematic) view = cameraView(&scene, &camera, dt);
        if (hero.human) actorsStep(paused ? 0 : hypotf(camera.pos.x-before.x,camera.pos.y-before.y),paused ? 0 : dt);
        DrawStats stats = draw(&scene, &camera, &view, cinematic ? &shot : &projection, transform);
        if (!benchmark) storyHud(&camera, toggle);
        float interval = (now - sample) / (float)SYSCLOCK_ARM11;
        if (benchmark && (interval >= 0.5f || !frames || down)) {
            if (interval >= 0.5f) {
                fps = frames / interval;
                sample = now;
                frames = 0;
            }
            printf("\x1b[5;2HRoom %02lu / 15    %6.2f, %6.2f "
                   "\x1b[7;2H\x1b[32m%5.1f FPS\x1b[0m     GPU %6.2f ms  "
                   "\x1b[8;2H%5lu triangles   %3lu draws   "
                   "\x1b[9;2H%-13s    %2lu room%s visible  ",
                   (unsigned long)camera.room+1, camera.pos.x, camera.pos.y, fps, C3D_GetDrawingTime(),
                   (unsigned long)stats.triangles, (unsigned long)stats.calls,
                   camera.firstPerson ? "First person" : "T3-M4", (unsigned long)stats.rooms,
                   stats.rooms == 1 ? "" : "s");
            if (start) printf("\x1b[11;2HSweep    %4.1f / 12 s              ", seconds);
            else if (result) printf("\x1b[11;2HAvg %5.1f FPS  Worst %6.1f ms    ", result, worst);
            else printf("\x1b[11;2HPress A for a 360-degree sweep.    ");
        }
        frames++;
        C3D_FrameEnd(0);
    }
}

int main(void) {
    gfxInit(GSP_BGR8_OES, GSP_RGB565_OES, false);
    osSetSpeedupEnable(true);
    bool mounted = R_SUCCEEDED(romfsInit());
    bool ready = C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C3D_RenderTarget *top = ready ? C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8) : NULL;
    if (top && mounted && setup() && jumpTo(&scene, &camera, -1)) {
        C3D_RenderTargetSetOutput(top, GFX_TOP, GFX_LEFT, TRANSFER);
        run(top);
    } else {
        consoleInit(GFX_BOTTOM, NULL);
        consoleClear();
#ifdef SCENE_FROM_SD
        printf("Scene data missing or invalid.\n"
               "Run prepare.cmd with your PC game,\n"
               "then copy the 3ds folder to the SD.\n"
               "Expected: " SCENE_PATH "\n");
#else
        printf("Scene load failed. Check the package.\n");
#endif
        printf("START: exit\n");
        while (aptMainLoop()) {
            hidScanInput();
            if (hidKeysDown() & KEY_START) break;
            gspWaitForVBlank();
        }
    }
    releaseScene();
    if (ready) C3D_Fini();
    if (mounted) romfsExit();
    gfxExit();
    return 0;
}
