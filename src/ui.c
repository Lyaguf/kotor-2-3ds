#include "ui.h"
#include "language.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

// Native RGB565 columns, stored bottom to top like the lower LCD framebuffer.
typedef struct { u8 width, alpha[14][14]; } Glyph;
static struct {
    float sx, ox, sy, oy;
    u16 hud[320][240], dialog[320][240], icons[ICON_COUNT][26][26], arrows[32][20][20];
} art;
static Glyph glyphs[95];
// U+00A0..017F and U+0400..0491. Keep the PC GUI's ASCII font untouched.
enum { LATIN = 0x180-0xa0, CYRILLIC = 0x492-0x400 };
static Glyph alphabet[LATIN+CYRILLIC];
static u16 (*screen)[240];
static u16 upper[400][240];
static int screenWidth;

bool uiLoad(FILE *file) {
    if (!fread(&art, sizeof(art), 1, file) || !fread(glyphs, sizeof(glyphs), 1, file)) return false;
    for (int i = 0; i < 95; ++i)
        if (!glyphs[i].width || glyphs[i].width > 14) return false;
    return true;
}

bool uiLoadAlphabet(FILE *file) {
    if (!fread(alphabet, sizeof(alphabet), 1, file)) return false;
    for (int i = 0; i < LATIN+CYRILLIC; ++i)
        if (!alphabet[i].width || alphabet[i].width > 14) return false;
    return true;
}

void uiBegin(bool dialog) {
    screenWidth = 320;
    screen = (u16 (*)[240])gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, NULL, NULL);
    memcpy(screen, dialog ? art.dialog : art.hud, sizeof(art.hud));
}

void uiRect(int x, int y, int width, int height, u16 color) {
    if (x < 0 || y < 0 || width <= 0 || height <= 0 || width > screenWidth-x || height > 240-y) return;
    for (int i = x; i < x+width; ++i)
        for (int j = 240-y-height; j < 240-y; ++j) screen[i][j] = color;
}

void uiTopBegin(void) {
    screen = upper;
    screenWidth = 400;
    uiRect(0,0,400,240,0x0041);
    uiRect(5,5,390,230,0x136b);
    uiRect(6,6,388,228,0x0082);
    for (int y = 8; y < 234; y += 3) uiRect(7,y,386,1,0x00a3);
}

// UI columns grow upwards. Convert only on menu changes, not at game frame rate.
void uiTopUpload(C3D_Tex *texture) {
    static const int spread[8] = {0,1,4,5,16,17,20,21};
    for (int y = 0; y < 240; y += 8)
        for (int x = 0; x < 400; x += 8) {
            u16 *tile = (u16 *)texture->data + (248-y)*512 + x*8;
            for (int i = 0; i < 8; ++i)
                for (int j = 0; j < 8; ++j)
                    tile[spread[i]+2*spread[j]] = upper[x+i][232-y+j];
        }
    C3D_TexFlush(texture);
    screen = (u16 (*)[240])gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, NULL, NULL);
    screenWidth = 320;
}

void uiBlit(int x, int y, int width, int height, const u16 *pixels) {
    if (x < 0 || y < 0 || width <= 0 || height <= 0 || width > screenWidth-x || height > 240-y) return;
    for (int i = 0; i < width; ++i)
        memcpy(&screen[x+i][240-y-height], pixels+i*height, height*sizeof(u16));
}

void uiPresent(void) {
    // Citro3D owns the top target only. Publish the completed lower LCD at VBlank.
    GSPGPU_FlushDataCache(screen, sizeof(art.hud));
    gfxScreenSwapBuffers(GFX_BOTTOM, false);
}

void uiBlank(void) {
    screenWidth = 320;
    screen = (u16 (*)[240])gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, NULL, NULL);
    memset(screen, 0, sizeof(art.hud));
    uiPresent();
}

static void pixel(int x, int y, u16 color) {
    if ((unsigned)x < (unsigned)screenWidth && (unsigned)y < 240) screen[x][239-y] = color;
}

static void sprite(int x, int y, const u16 *pixels, int size) {
    for (int i = 0; i < size; ++i)
        for (int j = size-1; j >= 0; --j, ++pixels)
            if (*pixels) pixel(x+i, y+j, *pixels);
}

void uiIcon(int x, int y, enum Icon icon) {
    sprite(x, y, &art.icons[icon][0][0], 26);
}

static const Glyph *nextGlyph(const char **at) {
    unsigned code = (u8)*(*at)++;
    if (code >= 32 && code <= 126) return &glyphs[code-32];
    // The exported repertoire fits in one or two UTF-8 bytes.
    if (code >= 0xc2 && code <= 0xdf && (**at & 0xc0) == 0x80) {
        code = ((code & 31) << 6) | (*(*at)++ & 63);
        if (code >= 0xa0 && code < 0x180) return &alphabet[code-0xa0];
        if (code >= 0x400 && code < 0x492) return &alphabet[LATIN+code-0x400];
    }
    return &glyphs['?'-32];
}

static void letter(int x, int y, const Glyph *g, int width, u16 color) {
    for (int i = 0; i < width; ++i) {
        if ((unsigned)(x+i) >= (unsigned)screenWidth) continue;
        int src = width == g->width ? i : ((2*i+1)*g->width)/(2*width);
        for (int j = 0; j < 14; ++j) {
            if ((unsigned)(y+j) >= 240) continue;
            // Five fractional bits fit between the blue and red RGB565 lanes.
            int a = (g->alpha[j][src]+4) >> 3;
            if (!a) continue;
            u16 *p = &screen[x+i][239-y-j];
            int b = 32-a;
            u32 rb = ((color & 0xf81f)*a + (*p & 0xf81f)*b) >> 5;
            u32 green = ((color & 0x07e0)*a + (*p & 0x07e0)*b) >> 5;
            *p = (rb & 0xf81f) | (green & 0x07e0);
        }
    }
}

typedef struct {
    const char *start, *end;
    int width;
} Line;

// Wrap on word boundaries, or between whole glyphs for a single long word.
static Line measure(const char *text, int limit) {
    Line line = {text, text, 0}, last = line;
    while (*text && *text != '\n') {
        if (*text == ' ') last = line;
        const Glyph *g = nextGlyph(&text);
        if (line.width + g->width > limit && line.width)
            return last.width ? last : line;
        line.width += g->width;
        line.end = text;
    }
    return line;
}

static void drawLine(int x, int y, int span, Line line, bool center, bool more, u16 color) {
    if (span < 1 || !line.width) return;
    // Compress only when needed. Use a running position so narrow letters
    // don't accumulate rounding error across a translated button or title.
    int width = line.width < span ? line.width : span;
    if (line.width > span*8/5) {
        width = (line.width*5+7)/8;
        more = true;
    }
    const Glyph *dot = &glyphs['.'-32];
    int right = x+span - (more ? 3*dot->width : 0);
    if (center && !more) x += (span-width)/2;
    int advance = 0, drawn = 0;
    while (line.start < line.end) {
        const Glyph *g = nextGlyph(&line.start);
        advance += g->width;
        int next = width == line.width ? advance : advance*width/line.width;
        int size = next-drawn;
        if (x+size > right) break;
        letter(x, y, g, size, color);
        x += size;
        drawn = next;
    }
    if (more && span >= 3*dot->width)
        for (int i = 0; i < 3; ++i) letter(x+i*dot->width, y, dot, dot->width, color);
}

static void label(int x, int y, int span, const char *text, bool center, u16 color) {
    Line line = measure(text, 1024);
    drawLine(x, y, span, line, center, *line.end != 0, color);
}

void uiLabel(int x, int y, int span, const char *text, u16 color) {
    label(x, y, span, languageText(text), false, color);
}

void uiLiteral(int x,int y,int span,const char *text,u16 color) {
    label(x,y,span,text,false,color);
}

void uiText(int x, int y, const char *text, u16 color) {
    label(x, y, screenWidth-x, languageText(text), false, color);
}

void uiCenter(int x, int y, const char *text, u16 color) {
    int radius = x < screenWidth/2 ? x : screenWidth-x;
    label(x-radius, y, 2*radius, languageText(text), true, color);
}

const char *uiLines(int x,int y,int width,const char *text,u16 color,int lines) {
    for (int i=0;*text && i<lines;++i) {
        Line line=measure(text,width);
        if (color) drawLine(x,y+14*i,width,line,false,false,color);
        text=line.end;
        while (*text==' ') ++text;
        if (*text=='\n') ++text;
    }
    return text;
}

int uiFitLines(int x, int y, int span, const char *text, u16 color, int rows) {
    Line lines[6];
    if (rows > 6) rows = 6;
    int count;
    const char *next;
    for (int scale = 8; scale >= 5; --scale) {
        next = text;
        count = 0;
        while (*next && count < rows) {
            while (*next == ' ') ++next;
            Line line = measure(next, span*8/scale);
            lines[count++] = line;
            next = line.end;
            while (*next == ' ') ++next;
            if (*next == '\n') ++next;
        }
        if (!*next) break;
    }
    for (int i = 0; i < count; ++i)
        drawLine(x, y+14*i, span, lines[i], false, i == count-1 && *next, color);
    return y+14*(count ? count : 1);
}

int uiParagraph(int x, int y, int span, const char *text, u16 color) {
    return uiFitLines(x, y, span, languageText(text), color, 6);
}

static void button(int x, int y, int span, int height, int inset, const char *title, bool selected) {
    u16 edge = selected ? GOLD : 0x23ed;
    for (int i = 0; i < span; ++i) {
        int pad = i < 2 || i >= span-2 ? 2 : 0;
        for (int j = pad; j < height-pad; ++j) {
            bool border = !i || i == span-1 || j == pad || j == height-1-pad;
            pixel(x+i, y+j, border ? edge : selected ? 0x1206 : 0x0965);
        }
    }
    label(x+inset, y+(height-14)/2, span-2*inset, title, true, selected ? GOLD : MINT);
}

void uiButton(int x, int y, int span, const char *title, bool selected) {
    button(x, y, span, 27, 3, languageText(title), selected);
}

void uiKey(int x,int y,const char *letter,bool selected) {
    button(x,y,25,27,3,letter,selected);
}

void uiReplyButton(int x, int y, int span, const char *title, bool selected) {
    // Keep the entire row touchable, including the gap.
    button(x, y+2, span, 25, 9, languageText(title), selected);
}

static int mapCoord(float value, int offset) {
    return (int)fmaxf(16+offset, fminf(151+offset, value+.5f));
}

void uiMap(const Camera *camera, const Vec2 *objective, bool refresh) {
    static int lastX, lastY, lastDir;
    int x = mapCoord(camera->pos.x*art.sx + art.ox,0);
    int y = mapCoord(camera->pos.y*art.sy + art.oy,36);
    int dir = (int)lroundf(camera->yaw * (32/TAU)) & 31;
    if (!refresh && x == lastX && y == lastY && dir == lastDir) return;
    if (!refresh) {
        // The last HUD is now the front buffer; never erase its arrow in place.
        u16 (*front)[240] = screen;
        screen = (u16 (*)[240])gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, NULL, NULL);
        memcpy(screen, front, sizeof(art.hud));
        for (int i = lastX-10; i < lastX+10; ++i)
            memcpy(&screen[i][230-lastY], &art.hud[i][230-lastY], 20*sizeof(u16));
    }
    if (objective) {
        int px = mapCoord(objective->x*art.sx + art.ox,0);
        int py = mapCoord(objective->y*art.sy + art.oy,36);
        for (int i = -5; i <= 5; ++i) {
            int dy = 5-abs(i);
            pixel(px+i, py+dy, GOLD);
            pixel(px+i, py-dy, GOLD);
        }
        pixel(px, py, GOLD);
    }
    sprite(x-10, y-10, &art.arrows[dir][0][0], 20);
    if (!refresh) uiPresent();
    lastX = x;
    lastY = y;
    lastDir = dir;
}
