#pragma once
#include "scene.h"
#include <math.h>

// Two Morton-tiled cells: a radial falloff and a soft selection ring.
static inline bool glowInit(C3D_Tex *tex) {
    if (!C3D_TexInit(tex, 64, 32, GPU_RGB565)) return false;
    u16 *texels = tex->data;
    for (int y = 0; y < 32; ++y) for (int x = 0; x < 32; ++x) {
        int a = 0;
        for (int i = 0; i < 3; ++i) a |= ((x>>i)&1)<<(2*i) | ((y>>i)&1)<<(2*i+1);
        float dx = (x-15.5f)/16, dy = (y-15.5f)/16;
        float d2 = dx*dx+dy*dy;
        float f = fmaxf(0, 1-d2);
        float ring = fmaxf(0, 1-7*fabsf(sqrtf(d2)-.82f));
        int index = ((y>>3)*8+(x>>3))*64+a;
        texels[index] = (u16)(31*f*f)*0x0841;
        texels[index+4*64] = (u16)(31*ring)*0x0841;
    }
    C3D_TexFlush(tex);
    C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
    C3D_TexSetWrap(tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    return true;
}
