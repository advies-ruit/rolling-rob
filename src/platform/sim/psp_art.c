/*
 * The art look drawn by the PSP's GE (see art.h, "The GPU path"): the game
 * describes the frame in a scene, and this draws it. The CPU then only draws
 * what has no picture (beam, flags, glows, particles) into the canvas.
 *
 * - Background: one BGR565 texture, in strips 64 texels wide.
 * - Ground: triangle strips along the surface, one vertex every second
 *   column (the surface is the physics' straight segments, so the cut corners
 *   are a fraction of a pixel). The tile repeats (GU_REPEAT), its mirrored
 *   copies baked in. Over it: the half-bright band (the texture modulated by
 *   grey), the lip (the same texture read as 16-bit indices into a palette of
 *   lip colours by the texel's green), and one row of anti-aliasing above,
 *   its alpha running from 0 to 1 with the vertices.
 * - Sprites (trees, figures, text): premultiplied, blended ONE /
 *   ONE_MINUS_SRC_ALPHA, clipped here so no vertex is off screen.
 * - Lights, as art's apply_light: new = c + c*k*t + 255*s*t, with
 *   t = (1 - d^2)^2 from a texture: one pass adds c*(k t) (source factor
 *   DST_COLOR), a second adds s*t.
 */
#include "psp_art.h"

#include <pspgu.h>
#include <pspkernel.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

typedef struct {
    unsigned short u, v;
    uint32_t color;
    short x, y, z;
    short pad;
} vtx16_t;

typedef struct {
    float u, v;
    uint32_t color;
    float x, y, z;
} vtxf_t;

static int s_w, s_h;
static uint32_t s_light_tex[64 * 64] __attribute__((aligned(16)));

void psp_art_init(void)
{
    for(int y = 0; y < 64; y++)
        for(int x = 0; x < 64; x++) {
            float dx = ((float)x + 0.5f) / 32.0f - 1.0f, dy = ((float)y + 0.5f) / 32.0f - 1.0f;
            float t = 1.0f - (dx * dx + dy * dy);
            t = t > 0 ? t * t : 0;
            uint32_t v = (uint32_t)(t * 255.0f + 0.5f);
            s_light_tex[y * 64 + x] = 0xFF000000u | v << 16 | v << 8 | v;
        }
    sceKernelDcacheWritebackRange(s_light_tex, sizeof(s_light_tex));
}

static int pow2(int n)
{
    int p = 8;
    while(p < n) p <<= 1;
    return p;
}

/* A w x h piece of a texture (bytes per texel bpp, stride in texels) from
 * texel (sx, sy) to the screen at (dx, dy), 1:1, clipped to the screen.
 * The format and texture function are the caller's. */
static void tex_rect(const void * px, int bpp, int stride, int sx, int sy, int w, int h, int dx, int dy, uint32_t color)
{
    if(dx < 0) {
        sx -= dx;
        w += dx;
        dx = 0;
    }
    if(dy < 0) {
        sy -= dy;
        h += dy;
        dy = 0;
    }
    if(dx + w > s_w) w = s_w - dx;
    if(dy + h > s_h) h = s_h - dy;
    if(w <= 0 || h <= 0) return;
    /* rows sy.. through the base pointer: then v runs from 0 */
    const uint8_t * base = (const uint8_t *)px + (size_t)sy * (size_t)stride * (size_t)bpp;
    int th = pow2(h);
    if(th > 512) th = 512;
    for(int x = 0; x < w; x += 64) {
        int n = w - x < 64 ? w - x : 64;
        int c = sx + x, al = c & ~7, u = c - al; /* the base 16-byte aligned */
        sceGuTexImage(0, pow2(u + n), th, stride, base + (size_t)al * (size_t)bpp);
        vtx16_t * v = sceGuGetMemory(2 * sizeof(vtx16_t));
        v[0] = (vtx16_t){ (unsigned short)u, 0, color, (short)(dx + x), (short)dy, 0, 0 };
        v[1] = (vtx16_t){ (unsigned short)(u + n), (unsigned short)h, color, (short)(dx + x + n), (short)(dy + h), 0, 0 };
        sceGuDrawArray(GU_SPRITES, GU_TEXTURE_16BIT | GU_COLOR_8888 | GU_VERTEX_16BIT | GU_TRANSFORM_2D, 2, NULL, v);
    }
}

static void quads(const rr_art_quad_t * q, int n)
{
    for(int i = 0; i < n; i++)
        if(q[i].px) tex_rect(q[i].px, 4, q[i].stride, 0, 0, q[i].w, q[i].h, q[i].x, q[i].y, 0xFFFFFFFFu);
}

static void blend_premultiplied(void)
{
    sceGuEnable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_FIX, GU_ONE_MINUS_SRC_ALPHA, 0xFFFFFF, 0);
}

/* One triangle strip under the surface, from e + top to e + bottom (pixels;
 * bottom >= 1e6: to the bottom of the screen), alpha a_top at the top and
 * a_bot at the bottom, colour rgb. */
static void ground_strip(const rr_art_scene_t * S, float top, float bottom, uint32_t rgb, uint32_t a_top, uint32_t a_bot)
{
    int n = 0;
    int cols = (S->w + 1) / 2 + 1;
    vtxf_t * v = sceGuGetMemory((unsigned)(2 * cols) * sizeof(vtxf_t));
    float fh = (float)S->h;
    for(int i = 0; i < cols; i++) {
        int c = i * 2 < S->w ? i * 2 : S->w - 1;
        float x = i == 0 ? 0.0f : (i == cols - 1 ? (float)S->w : (float)c + 0.5f);
        int32_t ei = S->edge[c];
        float e = ei == INT32_MAX ? fh + 2.0f : (float)ei / 256.0f;
        float y0 = e + top, y1 = bottom >= 1e6f ? fh : e + bottom;
        if(y0 < 0) y0 = 0;
        if(y0 > fh) y0 = fh;
        if(y1 < y0) y1 = y0;
        if(y1 > fh) y1 = fh;
        float u = (float)S->u0 + x, vt = (float)S->v0;
        v[n++] = (vtxf_t){ u, vt + y0, a_top << 24 | rgb, x, y0, 0 };
        v[n++] = (vtxf_t){ u, vt + y1, a_bot << 24 | rgb, x, y1, 0 };
    }
    sceGuDrawArray(GU_TRIANGLE_STRIP, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D, n, NULL, v);
}

static void ground(const rr_art_scene_t * S)
{
    float lip = (float)S->lip / 256.0f, band = (float)S->band / 256.0f;
    sceGuTexWrap(GU_REPEAT, GU_REPEAT);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    sceGuTexMode(GU_PSM_5650, 0, 0, 0);
    sceGuTexImage(0, S->tile, S->tile, S->tile, S->tex);
    sceGuDisable(GU_BLEND);
    ground_strip(S, 0.5f, 2e6f, 0xFFFFFF, 255, 255);
    ground_strip(S, 0.5f, band, 0x808080, 255, 255);
    if(S->lip_clut) {
        /* the lip: the texel as a 16-bit index, its green picks the colour */
        sceGuClutMode(GU_PSM_8888, 5, 0x3F, 0);
        sceGuClutLoad(64 / 8, S->lip_clut);
        sceGuTexMode(GU_PSM_T16, 0, 0, 0);
        sceGuTexImage(0, S->tile, S->tile, S->tile, S->tex);
        ground_strip(S, 0.5f, lip, 0xFFFFFF, 255, 255);
    }
    /* the surface row, anti-aliased against the background */
    sceGuEnable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    ground_strip(S, -0.5f, 0.5f, S->lip_clut ? 0xFFFFFF : 0x808080, 0, 255);
    sceGuTexMode(GU_PSM_8888, 0, 0, 0);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
}

void psp_art_draw_back(const rr_art_scene_t * S)
{
    s_w = S->w;
    s_h = S->h;
    sceGuDisable(GU_BLEND);
    sceGuTexFilter(GU_NEAREST, GU_NEAREST);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    if(S->bg) {
        sceGuTexMode(GU_PSM_5650, 0, 0, 0);
        /* the picture's edge rows and columns repeat beyond it, as gfx_under */
        tex_rect(S->bg, 2, S->bg_stride, 0, 0, S->bg_w, S->bg_h, S->bg_x, S->bg_y, 0xFFFFFFFFu);
    }
    sceGuTexMode(GU_PSM_8888, 0, 0, 0);
    blend_premultiplied();
    quads(S->back, S->back_n);
    if(S->tex) ground(S);
    blend_premultiplied();
    quads(S->deco, S->deco_n);
    /* back to psp_present's state */
    sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    sceGuDisable(GU_BLEND);
}

void psp_art_draw_figures(const rr_art_scene_t * S)
{
    sceGuTexMode(GU_PSM_8888, 0, 0, 0);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    blend_premultiplied();
    quads(S->fig, S->fig_n);
    sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
}

static uint32_t channel(float v)
{
    v = v * 255.0f + 0.5f;
    return v <= 0 ? 0 : v >= 255.0f ? 255 : (uint32_t)v;
}

static void light_pass(const rr_art_light_t * l, float k)
{
    uint32_t col = 0xFF000000u | channel(k * l->cb) << 16 | channel(k * l->cg) << 8 | channel(k * l->cr);
    float r = l->r;
    int x0 = (int)floorf(l->x - r), y0 = (int)floorf(l->y - r), x1 = (int)ceilf(l->x + r), y1 = (int)ceilf(l->y + r);
    /* clip, moving the texture coordinates with the edge */
    float su = 64.0f / (float)(x1 - x0), sv = 64.0f / (float)(y1 - y0);
    float u0 = 0, v0 = 0, u1 = 64, v1 = 64;
    if(x0 < 0) { u0 = (float)(-x0) * su; x0 = 0; }
    if(y0 < 0) { v0 = (float)(-y0) * sv; y0 = 0; }
    if(x1 > s_w) { u1 = 64.0f - (float)(x1 - s_w) * su; x1 = s_w; }
    if(y1 > s_h) { v1 = 64.0f - (float)(y1 - s_h) * sv; y1 = s_h; }
    if(x0 >= x1 || y0 >= y1) return;
    vtxf_t * v = sceGuGetMemory(2 * sizeof(vtxf_t));
    v[0] = (vtxf_t){ u0, v0, col, (float)x0, (float)y0, 0 };
    v[1] = (vtxf_t){ u1, v1, col, (float)x1, (float)y1, 0 };
    sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D, 2, NULL, v);
}

void psp_art_draw_front(const rr_art_scene_t * S)
{
    if(S->light_n) {
        sceGuTexMode(GU_PSM_8888, 0, 0, 0);
        sceGuTexImage(0, 64, 64, 64, s_light_tex);
        sceGuTexFilter(GU_LINEAR, GU_LINEAR);
        sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGB);
        sceGuEnable(GU_BLEND);
        for(int i = 0; i < S->light_n; i++) {
            const rr_art_light_t * l = &S->light[i];
            /* art's apply_light: mul 0.9 i, scr 0.3 i */
            sceGuBlendFunc(GU_ADD, GU_DST_COLOR, GU_FIX, 0, 0xFFFFFF);
            light_pass(l, 0.6f * l->i);
            sceGuBlendFunc(GU_ADD, GU_FIX, GU_FIX, 0xFFFFFF, 0xFFFFFF);
            light_pass(l, 0.3f * l->i);
        }
        sceGuTexFilter(GU_NEAREST, GU_NEAREST);
    }
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    blend_premultiplied();
    quads(S->text, S->text_n);
    sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
}
