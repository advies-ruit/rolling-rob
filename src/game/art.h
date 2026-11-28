#ifndef ROLLING_ROB_ART_H
#define ROLLING_ROB_ART_H

#include <stdbool.h>
#include "draw.h"
#include "entities.h"
#include "gfx.h"

/*
 * Painted art (prepared separately, in art/):
 * a background picture per level instead of drawSky, a textured ground with
 * a coloured lip instead of drawMountain, painted trees along the ground, and
 * sprites for Rob, the monsters, the mines, the saucers and Julian. The
 * game itself is untouched; everything else (beam, fireballs, flags, text,
 * particles, buttons) stays the original drawing.
 *
 * The files are looked for in $ROLLING_ROB_ART, else ./art. The painted
 * look is the default; ROLLING_ROB_ART=0 or a missing file gives the
 * original look; the A key switches at run time and a choice is kept with
 * the best times (game.c).
 * Everything is scaled once, when a level is first drawn at a view scale, so
 * a frame only copies and blends pixels.
 */

/* Single-threaded, once per frame before the frame is drawn: loads and
 * scales what the level needs and works out the ground edge. Returns whether
 * this frame is drawn with the art. */
bool rr_art_prepare(const rr_view_t * v, float view_scale, int w, int h);
/* The player's choice, kept in the save file. On draws the art only when
 * its files are there. */
void rr_art_set_enabled(bool on);
bool rr_art_enabled(void);
/* The rendered set (art-3d next to art, made separately) instead of
 * the painted one; what it lacks still comes from the painted set. Whether
 * it is there at all (its rob-3d.png). */
void rr_art_set_rendered(bool on);
bool rr_art_rendered(void);
bool rr_art_rendered_available(void);
/* The picture set a level (0-based) is drawn with in the current choice:
 * its own, or its fallback when its own is missing or broken; -1 for the
 * original look (chosen, or no set left). A set not tried yet counts as
 * there when its files are; nothing is loaded. For the level picker. */
int rr_art_set_for_level(int level);
/* Whether the last prepared frame was drawn with the art (the choice, and
 * the files are there). */
bool rr_art_drawn(void);
/* For a 16 bpp screen: keep the background and ground as dithered RGB565,
 * half the bytes to read per frame. Before the first frame. */
void rr_art_set_rgb565(bool on);
/* The background picture lives on a hardware layer under a colour-keyed
 * screen: its pixels are drawn as
 * GFX_KEY and blends read the picture through gfx_backdrop (gfx.h). Needs
 * the RGB565 copies. */
void rr_art_set_backdrop(bool on);
/* After rr_art_prepare, for the platform that shows the picture: the picture
 * (opaque 0xFFRRGGBB, w x h) and where its top left sits on the screen; gen
 * changes whenever another picture is loaded. False when this frame has no
 * backdrop (original look, menus, backdrop off). */
bool rr_art_backdrop(const uint32_t ** px, int * w, int * h, int * x, int * y, unsigned * gen);

/* Loads one picture from the art directory (PNG or baseline JPEG) as
 * premultiplied 0xAARRGGBB, w x h, malloc'ed; free() it. For the demos. */
bool rr_art_load_file(const char * name, uint32_t ** px, int * w, int * h);

/* The rest may run on several contexts at once (rows interleaved). */
void rr_art_background(gfx_ctx_t * g, const rr_view_t * v); /* picture and trees */
void rr_art_ground(gfx_ctx_t * g, const rr_view_t * v);
void rr_art_monster(gfx_ctx_t * g, const rr_view_t * v, const rr_obstacle_t * obs);
void rr_art_mine(gfx_ctx_t * g, const rr_view_t * v, const rr_mine_t * m);
void rr_art_saucer(gfx_ctx_t * g, const rr_view_t * v, const rr_saucer_t * s);
void rr_art_julian(gfx_ctx_t * g, const rr_view_t * v, const rr_julian_t * j);
void rr_art_rob(gfx_ctx_t * g, const rr_view_t * v);

/* A platform with a 3D chip (the PSP's GE) draws the rendered look's Rob
 * itself: given a drawer, rr_art_rob calls it instead of blitting the
 * rendered sheet, which is then never loaded. Centre in canvas pixels, the
 * ball's radius in pixels, the rotation as the game's (radians, clockwise). */
typedef void (*rr_art_rob_drawer_t)(float x, float y, float radius, float rotation);
void rr_art_set_rob_drawer(rr_art_rob_drawer_t fn);

/*
 * The GPU path (the PSP's GE). With rr_art_set_gpu(true), before the first
 * frame, the art is not rasterized: rr_art_prepare() and the rr_art_*
 * drawers describe the frame in a scene, and the platform's GPU draws it:
 *
 *   background picture, trees, ground, decorations,
 *   then the canvas (what the CPU still draws: beam, flags, glows,
 *     particles...; GFX_KEY where nothing is drawn, so the GPU skips it),
 *   then the figures (monsters, mines, saucers, Julian, the painted Rob),
 *   the rendered Rob (its drawer), the lights, the game's text.
 *
 * The canvas holds GFX_KEY wherever the GPU's picture shows; a blend onto
 * it reads the picture through gfx_backdrop.fn. Pictures are converted once
 * at load to the GE's byte order (0xAABBGGRR, premultiplied; BGR565 for the
 * background and ground). Figures sit over the canvas, so a canvas item
 * that overlaps one (an explosion over a monster) is drawn under it.
 */
typedef struct {
    const uint32_t * px; /* premultiplied 0xAABBGGRR */
    int w, h, stride;    /* stride in pixels, a multiple of 4 */
    int x, y;            /* top left on the screen */
} rr_art_quad_t;

typedef struct {
    float x, y, r;    /* screen pixels */
    float cr, cg, cb; /* the light's colour, 0..1 */
    float i;          /* strength */
} rr_art_light_t;

#define RR_ART_QUADS 64
#define RR_ART_FIGS 160
#define RR_ART_LIGHTS 24

typedef struct {
    int w, h;
    /* the background picture, BGR565 (red in the low bits) */
    const uint16_t * bg;
    int bg_w, bg_h, bg_stride, bg_x, bg_y;
    /* The ground: tile x tile BGR565 texels, repeating both ways (mirrored
     * repeats already baked in); texel (u0 + x, v0 + y) at screen (x, y),
     * modulo the tile. */
    const uint16_t * tex;
    int tile, u0, v0;
    /* The surface per screen column in pixels * 256 (INT32_MAX: none);
     * the ground is everything below it. */
    const int32_t * edge;
    /* Below the surface: first `lip` (pixels * 256) the lip colour, then up
     * to `band` the texture at half brightness, then the texture. */
    int32_t lip, band;
    /* The lip colour per texel, by its green (6 bits) as 0xAABBGGRR; NULL:
     * the lip is the half-bright texture too (the rendered look). */
    const uint32_t * lip_clut;
    rr_art_quad_t back[RR_ART_QUADS]; /* trees */
    int back_n;
    rr_art_quad_t deco[RR_ART_QUADS];
    int deco_n;
    rr_art_quad_t fig[RR_ART_FIGS];
    int fig_n;
    rr_art_light_t light[RR_ART_LIGHTS];
    int light_n;
    rr_art_quad_t text[24];
    int text_n;
} rr_art_scene_t;

void rr_art_set_gpu(bool on);

/* Before the program ends: waits for a preload still running (the PSP). */
void rr_art_quit(void);
bool rr_art_gpu(void);       /* the GPU path is on (set at start) */
bool rr_art_gpu_frame(void); /* ... and the last prepared frame uses it */
/* The scene of the last prepared frame (valid while rr_art_gpu_frame()). */
const rr_art_scene_t * rr_art_scene(void);
/* For draw.c and game.c, while drawing a GPU frame. */
void rr_art_add_light(float x, float y, float r, float cr, float cg, float cb, float i);
void rr_art_add_text(const uint32_t * px, int w, int h, int stride, int x, int y);
/* Converts a premultiplied 0xAARRGGBB picture (stride w) to the GE's
 * layout: 0xAABBGGRR rows `*stride` (a multiple of 4) apart; malloc'ed. */
uint32_t * rr_art_to_gpu(const uint32_t * px, int w, int h, int * stride);

#endif /* ROLLING_ROB_ART_H */
