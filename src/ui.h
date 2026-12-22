#pragma once
#include "scene.h"
#include <stdio.h>

#define MINT 0x5f59
#define GOLD 0xff0a
#define PALE 0xdffb
#define DIM  0x7d52

enum Icon { BOOK, USE, PORTRAIT, ITEM, DOOR, GALAXY_MAP, MEDPAC, ICON_COUNT };

bool uiLoad(FILE *file);
void uiBegin(bool dialog);
void uiRect(int x, int y, int width, int height, u16 color);
void uiTopBegin(void);
void uiTopUpload(C3D_Tex *texture);
void uiText(int x, int y, const char *text, u16 color);
void uiLabel(int x, int y, int span, const char *text, u16 color);
void uiLiteral(int x,int y,int span,const char *text,u16 color);
void uiKey(int x,int y,const char *letter,bool selected);
void uiCenter(int x, int y, const char *text, u16 color);
int uiFitLines(int x, int y, int width, const char *text, u16 color, int rows);
int uiParagraph(int x, int y, int width, const char *text, u16 color);
const char *uiLines(int x,int y,int width,const char *text,u16 color,int lines);
void uiIcon(int x, int y, enum Icon icon);
void uiButton(int x, int y, int width, const char *title, bool selected);
void uiReplyButton(int x, int y, int width, const char *title, bool selected);
void uiMap(const Camera *camera, const Vec2 *objective, bool refresh);
void uiBlit(int x, int y, int width, int height, const u16 *pixels);
void uiPresent(void);
void uiBlank(void);
