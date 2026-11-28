/*
 * The original look's sky and mountain drawn by the GE (see draw.h,
 * rr_draw_set_vec_gpu): gfx recorded them as triangles with a colour per
 * corner; here they are drawn in order, Gouraud-shaded and blended
 * source-over, straight from the recording (its layout is the GE's
 * colour + float position vertex). The colours are turned into the GE's
 * byte order in place, so the recording is only good for one drawing.
 *
 * The GE does not anti-alias: edges come out a little harder than the
 * CPU's.
 */
#include "psp_vec.h"

#include <pspgu.h>
#include <pspkernel.h>
#include <stdint.h>

/* 0xAARRGGBB -> 0xAABBGGRR */
static inline uint32_t swap_rb(uint32_t v)
{
    v = __builtin_bswap32(v);
    return (v >> 8) | (v << 24);
}

static void draw(gfx_vec_vtx_t * v, int n)
{
    /* at most 65535 corners a call (16 bits); 65535 = 3 x 21845 */
    for(int i = 0; i < n; i += 65535)
        sceGuDrawArray(GU_TRIANGLES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D,
                       n - i < 65535 ? n - i : 65535, NULL, v + i);
}

void psp_vec_draw(const gfx_vec_t * vec)
{
    if(vec->n == 0) return;
    gfx_vec_vtx_t * v = vec->v;
    for(int i = 0; i < vec->n; i++) v[i].c = swap_rb(v[i].c);
    sceKernelDcacheWritebackRange(v, (unsigned)vec->n * sizeof(*v));
    sceGuDisable(GU_TEXTURE_2D);
    sceGuShadeModel(GU_SMOOTH);
    sceGuEnable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    for(int i = 0; i < vec->n;) {
        float z = v[i].z;
        int j = i;
        while(j < vec->n && v[j].z == z) j += 3;
        if(z == 0) draw(v + i, j - i);
        else {
            /* a union: mark its pixels in the stencil (the framebuffer's
             * alpha) without touching the colour, then colour each marked
             * pixel once, clearing the mark as it goes */
            sceGuEnable(GU_STENCIL_TEST);
            sceGuDisable(GU_BLEND);
            sceGuPixelMask(0x00FFFFFF);
            sceGuStencilFunc(GU_ALWAYS, 1, 0xFF);
            sceGuStencilOp(GU_KEEP, GU_KEEP, GU_REPLACE);
            draw(v + i, j - i);
            sceGuPixelMask(0);
            sceGuEnable(GU_BLEND);
            sceGuStencilFunc(GU_EQUAL, 1, 0xFF);
            sceGuStencilOp(GU_KEEP, GU_KEEP, GU_ZERO);
            draw(v + i, j - i);
            sceGuDisable(GU_STENCIL_TEST);
        }
        i = j;
    }
    sceGuEnable(GU_TEXTURE_2D);
}
