/*
 * PSP / PS Vita (Adrenaline): the picture goes straight into video memory,
 * not through an SDL window, and LVGL draws only the HUD.
 *
 * Measured in PPSSPP (2026-11-14, its model of PSP CPU time):
 * - SDL's PSP renderer: the game drew a frame in ~9 ms, LVGL plus SDL's
 *   texture upload (a generic per-pixel XRGB8888 -> ABGR8888 conversion) and
 *   present took ~54 ms: 15.7 fps.
 * - LVGL straight into VRAM, red and blue swapped on the way: 48 fps, of
 *   which ~4.6 ms was LVGL redrawing every HUD text each frame, because the
 *   game under them changed.
 * So the game's canvas is
 * hidden from LVGL, and LVGL draws the HUD into a transparent ARGB8888 layer
 * of its own, only where something changed. Both become textures in RAM in
 * the GE's byte order (red and blue swapped by the CPU: the canvas whole
 * each frame, the HUD only where LVGL flushed), and the GPU (GE) draws the
 * canvas and blends the HUD over it into the hidden one of two framebuffers.
 * The CPU never writes a framebuffer, which also keeps PPSSPP's picture
 * right (it keeps the GE's framebuffers on the host GPU).
 *
 * VRAM holds just the two framebuffers, 512 x 272 x 4 bytes each. The
 * textures are written through the cache and written back afterwards.
 */
#include "psp_display.h"

#include <pspdisplay.h>
#include <pspge.h>
#include <pspgu.h>
#include <pspkernel.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "prof.h"
#include "psp_3d.h"
#include "psp_art.h"
#include "psp_rob3d.h"
#include "psp_vec.h"
#include "draw.h"

#define FB_STRIDE 512 /* line pitch of framebuffers and texture, in pixels */
#define FB_BYTES (FB_STRIDE * 272 * 4)

/* A GE texture is 2^n high (512 here), but only its first 272 rows are ever
 * sampled, so only those are allocated: 1 MB of a ~13 MB heap saved. */
#define TEX_BYTES FB_BYTES

static uint8_t * s_vram;  /* cached VRAM base */
static uint32_t * s_fb[2];
static uint32_t * s_tex;  /* the game's canvas, ABGR8888 (the GE's 8888) */
static uint32_t * s_hud;  /* the HUD layer, ABGR8888 */
static int s_back;
static int s_w, s_h;
static bool s_hud_dirty;
static uint32_t s_frames; /* frames presented */
static int s_flip_vcount = -1; /* vblank count when the last flip was queued */
/* the art's ground strips need ~50 KB of vertices a frame */
static unsigned int __attribute__((aligned(16))) s_list[65536];

/* 0xAARRGGBB -> 0xAABBGGRR: byte swap (wsbw) gives 0xBBGGRRAA, rotate right
 * by 8 (rotr) 0xAABBGGRR. */
static inline uint32_t swap_rb(uint32_t v)
{
    v = __builtin_bswap32(v);
    return (v >> 8) | (v << 24);
}

static void copy_swapped(uint32_t * dst, const uint32_t * src, int n)
{
    int x = 0;
    for(; x + 4 <= n; x += 4) {
        uint32_t a = swap_rb(src[x]), b = swap_rb(src[x + 1]);
        uint32_t c = swap_rb(src[x + 2]), e = swap_rb(src[x + 3]);
        dst[x] = a;
        dst[x + 1] = b;
        dst[x + 2] = c;
        dst[x + 3] = e;
    }
    for(; x < n; x++) dst[x] = swap_rb(src[x]);
}

/* LVGL's flush: the changed area of the HUD layer into the texture. */
static void flush_cb(lv_display_t * disp, const lv_area_t * area, uint8_t * px_map)
{
    LV_UNUSED(px_map);
    const lv_draw_buf_t * buf = lv_display_get_buf_active(disp);
    int x1 = area->x1 < 0 ? 0 : area->x1, x2 = area->x2 >= s_w ? s_w - 1 : area->x2;
    int y1 = area->y1 < 0 ? 0 : area->y1, y2 = area->y2 >= s_h ? s_h - 1 : area->y2;
    if(x1 <= x2 && y1 <= y2) {
        uint64_t t0 = rr_prof_now();
        for(int y = y1; y <= y2; y++) {
            const uint32_t * s = (const uint32_t *)(buf->data + (size_t)y * buf->header.stride) + x1;
            uint32_t * d = s_hud + (size_t)y * FB_STRIDE + x1;
            copy_swapped(d, s, x2 - x1 + 1);
        }
        sceKernelDcacheWritebackRange(s_hud + (size_t)y1 * FB_STRIDE, (unsigned)(y2 - y1 + 1) * FB_STRIDE * 4u);
        s_hud_dirty = true;
        if(rr_prof_on) rr_prof_add(RR_PROF_P_WAIT, rr_prof_now() - t0);
    }
    lv_display_flush_ready(disp);
}

lv_display_t * psp_display_create(int w, int h)
{
    s_w = w;
    s_h = h;
    s_vram = (uint8_t *)sceGeEdramGetAddr();
    s_fb[0] = (uint32_t *)s_vram;
    s_fb[1] = (uint32_t *)(s_vram + FB_BYTES);
    s_tex = aligned_alloc(64, TEX_BYTES);
    s_hud = aligned_alloc(64, TEX_BYTES);
    for(int i = 0; i < FB_STRIDE * 272 * 2; i++) s_fb[0][i] = 0xFF000000u;
    memset(s_tex, 0, TEX_BYTES);
    memset(s_hud, 0, TEX_BYTES);
    sceKernelDcacheWritebackAll();

    sceGuInit();
    sceGuStart(GU_DIRECT, s_list);
    sceGuDrawBuffer(GU_PSM_8888, (void *)0, FB_STRIDE);
    sceGuDispBuffer(480, 272, (void *)(uintptr_t)FB_BYTES, FB_STRIDE);
    sceGuOffset(2048 - 240, 2048 - 136);
    sceGuViewport(2048, 2048, 480, 272);
    sceGuScissor(0, 0, 480, 272);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDepthMask(GU_TRUE);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    sceGuTexMode(GU_PSM_8888, 0, 0, 0);
    sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
    sceGuTexFilter(GU_NEAREST, GU_NEAREST);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);
    sceDisplaySetFrameBuf(s_fb[0], FB_STRIDE, PSP_DISPLAY_PIXEL_FORMAT_8888, PSP_DISPLAY_SETBUF_NEXTFRAME);
    s_back = 1;
    psp_rob3d_init(s_vram, 2 * FB_BYTES); /* VRAM after the two framebuffers */
    psp_art_init();
    /* the 3D view's depth buffer after Rob's target (64 + 32 KB) */
    psp3d_init(s_vram, 2 * FB_BYTES + 0x18000);

    /* The HUD layer: transparent where there is no HUD. */
    lv_display_t * disp = lv_display_create(w, h);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_ARGB8888);
    uint32_t size = (uint32_t)w * (uint32_t)h * 4u;
    void * buf = aligned_alloc(64, size);
    memset(buf, 0, size);
    lv_display_set_buffers(disp, buf, NULL, size, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(disp, flush_cb);
    return disp;
}

bool psp_display_hud_dirty(void)
{
    return s_hud_dirty;
}

typedef struct {
    unsigned short u, v;
    short x, y, z;
} vertex_t;

static void draw_texture(const uint32_t * tex)
{
    sceGuTexImage(0, 512, 512, FB_STRIDE, tex);
    /* in strips 64 texels wide: the texture cache likes them */
    for(int x = 0; x < s_w; x += 64) {
        int x2 = x + 64 > s_w ? s_w : x + 64;
        vertex_t * v = sceGuGetMemory(2 * sizeof(vertex_t));
        v[0] = (vertex_t){ (unsigned short)x, 0, (short)x, 0, 0 };
        v[1] = (vertex_t){ (unsigned short)x2, (unsigned short)s_h, (short)x2, (short)s_h, 0 };
        sceGuDrawArray(GU_SPRITES, GU_TEXTURE_16BIT | GU_VERTEX_16BIT | GU_TRANSFORM_2D, 2, NULL, v);
    }
}

void psp_present(const lv_draw_buf_t * frame)
{
    uint64_t t0 = rr_prof_now();
    bool art = rr_art_gpu_frame();
    bool vec = rr_draw_vec_frame(); /* the original's sky and mountain by the GE */
    bool d3 = psp3d_frame(); /* the 3D view: no canvas */
    if(!d3)
    for(int y = 0; y < s_h; y++)
        copy_swapped(s_tex + (size_t)y * FB_STRIDE, (const uint32_t *)(frame->data + (size_t)y * frame->header.stride), s_w);
    /* the canvas texture, and whatever the art wrote (pictures converted at
     * load, text): the data cache is only 16 KB, so all of it */
    sceKernelDcacheWritebackAll();
    if(rr_prof_on) rr_prof_add(RR_PROF_P_COPY, rr_prof_now() - t0);

    /* the back buffer may still be on screen until the flip queued last
     * time has latched, at the next vertical blank */
    t0 = rr_prof_now();
    if(s_flip_vcount >= 0 && (int)sceDisplayGetVcount() == s_flip_vcount) sceDisplayWaitVblankStart();
    if(rr_prof_on) rr_prof_add(RR_PROF_P_PAN, rr_prof_now() - t0);

    t0 = rr_prof_now();
    uint32_t * dst = s_fb[s_back];
    sceGuStart(GU_DIRECT, s_list);
    sceGuDrawBufferList(GU_PSM_8888, (void *)((uint8_t *)dst - s_vram), FB_STRIDE);
    sceGuTexFlush();
    sceGuDisable(GU_BLEND);
    const rr_art_scene_t * scene = rr_art_scene();
    if(d3) {
        psp3d_draw((uint32_t)((uint8_t *)dst - s_vram), FB_STRIDE, s_w, s_h);
        art = false;
    }
    else if(art) {
        /* the GE draws the art; the canvas holds only what the CPU drew,
         * GFX_KEY elsewhere (red and blue alike, so the swap keeps it) */
        psp_art_draw_back(scene);
        sceGuEnable(GU_COLOR_TEST);
        sceGuColorFunc(GU_NOTEQUAL, GFX_KEY & 0xFFFFFF, 0xFFFFFF);
        draw_texture(s_tex);
        sceGuDisable(GU_COLOR_TEST);
        psp_art_draw_figures(scene);
        sceGuDisable(GU_BLEND);
    }
    else if(vec) {
        psp_vec_draw(rr_draw_vec());
        sceGuEnable(GU_COLOR_TEST);
        sceGuColorFunc(GU_NOTEQUAL, GFX_KEY & 0xFFFFFF, 0xFFFFFF);
        draw_texture(s_tex);
        sceGuDisable(GU_COLOR_TEST);
        sceGuDisable(GU_BLEND);
    }
    else draw_texture(s_tex);
    if(!d3) psp_rob3d_draw((uint32_t)((uint8_t *)dst - s_vram), FB_STRIDE, s_w, s_h); /* the rendered look's Rob */
    if(art || (vec && !d3)) psp_art_draw_front(scene); /* (the original: its text) */
    sceGuEnable(GU_BLEND);
    draw_texture(s_hud);
    sceGuFinish();
    sceGuSync(0, 0);
    s_hud_dirty = false;
    if(rr_prof_on) rr_prof_add(RR_PROF_P_HUD, rr_prof_now() - t0);

    sceDisplaySetFrameBuf(dst, FB_STRIDE, PSP_DISPLAY_PIXEL_FORMAT_8888, PSP_DISPLAY_SETBUF_NEXTFRAME);
    s_flip_vcount = (int)sceDisplayGetVcount();
    s_back ^= 1;
    s_frames++;
}

uint32_t psp_display_frames(void)
{
    return s_frames;
}

void psp_wait_vblank(void)
{
    sceDisplayWaitVblankStart();
}

void psp_display_save_ppm(const char * path)
{
    /* the frame on screen (the one presented last, ABGR8888), fetched by the
     * GE: a CPU read of VRAM would miss what the GE drew under PPSSPP */
    uint32_t * fb = aligned_alloc(64, FB_BYTES);
    if(fb == NULL) return;
    sceKernelDcacheWritebackInvalidateRange(fb, FB_BYTES);
    sceGuStart(GU_DIRECT, s_list);
    sceGuCopyImage(GU_PSM_8888, 0, 0, s_w, s_h, FB_STRIDE, s_fb[s_back ^ 1], 0, 0, FB_STRIDE, fb);
    sceGuFinish();
    sceGuSync(0, 0);
    sceKernelDcacheInvalidateRange(fb, FB_BYTES);
    FILE * f = fopen(path, "wb");
    if(f == NULL) {
        free(fb);
        return;
    }
    fprintf(f, "P6\n%d %d\n255\n", s_w, s_h);
    for(int y = 0; y < s_h; y++)
        for(int x = 0; x < s_w; x++) {
            uint32_t v = fb[(size_t)y * FB_STRIDE + x];
            unsigned char px[3] = { (unsigned char)v, (unsigned char)(v >> 8), (unsigned char)(v >> 16) };
            fwrite(px, 1, 3, f);
        }
    fclose(f);
    free(fb);
}

void psp_display_quit(void)
{
    sceGuSync(0, 0); /* the last display list done */
    sceGuDisplay(GU_FALSE);
    sceGuTerm();
}
