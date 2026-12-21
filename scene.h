#pragma once
#include <3ds.h>
#include <citro3d.h>

#define ROOM_COUNT 15
#define TAU 6.28318530718f

#ifdef SCENE_FROM_SD
#define SCENE_PATH "sdmc:/3ds/Deckwalk/scene.bin"
#else
#define SCENE_PATH "romfs:/scene.bin"
#endif

// EB12: native scene, title, journal, party, sectors, PLT2 campaign archive and languages.
typedef struct { float x, y; } Vec2;
typedef struct { float x, y, z; } Point;
typedef struct { Point pos; float uv[2], light[2]; } Vertex;
typedef struct { Point a, b, c; } Floor;
typedef struct {
    char magic[4];
    u32 rooms, batches, floors, vertices, indices, textures;
    u32 portals, walls, doors, dynamicBase, droidFirst;
    float x, y, yaw;
} Header;
typedef struct {
    u32 neighbors, first, count, base, floor, floorCount;
    float x, y;
} Room;
typedef struct {
    u32 diffuse, light, start, count, additive;
    Point low, high;
    float travel;
} Batch;
typedef struct { u32 a, b; s32 gate; Vec2 left, right; } Portal;
typedef struct { u32 mask; Vec2 a, b; } Wall;
typedef struct { u32 mask; Point pos; float angle, open; } Door;
typedef struct {
    Header header;
    Room *rooms;
    Batch *batches;
    Floor *floors;
    Portal *portals;
    Wall *walls;
    Door *doors;
    Door *hold;
    bool holdUnlocked;
    u32 lockedDoors;
    Vertex *vertices;
    u16 *indices;
    C3D_Tex *textures;
    u32 loaded;
} Scene;

typedef struct {
    Point pos;  // Droid ground contact, independent of the orbiting eye.
    float yaw, pitch, facing;
    float moveYaw, stickAngle, lookDelay, boom;
    u32 room;
    bool firstPerson, steering, looking, moving, adjusting;
} Camera;
typedef struct { Point eye, target; u32 room; } View;
typedef struct { u32 calls, triangles, rooms; } DrawStats;

bool jumpTo(const Scene *scene, Camera *camera, int room);
bool restoreCamera(const Scene *scene, Camera *camera);
Vec2 travelInput(Camera *camera,u32 held,float dt);
void followTravel(Camera *camera,Point before,float dt);
void moveCamera(const Scene *scene, Camera *camera, u32 held, float dt);
void updateDoors(Scene *scene, const Camera *camera, float dt);
View cameraView(const Scene *scene, Camera *camera, float dt);
DrawStats draw(const Scene *scene, const Camera *camera, const View *view, const C3D_Mtx *projection, int transform);
