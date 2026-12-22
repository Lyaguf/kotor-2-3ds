#include "title.h"
#include "creator.h"
#include "language.h"
#include "ui.h"
#include "logbook.h"
#include "gallery.h"
#include <string.h>

static C3D_Tex backdrop, menuTexture;
static u32 overlayColor;
static Vertex *quad;
static const char *const mainButtons[] = {"Continue", "New Game", "Load Game", "Language", "Movies", "Quit"};
enum { ROWS = sizeof(mainButtons)/sizeof(mainButtons[0]), FIRST = 40, PITCH = 30 };
static enum { MAIN, CREATE, LOAD, LANGUAGE, MOVIES, ERROR_LOAD, QUIT } state;
static int selected;
static bool saved, dirty, cancel;

bool titleLoad(FILE *file) {
    // The title image is composed at 400x240 inside a padded 512x256 texture.
    if (!C3D_TexInit(&backdrop,512,256,GPU_RGB565) || !C3D_TexInit(&menuTexture,512,256,GPU_RGB565) ||
        !fread(backdrop.data,backdrop.size,1,file)) return false;
    C3D_TexFlush(&backdrop);
    C3D_TexSetFilter(&backdrop,GPU_LINEAR,GPU_LINEAR);
    C3D_TexSetWrap(&backdrop,GPU_CLAMP_TO_EDGE,GPU_CLAMP_TO_EDGE);
    static const Vertex corners[] = {
        {{0,0,0},{0,0},{0}}, {{400,0,0},{400.f/512,0},{0}}, {{0,240,0},{0,240.f/256},{0}},
        {{400,240,0},{400.f/512,240.f/256},{0}}
    };
    quad = linearAlloc(sizeof(corners));
    if (!quad) return false;
    memcpy(quad,corners,sizeof(corners));
    GSPGPU_FlushDataCache(quad,sizeof(corners));
    return true;
}

void titleExit(void) {
    if (quad) linearFree(quad);
    if (backdrop.data) C3D_TexDelete(&backdrop);
    if (menuTexture.data) C3D_TexDelete(&menuTexture);
}

void titleOpen(void) {
    // Test saves stop in the medbay. Never resume one as the campaign.
    saved = logbookHasSave();
    selected = saved ? 0 : 1;
    state = MAIN;
    dirty = true;
}

static void home(int row) {
    state = MAIN;
    selected = row;
    dirty = true;
}

enum StartChoice titleInput(Scene *scene, Camera *camera, enum ShipPhase *phase, u32 down, touchPosition touch) {
    if (!down) return TITLE_STAY;
    if (state == LOAD) {
        enum PanelResult r = journalInput(scene,camera,phase,down,touch);
        if (r == PANEL_CLOSE) return TITLE_LOADED;
        if (r == PANEL_TITLE) home(2);
        return TITLE_STAY;
    }
    if (state == LANGUAGE) {
        if (languageInput(down,touch)) home(3);
        return TITLE_STAY;
    }
    if (state == MOVIES) {
        if (galleryInput(down,touch)) home(4);
        return TITLE_STAY;
    }
    dirty = true;
    bool touchPanel = (down & KEY_TOUCH) && touch.px >= 27 && touch.px < 293;
    if (state == ERROR_LOAD || state == QUIT) {
        if (down & (KEY_DLEFT|KEY_DRIGHT)) cancel = !cancel;
        if (touchPanel && touch.py >= 194 && touch.py < 221) {
            cancel = touch.px >= 160;
            down |= KEY_A;
        }
        if (down & KEY_B) home(selected);
        else if (down & KEY_A) {
            if (state == QUIT && !cancel) return TITLE_QUIT;
            home(selected);
        }
        return TITLE_STAY;
    }
    if (state==MAIN && (down&KEY_Y) && journalHasSave()) {
        state=LOAD;
        journalOpenLoad();
        return TITLE_STAY;
    }
    if (state == CREATE) {
        enum StartChoice choice=creatorInput(down,touch);
        if (choice!=TITLE_BACK) return choice;
        home(1);
        return TITLE_STAY;
    }
    if (down & KEY_B) {
        state = QUIT; cancel = true;
        return TITLE_STAY;
    }
    if (down & (KEY_DUP|KEY_DDOWN)) {
        int step = (down & KEY_DUP) ? -1 : 1;
        do selected = (selected+ROWS+step)%ROWS;
        while (!saved && selected == 0);
    }
    if (touchPanel && touch.py >= FIRST) {
        int row = touch.py-FIRST;
        if (row%PITCH < 27 && row/PITCH < ROWS) {
            selected = row/PITCH;
            down |= KEY_A;
        }
    }
    if (!(down & (KEY_A|KEY_START))) return TITLE_STAY;
    switch (selected) {
        case 0:
            if (saved) return TITLE_CONTINUE;
            state = ERROR_LOAD;
            break;
        case 1: state = CREATE; creatorOpen(); break;
        case 2: return TITLE_SAVES;
        case 3: state = LANGUAGE; languageOpen(); break;
        case 4: state = MOVIES; galleryOpen(); break;
        case 5: state = QUIT; cancel = true; break;
    }
    return TITLE_STAY;
}

static void menu(void) {
    if (state == LANGUAGE) { languageHud(); return; }
    if (state == LOAD) { journalHud("", "", false); return; }
    if (!dirty) return;
    dirty = false;
    uiBegin(true);
    if (state == QUIT || state == ERROR_LOAD) {
        uiCenter(160,22,"Main Menu",GOLD);
        uiParagraph(28,78,264,state == QUIT ? "Quit the game?" : "No usable save found for this installation.",PALE);
        if (state == QUIT) {
            uiButton(27,194,129,"Quit",!cancel);
            uiButton(164,194,129,"Cancel",cancel);
        } else uiButton(27,194,266,"Back",true);
    } else {
        uiCenter(160,14,"Main Menu",GOLD);
        if (journalHasSave()) uiCenter(160,222,"Y: Prologue test saves",DIM);
        for (int i = 0; i < ROWS; ++i) {
            if (!i && !saved) uiCenter(160,FIRST+6,mainButtons[i],DIM);
            else uiButton(27,FIRST+PITCH*i,266,mainButtons[i],i == selected);
        }
    }
    uiPresent();
}

void panelDraw(int transform, bool refresh) {
    if (refresh) uiTopUpload(&menuTexture);
    panelTexture(transform,&menuTexture);
}

void panelTexture(int transform, C3D_Tex *texture) {
    C3D_Mtx projection;
    Mtx_OrthoTilt(&projection,0,400,240,0,-1,1,false);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,transform,&projection);
    C3D_BufInfo *buf = C3D_GetBufInfo();
    BufInfo_Init(buf);
    BufInfo_Add(buf,quad,sizeof(Vertex),3,0x210);
    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env,C3D_Both,texture ? GPU_TEXTURE0 : GPU_CONSTANT,0,0);
    C3D_TexEnvFunc(env,C3D_Both,GPU_REPLACE);
    if (texture) C3D_TexBind(0,texture);
    else C3D_TexEnvColor(env,overlayColor);
    C3D_CullFace(GPU_CULL_NONE);
    C3D_DepthTest(false,GPU_ALWAYS,GPU_WRITE_COLOR);
    C3D_DrawArrays(GPU_TRIANGLE_STRIP,0,4);
    C3D_TexEnvSrc(env,C3D_Both,GPU_TEXTURE0,GPU_TEXTURE1,0);
    C3D_TexEnvFunc(env,C3D_Both,GPU_MODULATE);
    C3D_CullFace(GPU_CULL_BACK_CCW);
    C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
}

void panelOverlay(int transform,const float rgba[4]) {
    if (rgba[3]<=0.001f) return;
    overlayColor=0;
    for (int i=0;i<4;++i) {
        float value=rgba[i]<0 ? 0 : rgba[i]>1 ? 1 : rgba[i];
        overlayColor|=(u32)(value*255+.5f)<<(8*i);
    }
    C3D_AlphaTest(false,GPU_ALWAYS,0);
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_SRC_ALPHA,GPU_ONE_MINUS_SRC_ALPHA,GPU_ONE,GPU_ZERO);
    panelTexture(transform,NULL);
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
}

void titleDraw(int transform) {
    if (state == MOVIES && galleryDraw(transform)) return;
    if (state == CREATE) {
        if (dirty) creatorTop();
        panelDraw(transform,dirty);
        if (dirty) creatorBottom();
        dirty=false;
        return;
    }
    panelTexture(transform,&backdrop);
    if (state != MOVIES) menu();
}
