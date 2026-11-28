/*
 * The 3D prototype: see psp_3d.h. The models and textures are in
 * psp_3d_models.c; this file holds the scene: the themes, the level's
 * terrain and scenery, the camera, the lights, the particles and effects,
 * and the drawing.
 *
 * Everything follows fable-test/src/render3d.js (the three.js version):
 * the same terrain grid (rows ZR, the play strip at z +-75, the cut face in
 * front), the same camera (FOV 40, following Rob with the same lead and
 * easing, shaking on hard landings), the same models, the same prop scatter
 * per theme (mulberry32 seeded like there), the same fog, the same weather
 * and effects. three.js lights in linear space and writes sRGB; the GE
 * lights the sRGB colours directly, so the lights are worked out per theme
 * so that albedo x (ambient + light x cos) comes close to three's
 * albedo x (hemisphere + sun x cos) ^ (1 / 2.2) (see lights()).
 *
 * Particles (three's Points) are projected on the CPU and drawn as sprites
 * in through mode, with their depth, so the scene hides them. Shadows are
 * contact shadows (three's blob, which Fable uses without shadow maps)
 * under Rob and the figures; props cast none.
 *
 * Coordinates as there: x = game x, y = -game y (up), z towards the camera;
 * the game's plane is z = 0.
 */
#include "psp_3d.h"

#include <malloc.h>
#include <pspge.h>
#include <pspgu.h>
#include <pspkernel.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "draw.h"
#include "entities.h"
#include "game.h"
#include "level.h"
#include "prof.h"
#include "psp_3d_int.h"

/* ---------------- themes (render3d.js TH) ---------------- */

enum { Z_BACK, Z_NEAR, Z_FRONT, Z_SKY, Z_FAR };
typedef struct {
    int kind;
    uint32_t arg[3];
    float density;
    int zone;
    float smin, smax;
    int ntint;
    uint32_t tint[6];
} spec_t;
typedef struct {
    float n, vel[3], sway, size;
    uint32_t a, b;
    float tw;
    bool add, sq;
    float op;
    bool hue;
} part_t;
typedef struct {
    uint32_t kerb;
    float kerb_op;
    uint32_t side0, side1, far, sea;
    float sea_glow;
    uint32_t sun_c;
    float sun_i;
    uint32_t hemi_sky, hemi_ground;
    float hemi_i, fog0, fog1;
    int tex;
    uint32_t emis; /* 0 = none */
    float emis_i;
    uint32_t dust, peak; /* peak: 0 = no snow caps */
    bool stars, celestial, no_sea, sea_grid, rainbow;
    part_t part;
    int nprops;
    spec_t props[7];
} theme_t;

#define T1(a) 1, { a }
#define T2(a, b) 2, { a, b }
static const theme_t TH[10] = {
    /* forest */
    { 0x000000, 0.4f, 0x5aa845, 0x3f8a3a, 0x6f9a6a, 0x3f8fb5, 0, 0xfff2cc, 2.8f, 0xd8efff, 0x4a6b3a, 1.6f, 1, 1, TEX_GRASS, 0, 0, 0xb9a37e, 0,
      false, false, false, false, false,
      { 1, { 10, -14, 0 }, 45, 7, 0xfff6a0, 0xc8ff9a, 0.5f, false, false, 0.8f, false },
      7,
      { { P_PINE, { 0 }, 34, Z_BACK, 0.8f, 1.6f },
        { P_PINE, { 0 }, 5, Z_NEAR, 0.5f, 0.8f },
        { P_BUSH, { 0 }, 16, Z_BACK, 0.6f, 1.4f },
        { P_ROCK, { 0 }, 8, Z_BACK, 0.6f, 1.6f },
        { P_BUSH, { 0 }, 7, Z_FRONT, 0.4f, 0.7f },
        { P_ROCK, { ARG(0x7d7566) }, 5, Z_FRONT, 0.4f, 0.8f },
        { P_CLOUD, { 0 }, 3.5f, Z_SKY, 1.2f, 2.6f } } },
    /* desert */
    { 0x000000, 0.4f, 0xe0a860, 0xc98a4a, 0xd99a5a, 0xe6bb74, 0, 0xfff0c0, 3.1f, 0xffe2b0, 0xa8642a, 1.5f, 1, 1, TEX_SAND, 0, 0, 0xe2b56e, 0,
      false, false, false, false, false,
      { 0.8f, { 240, -12, 30 }, 20, 6, 0xe8c890, 0xfff0c8, 0.2f, false, false, 0.5f, false },
      7,
      { { P_CACTUS, { 0 }, 9, Z_BACK, 0.7f, 1.5f },
        { P_MESA, { 0 }, 3, Z_BACK, 1, 2.6f },
        { P_ROCK, { ARG(0xb0703a) }, 12, Z_BACK, 0.6f, 1.8f },
        { P_BUSH, { ARG(0x9a8a4a), ARG(0xb09a55) }, 6, Z_BACK, 0.4f, 0.8f },
        { P_ROCK, { ARG(0xb0703a) }, 6, Z_FRONT, 0.4f, 0.8f },
        { P_CLOUD, { 0 }, 1.6f, Z_SKY, 1.2f, 2.2f },
        { P_PEAK, { ARG(0xb56a30) }, 0.9f, Z_FAR, 0.8f, 1.5f } } },
    /* snow */
    { 0x4a78b0, 0.75f, 0xf4f8ff, 0xd5e4f2, 0xe6eef8, 0xbfe3f2, 0, 0xffffff, 2.6f, 0xe8f4ff, 0x9ab0c8, 1.9f, 0.9f, 0.85f, TEX_SNOW, 0, 0, 0xffffff,
      0xffffff, false, false, false, false, false,
      { 1, { -34, -95, 12 }, 36, 8, 0xffffff, 0xe8f4ff, 0.1f, false, false, 0.9f, false },
      5,
      { { P_PINE, { 1 }, 24, Z_BACK, 0.8f, 1.5f },
        { P_ROCK, { ARG(0xc8d4e0) }, 9, Z_BACK, 0.7f, 1.9f },
        { P_CRYSTAL, { 0 }, 5, Z_BACK, 0.5f, 1.1f, T2(0xbfe8ff, 0xe8f8ff) },
        { P_ROCK, { ARG(0xe0eaf4) }, 6, Z_FRONT, 0.4f, 0.8f },
        { P_PEAK, { ARG(0x8fa6bf), ARG(0xffffff) }, 1, Z_FAR, 0.9f, 1.6f } } },
    /* volcano */
    { 0xffb040, 0.95f, 0x3a2a22, 0x55281a, 0x4a2418, 0xff5a00, 1, 0xffb080, 2.3f, 0xff9a70, 0xff3a00, 1.5f, 0.9f, 0.8f, TEX_CRACKS, 0xff4a00, 0.6f,
      0x5a4038, 0, false, false, false, false, false,
      { 0.9f, { 22, 70, 0 }, 32, 7, 0xff6a00, 0xffd040, 0.7f, true, false, 0.95f, false },
      6,
      { { P_DEADTREE, { 0 }, 11, Z_BACK, 0.7f, 1.4f },
        { P_SPIRE, { ARG(0x2a1c18), ARG(0xff6a00) }, 9, Z_BACK, 0.6f, 1.8f },
        { P_ROCK, { ARG(0x2e221e) }, 12, Z_BACK, 0.7f, 2 },
        { P_FLAME, { 0 }, 4, Z_BACK, 0.6f, 1.2f },
        { P_ROCK, { ARG(0x2e221e) }, 6, Z_FRONT, 0.4f, 0.8f },
        { P_PEAK, { ARG(0x2b1d18), 0, ARG(0xff5a00) }, 1.1f, Z_FAR, 0.8f, 1.6f } } },
    /* jungle */
    { 0xe8ffb0, 0.55f, 0x2f7a2c, 0x1f5a22, 0x3f8a4a, 0x2e6b5a, 0, 0xf0ffd0, 2.4f, 0xc8ffc0, 0x2a4a22, 1.6f, 0.85f, 0.8f, TEX_GRASS, 0, 0, 0x6a5a3a, 0,
      false, false, false, false, false,
      { 0.9f, { 6, -20, 0 }, 55, 8, 0xe8ff60, 0x70d060, 0.7f, false, false, 0.85f, false },
      6,
      { { P_JUNGLETREE, { 0 }, 26, Z_BACK, 0.7f, 1.5f },
        { P_FERN, { 0 }, 22, Z_BACK, 0.8f, 1.8f },
        { P_BUSH, { ARG(0x236b2a), ARG(0x2f8036) }, 12, Z_BACK, 0.7f, 1.5f },
        { P_FERN, { 0 }, 9, Z_FRONT, 0.5f, 0.9f },
        { P_ROCK, { ARG(0x5a6a52) }, 5, Z_BACK, 0.7f, 1.6f },
        { P_CLOUD, { ARG(0xe8ffe8) }, 1.6f, Z_SKY, 1.2f, 2.4f } } },
    /* space */
    { 0xc8d8ff, 0.7f, 0x5a5a66, 0x3e3e4a, 0x33334a, 0x05051a, 0, 0xfff8e0, 3.0f, 0x8090ff, 0x20203a, 1.0f, 1.3f, 1.5f, TEX_CRATERS, 0, 0, 0x9a9aa6, 0,
      true, true, true, false, false,
      { 0.7f, { -7, 2, 0 }, 6, 6, 0xffffff, 0xa0c8ff, 0.9f, true, false, 0.9f, false },
      5,
      { { P_MOONROCK, { 0 }, 9, Z_BACK, 0.6f, 2 },
        { P_BEACON, { 0 }, 2.5f, Z_BACK, 0.8f, 1.6f },
        { P_ROCK, { ARG(0x70707a) }, 9, Z_BACK, 0.5f, 1.6f },
        { P_ROCK, { ARG(0x70707a) }, 5, Z_FRONT, 0.4f, 0.8f },
        { P_ASTEROID, { 0 }, 4.5f, Z_SKY, 0.5f, 2.2f } } },
    /* candy */
    { 0xffffff, 0.8f, 0xf7a8d8, 0xffd1ec, 0xf9b8dc, 0xff8ccf, 0.25f, 0xfff0f8, 2.5f, 0xffe8f4, 0xe88ac0, 1.8f, 1, 1, TEX_STRIPES, 0, 0, 0xffd1ec, 0,
      false, false, false, false, false,
      { 0.7f, { 12, -32, 0 }, 30, 11, 0xff60c0, 0x60e0ff, 0.2f, false, true, 0.9f, true },
      5,
      { { P_LOLLIPOP, { 0 }, 9, Z_BACK, 0.7f, 1.6f, 4, { 0xff80c0, 0x80e0ff, 0xfff080, 0xb0ff90 } },
        { P_CANDYCANE, { 0 }, 8, Z_BACK, 0.8f, 1.7f },
        { P_GUMDROP, { 0 }, 14, Z_BACK, 0.5f, 1.6f, 5, { 0xff5080, 0x50d0ff, 0xffe040, 0x70e070, 0xc070ff } },
        { P_GUMDROP, { 0 }, 6, Z_FRONT, 0.3f, 0.6f, 3, { 0xff5080, 0x50d0ff, 0xffe040 } },
        { P_CLOUD, { ARG(0xffd8f0) }, 2, Z_SKY, 1.2f, 2.4f } } },
    /* cyber */
    { 0xff30d0, 1, 0x1c1c3c, 0x14142c, 0x181840, 0x06061c, 0, 0xa0b0ff, 1.7f, 0x5060ff, 0x201040, 1.5f, 1.1f, 1.2f, TEX_GRID, 0x00e8ff, 0.9f,
      0x00c8ff, 0, true, false, false, true, false,
      { 0.8f, { 0, -430, 0 }, 0, 7, 0x00ffff, 0xff40ff, 0.3f, true, true, 0.8f, false },
      4,
      { { P_TOWER, { 0 }, 8, Z_BACK, 0.7f, 2.2f },
        { P_PYRAMID, { 0 }, 6, Z_BACK, 0.6f, 1.6f },
        { P_BEACON, { 0 }, 4, Z_BACK, 0.6f, 1.2f },
        { P_PYRAMID, { 0 }, 3, Z_FRONT, 0.25f, 0.4f } } },
    /* hell */
    { 0xff6a20, 0.95f, 0x2c0606, 0x4e0a0a, 0x3a0505, 0xd02000, 1, 0xff7050, 2.0f, 0xff5040, 0xff2000, 1.5f, 0.85f, 0.8f, TEX_CRACKS, 0xff2a00, 0.55f,
      0x4a1010, 0, false, false, false, false, false,
      { 1, { 10, 95, 0 }, 42, 8, 0xff2a00, 0xff9a20, 0.6f, true, false, 0.95f, false },
      6,
      { { P_BONES, { 0 }, 11, Z_BACK, 0.7f, 1.7f },
        { P_SPIRE, { ARG(0x1e0606), ARG(0xff2a00) }, 12, Z_BACK, 0.7f, 2.2f },
        { P_FLAME, { 0 }, 8, Z_BACK, 0.7f, 1.6f },
        { P_DEADTREE, { ARG(0x120404) }, 6, Z_BACK, 0.7f, 1.3f },
        { P_BONES, { 0 }, 4, Z_FRONT, 0.25f, 0.4f },
        { P_PEAK, { ARG(0x240606), 0, ARG(0xff3000) }, 1, Z_FAR, 0.8f, 1.5f } } },
    /* rainbow */
    { 0xffffff, 0.8f, 0xff9ad8, 0xffd0f0, 0xd890ff, 0xfff0fa, 0.35f, 0xfff6d0, 2.6f, 0xf0d0ff, 0xff90d0, 1.8f, 1, 1, TEX_SPARKLE, 0xffffff, 0.9f,
      0xffe0f4, 0, false, false, false, false, true,
      { 0.9f, { 0, 16, 0 }, 30, 9, 0xff60c0, 0xffe060, 0.9f, true, false, 0.9f, true },
      5,
      { { P_CRYSTAL, { 0 }, 14, Z_BACK, 0.6f, 1.8f, 6, { 0xff6090, 0xffa040, 0xfff060, 0x60e080, 0x60b0ff, 0xc080ff } },
        { P_ARCH, { 0 }, 1.1f, Z_BACK, 0.8f, 1.6f },
        { P_CLOUD, { ARG(0xffffff) }, 3.5f, Z_SKY, 1.2f, 2.6f },
        { P_CRYSTAL, { 0 }, 5, Z_FRONT, 0.25f, 0.45f, 3, { 0xff6090, 0x60b0ff, 0xfff060 } },
        { P_CLOUD, { ARG(0xffe8fa) }, 5, Z_BACK, 0.5f, 1 } } },
};

/* ---------------- colour helpers ---------------- */

static float s_l2s_lut[1025];
static void lut_init(void)
{
    for(int i = 0; i <= 1024; i++) s_l2s_lut[i] = l2s((float)i / 1024);
}
static inline float L2S(float v) { return s_l2s_lut[(int)(clampf(v, 0, 1) * 1024 + 0.5f)]; }
/* ABGR without alpha: linear floats, sRGB floats, sRGB hex */
static inline uint32_t lc(float r, float g, float b) { return to_u8(L2S(b)) << 16 | to_u8(L2S(g)) << 8 | to_u8(L2S(r)); }
static inline uint32_t sc(float r, float g, float b) { return to_u8(b) << 16 | to_u8(g) << 8 | to_u8(r); }
static inline uint32_t hx(uint32_t hex) { return ge_hex(hex) & 0xFFFFFF; }
/* an ABGR colour times sRGB factors */
static uint32_t mulc(uint32_t c, rgb t)
{
    return (c & 0xFF000000u) | to_u8((float)(c >> 16 & 255) / 255 * t.b) << 16 | to_u8((float)(c >> 8 & 255) / 255 * t.g) << 8 |
           to_u8((float)(c & 255) / 255 * t.r);
}
static rgb hex_rgb(uint32_t hex) { return (rgb){ (float)(hex >> 16 & 255) / 255, (float)(hex >> 8 & 255) / 255, (float)(hex & 255) / 255 }; }

/* ---------------- the level: terrain and props ---------------- */

#define NR 12
static const float ZR[NR] = { 235, 145, 75, -75, -150, -260, -420, -640, -920, -1280, -1720, -2250 };
#define BOT -1600.0f

static int s_level = -1;
static const rr_terrain_t * s_terrain_ptr;
static float s_terrain_sig;

typedef struct {
    ScePspFMatrix4 m;
    float x, z, size;
    signed char spec, tint;
    bool far;
} inst_t;

/* Everything one level's scene is made of. s_L is the level drawn; the next
 * one can be built into another while this one is on screen (see pre_*). */
typedef struct {
    const theme_t * th;
    int nc;
    float * cx, * H; /* columns, heights (three y) per row */
    tmesh_t rows[NR - 1]; /* one strip per row band (not the play strip's, row 2) */
    tmesh_t road, face, sea;
    mesh_t kerb[2];
    float finish;
    fig_t pfig[7], monster;
    uint32_t * tex_base, * tex_glow, * tex_face, * tex_sea; /* tex_glow / tex_sea only if the theme has them */
    inst_t * inst;
    int ninst, spec_count[7];
    size_t bytes; /* terrain + props, for the log */
    float ms;     /* build time */
} lvl_t;
static lvl_t s_L = { .th = &TH[3] };

/* The drawing code names the drawn level's parts as before; inside the
 * builder below LV is the level being built. */
#define LV s_L
#define s_th (LV.th)
#define s_nc (LV.nc)
#define s_cx (LV.cx)
#define s_H (LV.H)
#define s_rows (LV.rows)
#define s_road (LV.road)
#define s_face (LV.face)
#define s_sea (LV.sea)
#define s_kerb (LV.kerb)
#define s_finish (LV.finish)
#define s_pfig (LV.pfig)
#define s_monster (LV.monster)
#define s_tex_base (LV.tex_base)
#define s_tex_glow (LV.tex_glow)
#define s_tex_face (LV.tex_face)
#define s_tex_seagrid (LV.tex_sea)
#define s_inst (LV.inst)
#define s_ninst (LV.ninst)
#define s_spec_count (LV.spec_count)
#define s_level_bytes (LV.bytes)
#define s_build_ms (LV.ms)

#undef LV
#define LV (*D)

static float height_at(const lvl_t * D, float x, float z)
{
    int lo = 0, hi = s_nc - 1, j = 0;
    while(hi - lo > 1) {
        int mid = (lo + hi) >> 1;
        if(s_cx[mid] <= x) lo = mid;
        else hi = mid;
    }
    float w = s_cx[hi] - s_cx[lo], fx = w > 1e-6f ? clampf((x - s_cx[lo]) / w, 0, 1) : 0;
    while(j < NR - 2 && z < ZR[j + 1]) j++;
    float fz = clampf((ZR[j] - z) / (ZR[j] - ZR[j + 1]), 0, 1);
    const float * H = s_H;
    float a = H[j * s_nc + lo], b = H[j * s_nc + hi], c = H[(j + 1) * s_nc + lo], d = H[(j + 1) * s_nc + hi];
    return (a + (b - a) * fx) * (1 - fz) + (c + (d - c) * fx) * fz;
}

static void lvl_free(lvl_t * D)
{
    for(int j = 0; j < NR - 1; j++) tmesh_free(&s_rows[j]);
    tmesh_free(&s_face);
    tmesh_free(&s_road);
    tmesh_free(&s_sea);
    mesh_free(&s_kerb[0]);
    mesh_free(&s_kerb[1]);
    /* the level's figures were never counted with the models (see build_level) */
    size_t keep = s_mesh_bytes;
    for(int i = 0; i < 7; i++) fig_free(&s_pfig[i]);
    fig_free(&s_monster);
    s_mesh_bytes = keep;
    free(s_cx);
    free(s_H);
    free(s_inst);
    free(s_tex_base);
    free(s_tex_glow);
    free(s_tex_face);
    free(s_tex_seagrid);
    const theme_t * th = s_th;
    *D = (lvl_t){ .th = th };
}

/* the strip normals, per closing vertex (the GE's provoking vertex, GU_FLAT) */
static void strip_normals(tmesh_t * m)
{
    for(int vi = 2; vi < m->n; vi++) {
        v3 a = V(m->v[vi - 2].x, m->v[vi - 2].y, m->v[vi - 2].z);
        v3 b = V(m->v[vi - 1].x, m->v[vi - 1].y, m->v[vi - 1].z);
        v3 p = V(m->v[vi].x, m->v[vi].y, m->v[vi].z);
        v3 nn = norm(cross(sub(b, a), sub(p, a)));
        if(nn.y < 0) nn = mul(nn, -1);
        m->v[vi].nx = nn.x, m->v[vi].ny = nn.y, m->v[vi].nz = nn.z;
    }
}

/* Builds `level` on terrain T into D, which must be empty (lvl_free). Only
 * the builders' own state is shared (the rng s_mb, s_mesh_bytes, the
 * triangle scratch), none of which drawing uses, so this may run on another
 * thread while D's twin is drawn. False if memory ran out (D: lvl_free it). */
static bool build_level(lvl_t * D, int level, const rr_terrain_t * T)
{
    uint64_t t0 = rr_prof_now();
    size_t keep = s_mesh_bytes; /* the models' alone */
    const rr_level_config_t * cfg = &rr_levels[level];
    s_th = &TH[cfg->theme < 10 ? cfg->theme : 0];
    const theme_t * th = s_th;
    int seed = 500 + level * 31;
    s_finish = T->finish_line;

    /* textures: the ground's (with the emissive map if any), the cut face */
    s_tex_base = memalign(16, TEX * TEX * 4);
    s_tex_face = memalign(16, FACE_W * FACE_H * 4);
    if(th->emis) s_tex_glow = memalign(16, TEX * TEX * 4);
    if(th->sea_grid) s_tex_seagrid = memalign(16, 64 * 64 * 4);
    if(!s_tex_base || !s_tex_face || (th->emis && !s_tex_glow) || (th->sea_grid && !s_tex_seagrid)) return false;
    build_ground_textures(s_tex_base, s_tex_glow, th->tex, th->emis != 0, scalec(lin(th->emis), th->emis_i));
    build_face_texture(s_tex_face, cfg->ground_color);
    s_mb = 1000u + (uint32_t)level * 97u; /* the level's rng, as there */

    /* buildTerrain */
    int n = T->count - 2, nc = n + 4;
    s_nc = nc;
    s_cx = malloc((size_t)nc * sizeof(float));
    float * cy = malloc((size_t)nc * sizeof(float)), * sm = malloc((size_t)nc * sizeof(float));
    s_H = malloc((size_t)nc * NR * sizeof(float));
    rgb * col = malloc((size_t)nc * NR * sizeof(rgb));
    if(!s_cx || !cy || !sm || !s_H || !col) {
        free(cy), free(sm), free(col);
        return false;
    }
    int k = 0;
    s_cx[k] = -3200, cy[k++] = 600;
    s_cx[k] = 0, cy[k++] = 600;
    for(int i = 0; i < n; i++) s_cx[k] = T->points[i].x, cy[k++] = T->points[i].y;
    s_cx[k] = T->points[n].x, cy[k++] = 1080;
    s_cx[k] = T->points[n].x + 3200, cy[k++] = 1080;
    for(int i = 0; i < nc; i++) {
        float acc = 0;
        for(int d = -7; d <= 7; d++) acc += cy[(int)clampf((float)(i + d), 0, (float)(nc - 1))];
        sm[i] = acc / 15;
    }
    rgb ground = lin(cfg->ground_color), s0 = lin(th->side0), s1 = lin(th->side1), far = lin(th->far), pk = lin(th->peak);
    for(int j = 0; j < NR; j++)
        for(int i = 0; i < nc; i++) {
            float x = s_cx[i], z = ZR[j], h, d = 0, rise = 0;
            if(z <= 75 && z >= -75) h = cy[i];
            else if(z > 0) {
                d = z - 75;
                h = cy[i] + d * 0.16f + vnoise(x * 0.012f, z * 0.02f, seed) * d * 0.3f;
            }
            else {
                d = -z - 75;
                float t = sstep(0, 620, d);
                float f3 = fbm(x * 0.0007f, z * 0.001f, seed + 3);
                rise = d * 0.1f + (fbm(x * 0.0016f, z * 0.0022f, seed) - 0.3f) * d * 0.34f + f3 * f3 * 520 * sstep(500, 1900, d) + 14 * sstep(0, 80, d);
                h = cy[i] + (sm[i] - cy[i]) * t - rise;
            }
            int q = j * nc + i;
            s_H[q] = -h;
            float nz = vnoise(x * 0.01f, z * 0.013f, seed + 21);
            rgb c;
            if(z <= 75 && z >= -75) c = scalec(ground, 0.92f + nz * 0.16f);
            else if(z > 0) c = scalec(lerpc(ground, s1, 0.55f), 0.85f + nz * 0.2f);
            else {
                if(th->rainbow) {
                    float hh = fmodf(fmodf(x / 2600 + z / 5200, 1) + 1, 1);
                    rgb hs = hsl(hh, 0.8f, 0.62f); /* sRGB (setHSL) */
                    c = lerpc((rgb){ s2l(hs.r), s2l(hs.g), s2l(hs.b) }, s0, 0.15f);
                }
                else c = lerpc(s0, s1, nz);
                if(j == 4) c = lerpc(c, ground, 0.35f);
                c = lerpc(c, far, sstep(700, 2200, d) * 0.7f);
                if(th->peak) c = lerpc(c, pk, sstep(260, 520, rise));
                c = scalec(c, 0.9f + nz * 0.2f);
            }
            col[q] = c;
        }
    /* the bands between rows as strips, flat shaded: in a strip each
     * triangle takes its colour and normal from the vertex that closes it */
    for(int j = 0; j < NR - 1; j++) {
        if(j == 2) continue; /* the play strip: the road below */
        tmesh_t * m = &s_rows[j];
        for(int i = 0; i < nc; i++)
            for(int e = 0; e < 2; e++) {
                int r = j + e, q = r * nc + i;
                v3 p = V(s_cx[i], s_H[q], ZR[r]);
                rgb c = col[q];
                int vi = i * 2 + e;
                if(vi >= 2) {
                    int i0 = (vi - 2) >> 1, e0 = (vi - 2) & 1, i1 = (vi - 1) >> 1, e1 = (vi - 1) & 1;
                    rgb c0 = col[(j + e0) * nc + i0], c1 = col[(j + e1) * nc + i1];
                    c = (rgb){ (c0.r + c1.r + c.r) / 3, (c0.g + c1.g + c.g) / 3, (c0.b + c1.b + c.b) / 3 };
                }
                tmesh_push(m, p.x / 330, p.z / 330, ge_lin(c), V(0, 1, 0), p);
            }
        strip_normals(m);
        s_mesh_bytes += (size_t)m->cap * sizeof(tvtx_t);
    }
    /* the cut face in front: the face texture (strata, veins, moles), its
     * colour 1 at the top to 0.45 at the bottom, lit */
    for(int i = 0; i < nc; i++) {
        float hgt = s_H[i];
        tmesh_push(&s_face, s_cx[i] / 1024, 0, 0xFFFFFFFFu, V(0, 0.0995f, 0.995f), V(s_cx[i], hgt, ZR[0]));
        tmesh_push(&s_face, s_cx[i] / 1024, (hgt - BOT) / 512, ge_lin((rgb){ 0.45f, 0.45f, 0.45f }), V(0, 0.0995f, 0.995f), V(s_cx[i], BOT, ZR[0] + 40));
    }
    s_mesh_bytes += (size_t)s_face.cap * sizeof(tvtx_t);
    /* the play strip: the road, and the kerbs (unlit, nearly opaque) */
    rgb kerb = lin(th->kerb);
    for(int i = 0; i < nc; i++) {
        float nz = 0.94f + vnoise(s_cx[i] * 0.02f, 3, seed) * 0.12f, y = -cy[i];
        uint32_t c = ge_lin(scalec(ground, nz));
        tmesh_push(&s_road, s_cx[i] / 330, 0.23f, c, V(0, 1, 0), V(s_cx[i], y + 0.6f, 66));
        tmesh_push(&s_road, s_cx[i] / 330, -0.23f, c, V(0, 1, 0), V(s_cx[i], y + 0.6f, -66));
        rgb kc = lerpc(scalec(ground, nz * 0.6f), kerb, th->kerb_op);
        for(int e = 0; e < 2; e++) {
            mesh_push(&s_kerb[e], ge_lin(kc), V(0, 1, 0), V(s_cx[i], y + 0.6f, e ? -75 : 75));
            mesh_push(&s_kerb[e], ge_lin(kc), V(0, 1, 0), V(s_cx[i], y + 0.6f, e ? -66 : 66));
        }
    }
    strip_normals(&s_road);
    s_mesh_bytes += (size_t)s_road.cap * sizeof(tvtx_t);
    mesh_done(&s_kerb[0]);
    mesh_done(&s_kerb[1]);
    /* the sea far below, a grid so no triangle is huge; the grid's uv in
     * 400-unit cells (cyber) */
    if(!th->no_sea)
        for(int zi = 0; zi < 6; zi++)
            for(int xi = 0; xi <= 12; xi++) {
                float x = -30000 + (float)xi * 5000;
                for(int e = 0; e < 2; e++) {
                    float z = -14000 + (float)(zi + e) * 2400;
                    tmesh_push(&s_sea, x / 400, z / 400, ge_hex(th->sea), V(0, 1, 0), V(x, BOT + 40, z));
                }
            }
    s_mesh_bytes += (size_t)s_sea.cap * sizeof(tvtx_t);
    if(th->sea_grid) {
        uint32_t c = ge_hex(0x00a0c0);
        for(int y = 0; y < 64; y++)
            for(int x = 0; x < 64; x++) s_tex_seagrid[y * 64 + x] = (x == 0 || y == 0) ? c : 0xFF000000u;
    }
    free(cy);
    free(sm);
    free(col);

    /* the scenery: each spec's figure, then its scatter */
    float len = T->points[n].x;
    int total = 0;
    for(int s = 0; s < th->nprops; s++) {
        int cnt = (int)lroundf(th->props[s].density * (len + 1600) / 1000);
        total += cnt < 1 ? 1 : cnt;
    }
    s_inst = malloc((size_t)total * sizeof(inst_t));
    if(!s_inst) return false;
    for(int s = 0; s < th->nprops; s++) {
        const spec_t * sp = &th->props[s];
        uint32_t keep_mb = s_mb; /* the builders draw no random numbers, but be safe */
        build_prop(&s_pfig[s], sp->kind, sp->arg);
        s_mb = keep_mb;
        int cnt = (int)lroundf(sp->density * (len + 1600) / 1000);
        if(cnt < 1) cnt = 1;
        s_spec_count[s] = cnt;
        float rad = prop_radius(sp->kind);
        for(int i = 0; i < cnt; i++) {
            float x = -700 + mulberry() * (len + 1600), scl = sp->smin + mulberry() * (sp->smax - sp->smin), z;
            switch(sp->zone) {
                case Z_BACK: z = -(120 + scl * 30 + powf(mulberry(), 1.5f) * 1950); break;
                case Z_NEAR: z = -(115 + mulberry() * 240); break;
                case Z_FRONT: z = 100 + mulberry() * 112; break;
                case Z_SKY: z = -(350 + mulberry() * 2400); break;
                default: z = -(2500 + mulberry() * 1500); break;
            }
            float y = height_at(D, x, z);
            if(sp->zone == Z_SKY) y += 520 + mulberry() * 800;
            else if(sp->zone == Z_FAR) y -= 260;
            else y -= 4 * scl;
            float ry = mulberry() * TAU, tr = mulberry();
            if(sp->kind == P_ARCH) ry = (ry - PI) * 0.12f;
            inst_t * in = &s_inst[s_ninst++];
            m3 R = euler(0, ry, 0);
            mat_trs(&in->m, V(x, y, z), &R, V(scl, scl, scl));
            in->x = x;
            in->z = z;
            in->size = rad * scl;
            in->spec = (signed char)s;
            in->tint = sp->ntint ? (signed char)((int)(tr * (float)sp->ntint) % sp->ntint) : -1;
            in->far = sp->zone == Z_FAR;
        }
    }
    build_monster(&s_monster, cfg->monster_type);
    s_level_bytes = (size_t)s_ninst * sizeof(inst_t) + (size_t)nc * (NR + 1) * sizeof(float) + (s_mesh_bytes - keep);
    s_mesh_bytes = keep;
    sceKernelDcacheWritebackAll();
    s_build_ms = (float)((double)(rr_prof_now() - t0) / 1e6);
    return true;
}

#undef LV
#define LV s_L

/* ---------------- the next level, built during the win countdown ----------------
 * On a win the game makes the next level's terrain at once
 * (game_peek_next_terrain) and a thread below the game's priority builds
 * the scene from it while the fireworks run; the thread only gets the CPU
 * while the game waits for the vblank. When the game gets there the built
 * level is swapped in, so the level change costs no frame. */
enum { PRE_IDLE, PRE_RUNNING, PRE_DONE, PRE_FAILED };
static struct {
    volatile int state;
    int level;
    rr_terrain_t T; /* a copy: the thread reads only its own */
    lvl_t L;
    double ms; /* wall clock, the thread's waits included */
} s_pre = { .state = PRE_IDLE };

static bool heap_has(size_t need)
{
    enum { PIECE = 128 * 1024, MAXP = 128 };
    void * p[MAXP];
    int n = 0;
    size_t got = 0;
    while(got < need && n < MAXP && (p[n] = malloc(PIECE)) != NULL) {
        got += PIECE;
        n++;
    }
    while(n > 0) free(p[--n]);
    return got >= need;
}

static int pre_thread(SceSize args, void * argp)
{
    (void)args, (void)argp;
    uint64_t t0 = rr_prof_now();
    bool ok = build_level(&s_pre.L, s_pre.level, &s_pre.T);
    s_pre.ms = (double)(rr_prof_now() - t0) / 1e6;
    s_pre.state = ok ? PRE_DONE : PRE_FAILED;
    sceKernelExitDeleteThread(0);
    return 0;
}

static void pre_start(int level)
{
    const rr_terrain_t * T = game_peek_next_terrain(level);
    if(T == NULL) return;
    s_pre.level = level;
    s_pre.T = *T;
    s_pre.L = (lvl_t){ .th = &TH[3] };
    /* the drawn level's size (meshes, props, textures) and a margin */
    size_t need = s_L.bytes + 2 * TEX * TEX * 4 + FACE_W * FACE_H * 4 + 1024 * 1024;
    if(!heap_has(need)) {
        printf("psp3d: no room to prebuild level %d (%u KB wanted); it is built when it starts\n", level + 1,
               (unsigned)(need / 1024));
        s_pre.state = PRE_FAILED; /* kept till then, so it is not tried again */
        return;
    }
    s_pre.state = PRE_RUNNING;
    /* below the game (0x20), the music and the GE's callbacks */
    SceUID th = sceKernelCreateThread("3d prebuild", pre_thread, 0x40, 64 * 1024, PSP_THREAD_ATTR_USER, NULL);
    if(th < 0 || sceKernelStartThread(th, 0, NULL) < 0) {
        printf("psp3d: cannot start the prebuild thread (%x)\n", (unsigned)th);
        if(th >= 0) sceKernelDeleteThread(th);
        s_pre.state = PRE_FAILED;
    }
}

static void pre_wait(void)
{
    if(s_pre.state != PRE_RUNNING) return;
    uint64_t t0 = rr_prof_now();
    while(s_pre.state == PRE_RUNNING) sceKernelDelayThread(1000); /* the thread runs meanwhile */
    printf("psp3d: waited %.0f ms for the prebuild\n", (double)(rr_prof_now() - t0) / 1e6);
}

void psp3d_quit(void) { pre_wait(); }

/* The level the game now shows: true if it was prebuilt and is now s_L.
 * Any other prebuilt level is thrown away. */
static bool pre_take(int level, const rr_terrain_t * T)
{
    if(s_pre.state == PRE_IDLE) return false;
    pre_wait();
    bool hit = s_pre.state == PRE_DONE && s_pre.level == level && s_pre.T.count == T->count &&
               s_pre.T.finish_line == T->finish_line;
    if(hit) {
        lvl_free(&s_L);
        s_L = s_pre.L;
        printf("psp3d: level %d prebuilt (%.0f ms in the background)\n", level + 1, s_pre.ms);
    }
    else lvl_free(&s_pre.L);
    s_pre.L = (lvl_t){ .th = &TH[3] };
    s_pre.state = PRE_IDLE;
    return hit;
}

static void pre_drop(void)
{
    pre_wait();
    if(s_pre.state != PRE_IDLE) lvl_free(&s_pre.L);
    s_pre.L = (lvl_t){ .th = &TH[3] };
    s_pre.state = PRE_IDLE;
}

/* ---------------- state ---------------- */

static bool s_on, s_ready, s_have_view, s_canvas_newer, s_glow = true;
static rr_view_t s_view;
static uint8_t * s_vram;
static uint32_t s_depth_off;
static float s_prop_share = 1, s_part_q = 0.5f, s_jump; /* s_jump: test, move Rob to that share of the track */
static bool s_ufo_full; /* psp_3d.txt: second number 1 = the full saucer */
static bool s_start_on;
static struct { float x, y, lead, t, shake; bool snap; } s_cam = { 0, 0, 220, -1, 0, true };
static int s_frames;
static struct { int tris, calls, terrain, props, figs, rob, props_drawn, parts, cpu_us; } s_cnt, s_sum;

static void renderer(int w, int h, const rr_view_t * v, float view_scale, rr_band_sink_t sink, void * user)
{
    (void)w, (void)h, (void)view_scale, (void)sink, (void)user;
    s_view = *v;
    s_have_view = true;
    s_canvas_newer = false;
}

void psp3d_init(void * vram_base, uint32_t depth_off)
{
    s_vram = vram_base;
    s_depth_off = depth_off;
    FILE * f = fopen("psp_3d.txt", "r");
    if(f) {
        float share, part = 0.5f, jump = 0;
        int full = 0, glow = 1;
        if(fscanf(f, "%f %d %d %f %f", &share, &full, &glow, &part, &jump) >= 1) s_prop_share = clampf(share, 0, 1);
        s_jump = jump;
        s_ufo_full = full != 0;
        s_glow = glow != 0;
        s_part_q = clampf(part, 0, 1);
        fclose(f);
        s_start_on = true;
    }
}

void psp3d_start(void)
{
    if(s_start_on) psp3d_set(true);
}

/* the weather's per-particle randoms (render3d.js pGeo: mulberry(7)) */
#define PN 1000
static float s_wp[PN][3], s_wr[PN][4];
/* the stars' directions (mulberry(99)) */
#define SN 700
static v3 s_star[SN];
static uint32_t s_tex_wx[SPR * SPR] __attribute__((aligned(16)));

static void build_all(void)
{
    uint64_t t0 = rr_prof_now();
    lut_init();
    build_models();
    build_celestial();
    s_mb = 7;
    for(int i = 0; i < PN; i++)
        for(int k = 0; k < 3; k++) s_wp[i][k] = mulberry();
    for(int i = 0; i < PN; i++)
        for(int k = 0; k < 4; k++) s_wr[i][k] = mulberry();
    s_mb = 99;
    for(int i = 0; i < SN; i++) {
        float t = mulberry() * TAU, y = mulberry() * 0.95f - 0.12f, q = sqrtf(1 - y * y);
        s_star[i] = V(cosf(t) * q, y, sinf(t) * q);
    }
    /* the weather's dot: smoothstep(0.5, 0.15, r) */
    for(int y = 0; y < SPR; y++)
        for(int x = 0; x < SPR; x++) {
            float dx = ((float)x + 0.5f) / SPR - 0.5f, dy = ((float)y + 0.5f) / SPR - 0.5f;
            s_tex_wx[y * SPR + x] = (uint32_t)to_u8(1 - sstep(0.15f, 0.5f, sqrtf(dx * dx + dy * dy))) << 24 | 0xFFFFFF;
        }
    sceKernelDcacheWritebackAll();
    s_ready = true;
    printf("psp3d: models built in %.1f ms, %u KB\n", (double)(rr_prof_now() - t0) / 1e6, (unsigned)(s_mesh_bytes / 1024));
}

bool psp3d_on(void) { return s_on; }

void psp3d_set(bool on)
{
    s_on = on;
    if(!on) pre_drop();
    if(on && !s_ready) build_all();
    game_set_renderer(on ? renderer : NULL);
    s_have_view = false;
    s_cam.snap = true;
}

void psp3d_canvas_used(void) { s_canvas_newer = true; }

bool psp3d_frame(void) { return s_on && s_have_view && !s_canvas_newer; }

/* ---------------- effects (render3d.js fx pool, events) ---------------- */

/* the points of this frame: three's dN (normal blending) and dA (additive) */
#define DN 1100
typedef struct {
    float x, y, z, size;
    uint32_t c; /* ABGR, alpha = the point's */
} pt_t;
static pt_t s_pn[DN], s_pa[DN], s_pw[PN];
static int s_nn, s_na, s_nw;

static void pt(bool additive, float x, float y, float z, uint32_t abgr, float size, float alpha)
{
    pt_t * p;
    if(additive) {
        if(s_na >= DN) return;
        p = &s_pa[s_na++];
    }
    else {
        if(s_nn >= DN) return;
        p = &s_pn[s_nn++];
    }
    *p = (pt_t){ x, y, z, size, (abgr & 0xFFFFFF) | to_u8(alpha) << 24 };
}

#define FN 640
static struct {
    float x, y, z, vx, vy, vz, life, ttl, size, grav, grow;
    uint32_t c; /* ABGR */
    bool add;
} s_fx[FN];
static int s_fx_i;
static uint32_t s_fr_state = 1234;
static float fr(void)
{
    uint32_t a = s_fr_state += 0x6D2B79F5u;
    uint32_t t = (a ^ (a >> 15)) * (1u | a);
    t = (t + (t ^ (t >> 7)) * (61u | t)) ^ t;
    return (float)((double)(t ^ (t >> 14)) / 4294967296.0);
}
static void spawn(float x, float y, float z, float vx, float vy, float vz, float ttl, float size, uint32_t c, float grav, bool add, float grow)
{
    int i = s_fx_i;
    s_fx_i = (i + 1) % FN;
    s_fx[i].x = x, s_fx[i].y = y, s_fx[i].z = z, s_fx[i].vx = vx, s_fx[i].vy = vy, s_fx[i].vz = vz;
    s_fx[i].life = s_fx[i].ttl = ttl;
    s_fx[i].size = size, s_fx[i].c = c, s_fx[i].grav = grav, s_fx[i].add = add, s_fx[i].grow = grow;
}
static void burst(int n, float x, float y, float z, float speed, float ttl, float size, uint32_t c, float grav, bool add, float up)
{
    for(int k = 0; k < n; k++) {
        float a = fr() * TAU, e = (fr() - 0.5f) * 2, s = speed * (0.4f + fr() * 0.8f), q = sqrtf(1 - e * e * 0.7f);
        float t1 = ttl * (0.6f + fr() * 0.7f), s1 = size * (0.6f + fr() * 0.8f);
        spawn(x, y, z, cosf(a) * q * s, sinf(a) * q * s + up, e * s * 0.7f, t1, s1, c, grav, add, 0);
    }
}

/* what Fable's game tells its renderer as events, found here from the
 * changes between frames */
static struct {
    bool valid, over, won, on_ground, charging, beam;
    float x, y, vy, charge;
    int jumps, cps, fireballs;
    float land, stretch, flash, fx_x, fx_y, smoke, dust, win_t;
} s_ev;

static void events(const rr_view_t * v, const rr_bot_view_t * b)
{
    float x = v->rob.x, y = -v->rob.y;
    uint32_t d = hx(s_th->dust);
    int cps = 0;
    for(int i = 0; i < rr_checkpoint_count; i++) cps += rr_checkpoints[i].activated;
    if(!s_ev.valid) goto keep;
    if(fabsf(v->rob.x - s_ev.x) > 240 || fabsf(v->rob.y - s_ev.y) > 240) {
        if(s_ev.beam) { /* abducted: back to the start or the checkpoint */
            burst(26, s_ev.x, -s_ev.y, 0, 5, 0.7f, 14, lc(0.3f, 1, 1), 0, true, 0);
            burst(20, x, y, 0, 4, 0.7f, 14, lc(0.3f, 1, 1), 0, true, 0);
        }
        s_cam.snap = true;
        goto keep;
    }
    if(s_ev.charging && !v->charging && v->rob.vy < -2) { /* launch */
        float a = s_ev.charge;
        burst(16 + (int)lroundf(a * 22), x - 10, y - 8, 0, 4 + a * 5, 0.6f, 12, lc(1, 0.8f - 0.4f * a, 0.2f), 0.08f, true, 0);
        burst(8, x, y - 26, 0, 2.5f, 0.6f, 18, d, 0.05f, false, 0.5f);
        s_ev.stretch = 1;
        s_cam.shake = fmaxf(s_cam.shake, 4 + a * 8);
    }
    else if(b->jumps_used > s_ev.jumps) { /* jump */
        burst(9, x, y - 26, 0, 2.2f, 0.5f, 14, d, 0.05f, false, 0.5f);
        s_ev.stretch = 0.6f;
    }
    if(b->on_ground && !s_ev.on_ground && s_ev.vy > 1) { /* land, a = the impact speed */
        float a = s_ev.vy;
        burst(a * 1.6f < 22 ? (int)lroundf(a * 1.6f) : 22, x, y - 28, 0, 1.2f + a * 0.18f, 0.6f, 16, d, 0.03f, false, 0.6f);
        s_ev.land = fminf(0.4f, a / 36);
        if(a > 9) s_cam.shake = fmaxf(s_cam.shake, fminf(a * 1.7f, 30));
    }
    if(v->over && !v->won && !s_ev.over) { /* death */
        s_ev.flash = 1;
        s_ev.fx_x = x;
        s_ev.fx_y = y;
        s_cam.shake = 34;
        burst(46, x, y, 0, 7, 1.1f, 16, lc(1, 0.5f, 0.1f), 0.12f, true, 0);
        burst(22, x, y, 0, 4, 1.3f, 22, lc(0.12f, 0.12f, 0.12f), 0.1f, false, 0);
    }
    if(v->won && !s_ev.won) burst(40, x, y, 0, 6, 1.2f, 14, lc(1, 0.85f, 0.2f), 0.08f, true, 2);
    if(cps > s_ev.cps)
        for(int i = 0; i < rr_checkpoint_count; i++)
            if(rr_checkpoints[i].activated && i == rr_last_checkpoint)
                burst(30, rr_checkpoints[i].x + 4, -(rr_checkpoints[i].y + 50), 0, 4.5f, 0.9f, 13, lc(0.3f, 1, 0.4f), 0.04f, true, 0);
    if(rr_fireball_count > s_ev.fireballs && rr_fireball_count > 0) { /* the boss fires */
        const rr_fireball_t * f = &rr_fireballs[rr_fireball_count - 1];
        burst(10, f->x, -f->y, 20, 3.5f, 0.4f, 20, lc(1, 0.6f, 0.1f), 0, true, 0);
    }
keep:
    s_ev.valid = true;
    s_ev.over = v->over, s_ev.won = v->won, s_ev.on_ground = b->on_ground, s_ev.charging = v->charging;
    s_ev.x = v->rob.x, s_ev.y = v->rob.y, s_ev.vy = v->rob.vy, s_ev.charge = v->charge_power;
    s_ev.jumps = b->jumps_used, s_ev.cps = cps, s_ev.fireballs = rr_fireball_count;
    s_ev.beam = rr_beam_active;
}

/* ---------------- drawing ---------------- */

static void draw_mesh(const mesh_t * m, int prim, int * part)
{
    if(m->n == 0) return;
    sceGuDrawArray(prim, FMT3D, m->n, NULL, m->v);
    int t = prim == GU_TRIANGLES ? m->n / 3 : m->n - 2;
    s_cnt.tris += t;
    s_cnt.calls++;
    if(part) *part += t;
}
static void draw_strip_range(const mesh_t * m, int i0, int i1, int * part)
{
    int ncol = m->n / 2;
    if(i0 < 0) i0 = 0;
    if(i1 > ncol - 1) i1 = ncol - 1;
    if(i1 <= i0) return;
    int nv = (i1 - i0 + 1) * 2;
    sceGuDrawArray(GU_TRIANGLE_STRIP, FMT3D, nv, NULL, m->v + i0 * 2);
    s_cnt.tris += nv - 2;
    s_cnt.calls++;
    *part += nv - 2;
}
static void draw_tstrip_range(const tvtx_t * v, int ncol, int i0, int i1, int * part)
{
    if(i0 < 0) i0 = 0;
    if(i1 > ncol - 1) i1 = ncol - 1;
    if(i1 <= i0) return;
    int nv = (i1 - i0 + 1) * 2;
    sceGuDrawArray(GU_TRIANGLE_STRIP, FMT3DT, nv, NULL, v + i0 * 2);
    s_cnt.tris += nv - 2;
    s_cnt.calls++;
    *part += nv - 2;
}

static void set_lit(bool lit)
{
    if(lit) sceGuEnable(GU_LIGHTING);
    else sceGuDisable(GU_LIGHTING);
}
static void tex(const void * px, int w, int h, int func, int tcc)
{
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexMode(GU_PSM_8888, 0, 0, 0);
    sceGuTexImage(0, w, h, w, px);
    sceGuTexFunc(func, tcc);
    sceGuTexFlush();
}
static void blend_add(void)
{
    sceGuEnable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_FIX, 0, 0xFFFFFFFF);
}
static void blend_norm(void)
{
    sceGuEnable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
}

/* the light: see the top of the file. g() is three's linear factor seen in
 * sRGB (gamma 2.2: pow distributes over the albedo's product). */
static float g(float f) { return powf(fmaxf(f, 0), 1 / 2.2f); }
static uint32_t s_amb, s_up, s_sun, s_fogc;
static float s_fog_n, s_fog_f;
static void lights(void)
{
    const theme_t * th = s_th;
    rgb sky = lin(th->hemi_sky), gr = lin(th->hemi_ground), sun = lin(th->sun_c);
    float hi = th->hemi_i / PI, si = th->sun_i / PI;
    rgb mid = { (sky.r + gr.r) / 2 * hi, (sky.g + gr.g) / 2 * hi, (sky.b + gr.b) / 2 * hi };
    rgb top = scalec(sky, hi);
    s_amb = ge_f(g(mid.r), g(mid.g), g(mid.b));
    s_up = ge_f(g(top.r) - g(mid.r), g(top.g) - g(mid.g), g(top.b) - g(mid.b));
    s_sun = ge_f(g(mid.r + sun.r * si) - g(mid.r), g(mid.g + sun.g * si) - g(mid.g), g(mid.b + sun.b * si) - g(mid.b));
}
static void lights_default(void)
{
    sceGuAmbient(s_amb);
    sceGuLightColor(0, GU_DIFFUSE, s_up);
    sceGuLightColor(1, GU_DIFFUSE, s_sun);
}
static void fog_on(bool on)
{
    if(on) sceGuEnable(GU_FOG);
    else sceGuDisable(GU_FOG);
}
/* additive passes fade to nothing added in the fog */
static void fog_black(bool black) { sceGuFog(s_fog_n, s_fog_f, black ? 0 : s_fogc); }

/* only an emissive colour (three's MeshBasicMaterial of one colour) */
static void emissive_begin(uint32_t c)
{
    set_lit(true);
    sceGuColorMaterial(0);
    sceGuModelColor(c | 0xFF000000u, 0, 0, 0);
}
static void emissive_end(void)
{
    sceGuModelColor(0, 0xFFFFFFFF, 0xFFFFFFFF, 0);
    sceGuColorMaterial(GU_AMBIENT | GU_DIFFUSE);
}

/* a figure; tint (sRGB factors, three's instance colour) or NULL */
static void draw_fig(const fig_t * f, const ScePspFMatrix4 * m, const rgb * tint, int * part)
{
    sceGuSetMatrix(GU_MODEL, m);
    set_lit(true);
    if(tint) {
        sceGuAmbient(mulc(s_amb, *tint));
        sceGuLightColor(0, GU_DIFFUSE, mulc(s_up, *tint));
        sceGuLightColor(1, GU_DIFFUSE, mulc(s_sun, *tint));
    }
    draw_mesh(&f->solid, GU_TRIANGLES, part);
    if(f->glow.n) {
        if(tint) { /* vertex colour x tint: ambient only */
            sceGuColorMaterial(GU_AMBIENT);
            sceGuModelColor(0, 0, 0, 0);
            sceGuAmbient(ge_f(tint->r, tint->g, tint->b));
            draw_mesh(&f->glow, GU_TRIANGLES, part);
            sceGuModelColor(0, 0xFFFFFFFF, 0xFFFFFFFF, 0);
            sceGuColorMaterial(GU_AMBIENT | GU_DIFFUSE);
        }
        else {
            set_lit(false);
            draw_mesh(&f->glow, GU_TRIANGLES, part);
        }
    }
    if(tint) lights_default();
}

static void perspective(ScePspFMatrix4 * m, float fovy, float aspect, float n, float f)
{
    float c = 1.0f / tanf(fovy * PI / 360);
    memset(m, 0, sizeof(*m));
    m->x.x = c / aspect;
    m->y.y = c;
    m->z.z = (f + n) / (n - f);
    m->z.w = -1;
    m->w.z = 2 * f * n / (n - f);
}
static void look_at(ScePspFMatrix4 * m, v3 eye, v3 at, v3 * s_out, v3 * u_out, v3 * f_out)
{
    v3 f = norm(sub(at, eye)), s = norm(cross(f, V(0, 1, 0))), u = cross(s, f);
    m->x = (ScePspFVector4){ s.x, u.x, -f.x, 0 };
    m->y = (ScePspFVector4){ s.y, u.y, -f.y, 0 };
    m->z = (ScePspFVector4){ s.z, u.z, -f.z, 0 };
    m->w = (ScePspFVector4){ -dot(s, eye), -dot(u, eye), dot(f, eye), 1 };
    *s_out = s;
    *u_out = u;
    *f_out = f;
}

typedef struct {
    unsigned c;
    float x, y, z;
} cv_t;
typedef struct {
    float u, v;
    unsigned c;
    float x, y, z;
} sv_t;
#define SFMT (GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D)
#define CFMT (GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D)

#define FOV 40.0f
#define NEAR 200.0f
#define FAR 20000.0f

/* the camera, for projecting points on the CPU */
static struct {
    v3 eye, s, u, f;
    float k, w, h, za, zb;
} s_pc;
/* screen x, y, the GE depth and the scale (pixels per unit); false behind */
static bool project(v3 p, float * sx, float * sy, float * sz, float * scale)
{
    v3 d = sub(p, s_pc.eye);
    float w = dot(d, s_pc.f);
    if(w < NEAR) return false;
    float iw = 1 / w;
    *sx = s_pc.w / 2 + dot(d, s_pc.s) * s_pc.k * iw;
    *sy = s_pc.h / 2 - dot(d, s_pc.u) * s_pc.k * iw;
    float ndc = -s_pc.za + s_pc.zb * iw;
    *sz = clampf(32767.5f * (1 - ndc), 0, 65535);
    *scale = s_pc.k * iw;
    return true;
}

/* the points as sprites, depth tested against the scene, not written */
static void flush_points(const pt_t * p, int n, bool additive, const void * texpx)
{
    if(n == 0) return;
    sv_t * sv = sceGuGetMemory((size_t)n * 2 * sizeof(sv_t));
    int m = 0;
    for(int i = 0; i < n; i++) {
        float x, y, z, k;
        if(!project(V(p[i].x, p[i].y, p[i].z), &x, &y, &z, &k)) continue;
        float r = fminf(p[i].size * k, 400) * 0.5f;
        if(r < 0.6f) r = 0.6f;
        if(x + r < 0 || y + r < 0 || x - r > s_pc.w || y - r > s_pc.h) continue;
        sv[m * 2] = (sv_t){ 0, 0, p[i].c, x - r, y - r, z };
        sv[m * 2 + 1] = (sv_t){ SPR, SPR, p[i].c, x + r, y + r, z };
        m++;
    }
    if(m == 0) return;
    tex(texpx, SPR, SPR, GU_TFX_MODULATE, GU_TCC_RGBA);
    if(additive) blend_add();
    else blend_norm();
    sceGuDrawArray(GU_SPRITES, SFMT, m * 2, NULL, sv);
    s_cnt.calls++;
    s_cnt.parts += m;
}

/* the weather (render3d.js pMat's vertex shader), as points */
static void weather(float t, v3 cam)
{
    const part_t * P = &s_th->part;
    int n = (int)lroundf(PN * P->n * s_part_q);
    s_nw = 0;
    const v3 box = V(3200, 1700, 2000);
    rgb A = lin(P->a), B = lin(P->b);
    for(int i = 0; i < n; i++) {
        const float * r = s_wr[i];
        float sp = t * (0.6f + 0.8f * r[0]);
        v3 p = V(s_wp[i][0] * box.x + P->vel[0] * sp, s_wp[i][1] * box.y + P->vel[1] * sp, s_wp[i][2] * box.z + P->vel[2] * sp);
        if(P->sway != 0) {
            p.x += sinf(t * (0.5f + r[1]) + r[2] * 6.28f) * P->sway;
            p.z += cosf(t * (0.4f + r[2]) + r[0] * 6.28f) * P->sway * 0.6f;
        }
        float q[3] = { p.x - cam.x, p.y - cam.y, p.z - cam.z }, bx[3] = { box.x, box.y, box.z }, e = 0;
        for(int k = 0; k < 3; k++) {
            q[k] = q[k] - bx[k] * floorf(q[k] / bx[k]) - 0.5f * bx[k];
            e = fmaxf(e, fabsf(q[k]) / (0.5f * bx[k]));
        }
        float edge = 1 - sstep(0.8f, 1, e);
        float tw = 1 - P->tw * (0.5f + 0.5f * sinf(t * (2 + 4 * r[1]) + r[0] * 40));
        float a = P->op * tw * edge;
        if(a < 0.02f) continue;
        rgb c;
        if(P->hue) {
            float h = r[2] + r[0];
            h -= floorf(h);
            float ch[3];
            for(int k = 0; k < 3; k++) {
                float f = h + (k == 0 ? 0 : k == 1 ? 0.6667f : 0.3333f);
                f -= floorf(f);
                ch[k] = clampf(fabsf(f * 6 - 3) - 1, 0, 1);
                ch[k] *= ch[k];
            }
            c = (rgb){ ch[0], ch[1], ch[2] };
        }
        else c = lerpc(A, B, r[2]);
        s_pw[s_nw++] = (pt_t){ cam.x + q[0], cam.y + q[1], cam.z + q[2], P->size * (0.5f + r[3]), lc(c.r, c.g, c.b) | to_u8(a) << 24 };
    }
}

/* a textured rectangle: centre o, half axes ax (u) and ay (v up) */
static void quad(v3 o, v3 ax, v3 ay, unsigned c)
{
    tvtx_t * q = sceGuGetMemory(4 * sizeof(tvtx_t));
    v3 p[4] = { add(sub(o, ax), ay), add(add(o, ax), ay), sub(sub(o, ax), ay), sub(add(o, ax), ay) };
    for(int i = 0; i < 4; i++) q[i] = (tvtx_t){ (float)(i & 1), (float)(i >> 1), c, 0, 0, 1, p[i].x, p[i].y, p[i].z };
    sceGuDrawArray(GU_TRIANGLE_STRIP, FMT3DT, 4, NULL, q);
    s_cnt.calls++;
    s_cnt.tris += 2;
}

/* three's blob: a dark disc on the ground under a figure, fainter and
 * smaller the higher it is (x, bottom in game coordinates) */
static void blob(float x, float bottom, float r, float op)
{
    float gh = game_terrain_height(x), hgt = clampf((gh - bottom) / 400, 0, 1);
    if(hgt >= 1) return;
    float a = op * (1 - hgt * 0.7f), s = r * (1 - hgt * 0.6f), ang = -atanf(game_terrain_slope(x));
    float ca = cosf(ang), sa = sinf(ang);
    const int N = 16;
    vtx_t * v = sceGuGetMemory((size_t)(N + 2) * sizeof(vtx_t));
    unsigned c = (unsigned)to_u8(a) << 24;
    v[0] = (vtx_t){ c, 0, 1, 0, x, -gh + 2, 0 };
    for(int i = 0; i <= N; i++) {
        float t = (float)i / N * TAU, lx = cosf(t) * s, lz = sinf(t) * s;
        v[i + 1] = (vtx_t){ c, 0, 1, 0, x + lx * ca, -gh + 2 + lx * sa, lz };
    }
    sceGuDrawArray(GU_TRIANGLE_FAN, FMT3D, N + 2, NULL, v);
    s_cnt.calls++;
    s_cnt.tris += N;
}

void psp3d_draw(uint32_t fb_off, int fb_stride, int w, int h)
{
    uint64_t t_cpu = rr_prof_now();
    const rr_view_t * v = &s_view;
    s_have_view = false;
    memset(&s_cnt, 0, sizeof(s_cnt));
    if(v->level != s_level || v->terrain != s_terrain_ptr || v->terrain->finish_line != s_terrain_sig) {
        s_level = v->level;
        s_terrain_ptr = v->terrain;
        s_terrain_sig = v->terrain->finish_line;
        bool pre = pre_take(v->level, v->terrain);
        if(!pre) {
            pre_drop();
            lvl_free(&s_L);
            if(!build_level(&s_L, v->level, v->terrain)) printf("psp3d: out of memory building level %d\n", (int)v->level + 1);
        }
        lights();
        s_cam.snap = true;
        s_ev.valid = false;
        for(int i = 0; i < FN; i++) s_fx[i].life = 0;
        if(s_jump > 0) game_debug_set_rob_x(s_finish * s_jump);
        printf("psp3d: level %d (theme %d) %s in %.1f ms: %d columns, %d props, terrain + props %u KB\n", s_level + 1,
               (int)(s_th - TH), pre ? "was built in the background" : "built", (double)s_build_ms, s_nc, s_ninst,
               (unsigned)(s_level_bytes / 1024));
    }
    /* won: build the next level while the fireworks run */
    if(v->won && v->level + 1 < RR_LEVEL_COUNT && s_pre.state == PRE_IDLE) pre_start(v->level + 1);
    const rr_level_config_t * cfg = &rr_levels[v->level];
    const theme_t * th = s_th;
    rr_bot_view_t bv;
    game_get_bot_view(&bv);

    float t = v->anim_ms / 1000.0f;
    float dt = s_cam.t < 0 ? 1.0f / 60 : clampf(t - s_cam.t, 0, 0.1f), k60 = dt * 60;
    s_cam.t = t;
    s_nn = s_na = 0;
    events(v, &bv);

    /* the camera, as render3d.js render() */
    float rx = v->rob.x, ry = -v->rob.y, vx = v->rob.vx, vy = v->rob.vy, speed = sqrtf(vx * vx + vy * vy);
    float lead = 230 + clampf(vx * 15, -160, 340);
    s_cam.lead += (lead - s_cam.lead) * (1 - expf(-dt * 2.2f));
    float tx = rx + s_cam.lead, ty = ry;
    if(s_cam.snap || fabsf(tx - s_cam.x) > 1500) {
        s_cam.x = tx;
        s_cam.y = ty;
        s_cam.snap = false;
    }
    else {
        s_cam.x += (tx - s_cam.x) * (1 - expf(-dt * 6));
        s_cam.y += (ty - s_cam.y) * (1 - expf(-dt * (ty < s_cam.y ? 7 : 4)));
    }
    s_cam.shake *= expf(-dt * 7);
    float shx = s_cam.shake * sinf(t * 71), shy = s_cam.shake * sinf(t * 53 + 1.3f);
    float aspect = (float)w / (float)h, th_ = tanf(FOV * PI / 360);
    float cam_d = fmaxf(1400, 440 / (th_ * aspect));
    float zoom = 1 + clampf(speed / 25, 0, 1) * 0.08f;
    v3 eye = V(s_cam.x - 250 + shx, s_cam.y + 210 + shy, cam_d * zoom), at = V(s_cam.x + 70 + shx * 0.5f, s_cam.y - 60 + shy * 0.5f, 0);
    v3 cs, cu, cf;

    sceGuDrawBufferList(GU_PSM_8888, (void *)fb_off, fb_stride);
    sceGuDepthBuffer((void *)s_depth_off, 512);
    sceGuOffset(2048 - w / 2, 2048 - h / 2);
    sceGuViewport(2048, 2048, w, h);
    sceGuScissor(0, 0, w, h);
    sceGuDisable(GU_BLEND);
    sceGuDisable(GU_TEXTURE_2D);
    sceGuDisable(GU_COLOR_TEST);
    sceGuClearDepth(0);
    sceGuClear(GU_DEPTH_BUFFER_BIT);

    ScePspFMatrix4 proj, view, ident;
    perspective(&proj, FOV, aspect, NEAR, FAR);
    look_at(&view, eye, at, &cs, &cu, &cf);
    memset(&ident, 0, sizeof(ident));
    ident.x.x = ident.y.y = ident.z.z = ident.w.w = 1;
    s_pc.eye = eye, s_pc.s = cs, s_pc.u = cu, s_pc.f = cf;
    s_pc.k = (float)h / (2 * th_), s_pc.w = (float)w, s_pc.h = (float)h;
    s_pc.za = (FAR + NEAR) / (NEAR - FAR), s_pc.zb = 2 * FAR * NEAR / (NEAR - FAR);

    /* the sky: the dome's gradient (top / horizon by the view direction's
     * height, mixed in linear light), drawn in 2D bands */
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDisable(GU_LIGHTING);
    sceGuDisable(GU_FOG);
    sceGuShadeModel(GU_SMOOTH);
    {
        rgb top = lin(cfg->sky_color1), hor = lin(cfg->sky_color2), bot = scalec(hor, th->no_sea ? 0.5f : 0.85f);
        const int bands = 16;
        cv_t * sv = sceGuGetMemory((size_t)(bands + 1) * 2 * sizeof(cv_t));
        for(int i = 0; i <= bands; i++) {
            float sy = (float)h * (float)i / bands, ndc = 1 - 2 * sy / (float)h;
            v3 d = norm(add(cf, mul(cu, ndc * th_)));
            rgb c = d.y > 0 ? lerpc(hor, top, sstep(0, 0.5f, d.y)) : lerpc(hor, bot, sstep(0, -0.35f, d.y));
            unsigned gc = ge_lin(c);
            sv[i * 2] = (cv_t){ gc, 0, sy, 0 };
            sv[i * 2 + 1] = (cv_t){ gc, (float)w, sy, 0 };
        }
        sceGuDrawArray(GU_TRIANGLE_STRIP, CFMT, (bands + 1) * 2, NULL, sv);
        s_cnt.calls++;
    }
    /* stars: 2.4 px points at 19000, not attenuated, opacity 0.9 */
    if(th->stars) {
        cv_t * sv = sceGuGetMemory(SN * 2 * sizeof(cv_t));
        int m = 0;
        for(int i = 0; i < SN; i++) {
            v3 d = s_star[i];
            float wz = dot(d, cf);
            if(wz < 0.05f) continue;
            float x = (float)w / 2 + dot(d, cs) * s_pc.k / wz, y = (float)h / 2 - dot(d, cu) * s_pc.k / wz;
            if(x < 0 || y < 0 || x >= (float)w || y >= (float)h) continue;
            sv[m * 2] = (cv_t){ 0xE6FFFFFFu, x, y, 0 };
            sv[m * 2 + 1] = (cv_t){ 0xE6FFFFFFu, x + 1, y + 1, 0 };
            m++;
        }
        if(m) {
            blend_norm();
            sceGuDrawArray(GU_SPRITES, CFMT, m * 2, NULL, sv);
            sceGuDisable(GU_BLEND);
            s_cnt.calls++;
        }
    }

    sceGuSetMatrix(GU_PROJECTION, &proj);
    sceGuSetMatrix(GU_VIEW, &view);
    sceGuSetMatrix(GU_MODEL, &ident);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuDepthRange(65535, 0);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuDepthMask(GU_FALSE); /* GU_FALSE = writes on */
    sceGuEnable(GU_CLIP_PLANES);
    sceGuDisable(GU_CULL_FACE);
    /* fog over the view depth (three's Fog) */
    s_fog_n = (cam_d + 500) * th->fog0, s_fog_f = (cam_d + 5600) * th->fog1, s_fogc = ge_hex(cfg->sky_color2);
    fog_black(false);
    /* the light; vertex colours are the material */
    sceGuLightMode(GU_SINGLE_COLOR);
    ScePspFVector3 lup = { 0, 1, 0 }, lsun = { -0.42f, 0.78f, 0.46f };
    sceGuEnable(GU_LIGHT0);
    sceGuLight(0, GU_DIRECTIONAL, GU_DIFFUSE, &lup);
    sceGuEnable(GU_LIGHT1);
    sceGuLight(1, GU_DIRECTIONAL, GU_DIFFUSE, &lsun);
    sceGuDisable(GU_LIGHT2);
    sceGuDisable(GU_LIGHT3);
    lights_default();
    sceGuModelColor(0, 0xFFFFFFFF, 0xFFFFFFFF, 0);
    sceGuColorMaterial(GU_AMBIENT | GU_DIFFUSE);
    sceGuShadeModel(GU_FLAT);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexWrap(GU_REPEAT, GU_REPEAT);
    sceGuTexScale(1, 1);
    sceGuTexOffset(0, 0);

    /* space: the moons, planets and the black hole, far behind, no fog */
    ScePspFMatrix4 m;
    m3 R;
    if(th->celestial) {
        fog_on(false);
        R = euler(0, 0, 0);
        sceGuShadeModel(GU_SMOOTH);
        for(int i = 0; i < CEL_N; i++) {
            float k = s_cel_scale[i];
            mat_trs(&m, add(V(s_cam.x * 0.96f, s_cam.y * 0.9f, 0), s_cel_pos[i]), &R, V(k, k, k));
            draw_fig(&s_cel[i], &m, NULL, &s_cnt.props);
        }
        sceGuShadeModel(GU_FLAT);
    }
    fog_on(true);

    /* what is in view, by x: the frustum's half width grows with depth */
    float half_w = th_ * aspect;
#define CX(Z_) (eye.x + (at.x - eye.x) * (eye.z - (Z_)) / eye.z)
#define IN_VIEW(X_, Z_, R_) (fabsf((X_) - CX(Z_)) < (eye.z - (Z_)) * half_w * 1.15f + (R_) + 300)
#define COLS(Z_, I0, I1)                                                    \
    do {                                                                    \
        float reach_ = (eye.z - (Z_)) * half_w * 1.15f + 400, cx_ = CX(Z_); \
        I0 = 0, I1 = s_nc - 1;                                              \
        while(I0 < s_nc - 1 && s_cx[I0 + 1] < cx_ - reach_) I0++;           \
        while(I1 > 0 && s_cx[I1 - 1] > cx_ + reach_) I1--;                  \
    } while(0)

    /* terrain: per band only the columns in view; lit and textured, then
     * the glowing parts of the emissive map added on top (same triangles,
     * depth equal) */
    sceGuSetMatrix(GU_MODEL, &ident);
    set_lit(true);
    int r0[NR - 1], r1[NR - 1], q0, q1;
    tex(s_tex_base, TEX, TEX, GU_TFX_MODULATE, GU_TCC_RGB);
    for(int j = 0; j < NR - 1; j++) {
        r0[j] = r1[j] = 0;
        if(s_rows[j].n == 0) continue;
        COLS(ZR[j + 1], r0[j], r1[j]);
        draw_tstrip_range(s_rows[j].v, s_nc, r0[j], r1[j], &s_cnt.terrain);
    }
    COLS(-75, q0, q1);
    draw_tstrip_range(s_road.v, s_nc, q0, q1, &s_cnt.terrain);
    if(s_glow && th->emis) {
        set_lit(false);
        tex(s_tex_glow, TEX, TEX, GU_TFX_REPLACE, GU_TCC_RGB);
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_ADD, GU_FIX, GU_FIX, 0xFFFFFFFF, 0xFFFFFFFF);
        sceGuDepthFunc(GU_EQUAL);
        sceGuDepthMask(GU_TRUE);
        fog_black(true);
        for(int j = 0; j < NR - 1; j++)
            if(s_rows[j].n) draw_tstrip_range(s_rows[j].v, s_nc, r0[j], r1[j], &s_cnt.terrain);
        draw_tstrip_range(s_road.v, s_nc, q0, q1, &s_cnt.terrain);
        fog_black(false);
        sceGuDepthFunc(GU_GEQUAL);
        sceGuDepthMask(GU_FALSE);
        sceGuDisable(GU_BLEND);
        set_lit(true);
    }
    /* the cut face, with its strata texture, smooth from light to dark */
    COLS(ZR[0], q0, q1);
    tex(s_tex_face, FACE_W, FACE_H, GU_TFX_MODULATE, GU_TCC_RGB);
    sceGuShadeModel(GU_SMOOTH);
    draw_tstrip_range(s_face.v, s_nc, q0, q1, &s_cnt.terrain);
    sceGuShadeModel(GU_FLAT);
    sceGuDisable(GU_TEXTURE_2D);
    /* the kerbs */
    COLS(-75, q0, q1);
    set_lit(false);
    draw_strip_range(&s_kerb[0], q0, q1, &s_cnt.terrain);
    draw_strip_range(&s_kerb[1], q0, q1, &s_cnt.terrain);
    /* the sea follows the camera in x: glowing (unlit), lit with a glow,
     * or the cyber grid */
    if(s_sea.n) {
        ScePspFMatrix4 sm = ident;
        sm.w.x = s_cam.x;
        sceGuSetMatrix(GU_MODEL, &sm);
        if(th->sea_grid) {
            tex(s_tex_seagrid, 64, 64, GU_TFX_REPLACE, GU_TCC_RGB);
            set_lit(false);
        }
        else if(th->sea_glow >= 1) set_lit(false);
        else {
            /* Lambert with an emissive of sea x glow x 0.6, added in linear light */
            rgb s = lin(th->sea), l = scalec(s, 0.6f);
            float e = th->sea_glow * 0.6f;
            set_lit(true);
            sceGuModelColor(ge_f(L2S(l.r + s.r * e) - L2S(l.r), L2S(l.g + s.g * e) - L2S(l.g), L2S(l.b + s.b * e) - L2S(l.b)), 0xFFFFFFFF, 0xFFFFFFFF, 0);
        }
        for(int zi = 0; zi < 6; zi++) draw_tstrip_range(s_sea.v + zi * 26, 13, 0, 12, &s_cnt.terrain);
        sceGuModelColor(0, 0xFFFFFFFF, 0xFFFFFFFF, 0);
        sceGuDisable(GU_TEXTURE_2D);
        sceGuSetMatrix(GU_MODEL, &ident);
    }

    /* props */
    sceGuShadeModel(GU_SMOOTH); /* flat normals per face already */
    {
        int per_spec[7] = { 0 };
        bool fog = true;
        for(int i = 0; i < s_ninst; i++) {
            const inst_t * in = &s_inst[i];
            if((float)per_spec[in->spec]++ >= (float)s_spec_count[in->spec] * s_prop_share) continue; /* Q.props */
            if(!IN_VIEW(in->x, in->z, in->size)) continue;
            if(in->far == fog) {
                fog = !in->far;
                fog_on(fog);
            }
            rgb tint;
            if(in->tint >= 0) tint = hex_rgb(th->props[in->spec].tint[(int)in->tint]);
            draw_fig(&s_pfig[in->spec], &in->m, in->tint >= 0 ? &tint : NULL, &s_cnt.props);
            s_cnt.props_drawn++;
        }
        if(!fog) fog_on(true);
    }

    bool alive = !v->over || v->won;
    /* the contact shadows */
    sceGuSetMatrix(GU_MODEL, &ident);
    set_lit(false);
    blend_norm();
    sceGuDepthMask(GU_TRUE);
    if(alive && v->rob_visible) blob(v->rob.x, v->rob.y + v->rob.radius, 30 * (float)v->rob.radius / 30, 0.34f);
    for(int i = 0; i < rr_obstacle_count; i++)
        if(IN_VIEW(rr_obstacles[i].x, 0, 60)) blob(rr_obstacles[i].x + 30, rr_obstacles[i].y + 60, 30, 0.3f);
    for(int i = 0; i < rr_mine_count; i++)
        if(IN_VIEW(rr_mines[i].x, 0, 60)) blob(rr_mines[i].x, rr_mines[i].y + 30, 24, 0.3f);
    for(int i = 0; i < rr_saucer_count; i++)
        if(IN_VIEW(rr_saucers[i].x, 0, 60)) blob(rr_saucers[i].x, rr_saucers[i].y + 14, 40, 0.3f);
    for(int i = 0; i < rr_julian_count; i++)
        if(IN_VIEW(rr_julians[i].x, 0, 120)) blob(rr_julians[i].x + 50, rr_julians[i].y + 127, 60, 0.32f);
    sceGuDepthMask(GU_FALSE);
    sceGuDisable(GU_BLEND);

    /* monsters */
    for(int i = 0; i < rr_obstacle_count; i++) {
        const rr_obstacle_t * o = &rr_obstacles[i];
        if(!IN_VIEW(o->x, 0, 60)) continue;
        float s = 1 + sinf(t * 3.1f + (float)i * 1.7f) * 0.05f;
        R = euler(0, sinf(t * 1.3f + (float)i) * 0.25f, 0);
        mat_trs(&m, V(o->x + 30, -(o->y + 60) + 30 * s, 0), &R, V(1 + (1 - s) * 0.6f, s, 1 + (1 - s) * 0.6f));
        draw_fig(&s_monster, &m, NULL, &s_cnt.figs);
    }
    /* mines, their lights pulsing red, and their glow */
    for(int i = 0; i < rr_mine_count; i++) {
        const rr_mine_t * o = &rr_mines[i];
        float a = sinf(v->anim_ms / 300 + o->pulse) * 0.3f + 0.7f;
        pt(true, o->x, -o->y, 16, lc(1, 0.0043f, 0.0043f), 120, a * 0.5f);
        if(!IN_VIEW(o->x, 0, 60)) continue;
        R = euler(0, t * 0.6f + (float)i, 0);
        mat_trs(&m, V(o->x, -o->y, 0), &R, V(1, 1, 1));
        sceGuSetMatrix(GU_MODEL, &m);
        set_lit(true);
        draw_mesh(&s_mine.solid, GU_TRIANGLES, &s_cnt.figs);
        emissive_begin(lc(a, a * 0.04f, a * 0.04f));
        draw_mesh(&s_mine.glow, GU_TRIANGLES, &s_cnt.figs);
        emissive_end();
    }
    /* UFOs, their lights pulsing */
    {
        float pu = sinf(v->anim_ms / 200) * 0.3f + 0.7f;
        rgb ptint = { L2S(pu), L2S(pu), L2S(pu) };
        for(int i = 0; i < rr_saucer_count; i++) {
            const rr_saucer_t * o = &rr_saucers[i];
            if(!IN_VIEW(o->x, 0, 60)) continue;
            R = euler(0, t * 1.6f + (float)i, -o->vx * 0.07f);
            mat_trs(&m, V(o->x, -o->y + sinf(t * 2 + o->phase) * 3, 0), &R, V(1, 1, 1));
            const fig_t * f = s_ufo_full ? &s_ufo : &s_ufo_low;
            fig_t solid = { f->solid, { 0 } }, glow = { { 0 }, f->glow };
            draw_fig(&solid, &m, NULL, &s_cnt.figs);
            draw_fig(&glow, &m, &ptint, &s_cnt.figs);
        }
    }
    /* Julians, with their label */
    for(int i = 0; i < rr_julian_count; i++) {
        const rr_julian_t * o = &rr_julians[i];
        if(!IN_VIEW(o->x, 0, 120)) continue;
        float s = 1 + clampf(-o->vy * 0.008f, -0.1f, 0.14f);
        R = euler(0, -0.35f, 0);
        mat_trs(&m, V(o->x + 50, -(o->y + 60), 0), &R, V(1 / sqrtf(s), s, 1 / sqrtf(s)));
        draw_fig(&s_julian, &m, NULL, &s_cnt.figs);
    }
    /* checkpoints: red, green once reached (Lambert with an emissive) */
    R = euler(0, 0, 0);
    for(int i = 0; i < rr_checkpoint_count && i < 5; i++) {
        const rr_checkpoint_t * o = &rr_checkpoints[i];
        if(o->activated) pt(true, o->x + 4, -(o->y + 50), 10, hx(0x30FF50), 150, 0.4f);
        if(!IN_VIEW(o->x, 0, 80)) continue;
        mat_trs(&m, V(o->x, -(o->y + 100), 0), &R, V(1, 1, 1));
        sceGuSetMatrix(GU_MODEL, &m);
        set_lit(true);
        sceGuColorMaterial(0);
        unsigned c = o->activated ? 0xFF00FF00u : 0xFF0000FFu;
        sceGuModelColor(o->activated ? 0xFF008800u : 0xFF000055u, c, c, 0);
        draw_mesh(&s_cp.solid, GU_TRIANGLES, &s_cnt.figs);
        sceGuModelColor(0, 0xFFFFFFFF, 0xFFFFFFFF, 0);
        sceGuColorMaterial(GU_AMBIENT | GU_DIFFUSE);
    }
    /* the finish gate and its banner */
    bool gate = IN_VIEW(s_finish, 0, 200);
    float gy = -game_terrain_height(s_finish);
    if(gate) {
        mat_trs(&m, V(s_finish, gy, 0), &R, V(1, 1, 1));
        draw_fig(&s_gate, &m, NULL, &s_cnt.figs);
        sceGuSetMatrix(GU_MODEL, &ident);
        set_lit(false);
        tex(s_tex_finish, 256, 64, GU_TFX_REPLACE, GU_TCC_RGB);
        sceGuTexWrap(GU_CLAMP, GU_CLAMP);
        quad(V(s_finish, gy + 365, 0), V(0, 0, 92), V(0, 23, 0), 0xFFFFFFFFu);
        sceGuDisable(GU_TEXTURE_2D);
    }
    /* Rob: squashed by charging and landing, stretched by jumps; hops on a win */
    s_ev.land *= expf(-dt * 9);
    s_ev.stretch *= expf(-dt * 6);
    float hop = 0;
    if(v->won) {
        s_ev.win_t += dt;
        hop = fabsf(sinf(s_ev.win_t * 5)) * 26;
    }
    else s_ev.win_t = 0;
    float ch = v->charging ? v->charge_power : -1;
    float gx = rx, gyr = ry + hop;
    if(alive && v->rob_visible) {
        float sxz = 1, sy = 1, sq = s_ev.land;
        if(ch >= 0) {
            sy = 1 - 0.28f * ch;
            sxz = 1 + 0.2f * ch;
            gx += sinf(t * 70) * ch * 1.6f;
            gyr -= 30 * 0.28f * ch;
        }
        sy *= (1 - sq) * (1 + s_ev.stretch * 0.25f);
        sxz *= (1 + sq * 0.6f) * (1 - s_ev.stretch * 0.1f);
        if(sq > 0.01f) gyr -= 30 * sq;
        R = euler(0, 0, -v->rob.rotation - (v->won ? s_ev.win_t * 4 : 0));
        float k = (float)v->rob.radius / 30.0f, sv3[3] = { sxz * k, sy * k, sxz * k };
        /* M = T x S(squash) x R x k */
        m.x = (ScePspFVector4){ R.m[0][0] * sv3[0], R.m[1][0] * sv3[1], R.m[2][0] * sv3[2], 0 };
        m.y = (ScePspFVector4){ R.m[0][1] * sv3[0], R.m[1][1] * sv3[1], R.m[2][1] * sv3[2], 0 };
        m.z = (ScePspFVector4){ R.m[0][2] * sv3[0], R.m[1][2] * sv3[1], R.m[2][2] * sv3[2], 0 };
        m.w = (ScePspFVector4){ gx, gyr, 0, 1 };
        draw_fig(&s_rob, &m, NULL, &s_cnt.rob);
    }

    /* the see-through things, depth tested, not written: labels, the gate's
     * curtain, the beam, the charge ring */
    sceGuSetMatrix(GU_MODEL, &ident);
    sceGuDepthMask(GU_TRUE);
    set_lit(false);
    blend_norm();
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    for(int i = 0; i < rr_julian_count; i++) {
        const rr_julian_t * o = &rr_julians[i];
        if(!IN_VIEW(o->x, 0, 120)) continue;
        tex(s_tex_julian, 128, 32, GU_TFX_MODULATE, GU_TCC_RGBA);
        quad(V(o->x + 50, -(o->y + 60) + 96, 0), V(50, 0, 0), V(0, 12.5f, 0), 0xFFFFFFFFu);
    }
    for(int i = 0; i < rr_checkpoint_count && i < 5; i++) {
        const rr_checkpoint_t * o = &rr_checkpoints[i];
        if(!IN_VIEW(o->x, 0, 80)) continue;
        tex(s_tex_cp[i], 64, 32, GU_TFX_MODULATE, GU_TCC_RGBA);
        quad(V(o->x + 30, -(o->y + 100) + 118, 2), V(20, 0, 0), V(0, 10, 0), 0xFFFFFFFFu);
    }
    sceGuDisable(GU_TEXTURE_2D);
    sceGuTexWrap(GU_REPEAT, GU_REPEAT);
    blend_add();
    fog_black(true);
    if(gate) { /* the gold curtain: additive, 0.2 */
        sceGuBlendFunc(GU_ADD, GU_FIX, GU_FIX, 0xFFFFFFFF, 0xFFFFFFFF);
        quad(V(s_finish, gy + 172, 0), V(0, 0, 92), V(0, 170, 0), sc(0.2f, 0.169f, 0) | 0xFF000000u);
    }
    /* the UFO beam: a cone of 20 segments, cyan, additive 0.34 */
    if(rr_beam_active && rr_beam_saucer_index >= 0 && rr_beam_saucer_index < rr_saucer_count) {
        const rr_saucer_t * o = &rr_saucers[rr_beam_saucer_index];
        float bw = 50 + rr_beam_progress * 0.5f, top = -(o->y + 20), bot = -(o->y + 300);
        const int BS = 20;
        vtx_t * bv2 = sceGuGetMemory((size_t)(BS + 1) * 2 * sizeof(vtx_t));
        unsigned c = sc(0, 0.34f, 0.34f) | 0xFF000000u;
        for(int i = 0; i <= BS; i++) {
            float a = (float)i / BS * TAU, cx = cosf(a), sy2 = sinf(a);
            bv2[i * 2] = (vtx_t){ c, 0, 1, 0, o->x + cx * 20, top, sy2 * 20 };
            bv2[i * 2 + 1] = (vtx_t){ c, 0, 1, 0, o->x + cx * bw, bot, sy2 * bw };
        }
        sceGuBlendFunc(GU_ADD, GU_FIX, GU_FIX, 0xFFFFFFFF, 0xFFFFFFFF);
        sceGuDrawArray(GU_TRIANGLE_STRIP, FMT3D, (BS + 1) * 2, NULL, bv2);
        s_cnt.calls++;
        s_cnt.tris += BS * 2;
        for(int i = 0; i < 16; i++) {
            float a = fmodf(t * 1.3f + (float)i * 0.0719f, 1);
            pt(true, o->x + sinf((float)i * 12.9898f) * 26 * (1 + a), top - a * 280, cosf((float)i * 4.1f) * 26, hx(0x00FFFF), 16, 1 - a);
        }
    }
    /* the charge ring: hsl(ch / 3, 1, 0.5), additive 0.85 */
    if(ch >= 0 && alive) {
        rgb hc = hsl(ch / 3, 1, 0.5f);
        R = euler(0, 0, t * 3);
        float k = 1 + ch * 0.9f + sinf(t * 20) * 0.04f;
        mat_trs(&m, V(gx, gyr, 0), &R, V(k, k, k));
        sceGuSetMatrix(GU_MODEL, &m);
        sceGuBlendFunc(GU_ADD, GU_FIX, GU_FIX, 0xFFFFFFFF, 0xFFFFFFFF);
        emissive_begin(sc(hc.r * 0.85f, hc.g * 0.85f, hc.b * 0.85f));
        draw_mesh(&s_ring.glow, GU_TRIANGLES, &s_cnt.figs);
        emissive_end();
        set_lit(false);
        sceGuSetMatrix(GU_MODEL, &ident);
    }
    fog_black(false);
    sceGuDisable(GU_BLEND);

    /* the game's particles: fireballs, the explosion, confetti, fireworks */
    for(int i = 0; i < rr_fireball_count; i++) {
        const rr_fireball_t * o = &rr_fireballs[i];
        float x = o->x, y = -o->y;
        pt(true, x, y, 0, lc(1, 0.133f * 0.6f, 0), 15 * 6.5f, o->life * 0.75f);
        pt(false, x, y, 2, hx(0xFFFF00), 15 * 2, o->life);
        pt(false, x - 3, y, 4, hx(0xFF4500), 15 * 1.4f, o->life);
    }
    if(v->explosion)
        for(int i = 0; i < RR_EXPLOSION_MAX; i++) {
            const rr_particle_t * o = &v->explosion[i];
            if(o->life <= 0) continue;
            uint32_t c = hx(o->color & 0xFFFFFF);
            float s = (float)((i * 37) % 80) - 40;
            pt(false, o->x, -o->y, s * (1 - o->life), c, o->size * 3.2f, o->life);
            pt(true, o->x, -o->y, s * (1 - o->life), c, o->size * 9, o->life * 0.5f);
        }
    if(v->confetti)
        for(int i = 0; i < RR_CONFETTI_MAX; i++) {
            const rr_confetti_t * o = &v->confetti[i];
            if(o->alive) pt(false, o->x, -o->y, (float)((i * 53) % 120) - 60, hx(o->color & 0xFFFFFF), o->size * 3, 1);
        }
    if(v->fireworks)
        for(int i = 0; i < RR_FIREWORK_MAX; i++) {
            const rr_particle_t * o = &v->fireworks[i];
            if(o->life > 0) pt(true, o->x, -o->y, -260, hx(o->color & 0xFFFFFF), o->size * 9, o->life);
        }
    /* Rob's effects: the jetpack flame and its smoke, the charge glow, dust,
     * the speed glow */
    if(alive && v->rob_visible) {
        float ca = cosf(-v->rob.rotation), sa = sinf(-v->rob.rotation), jx = rx + ca * 30.5f + sa * 6.5f, jy = ry + sa * 30.5f - ca * 6.5f;
        pt(true, jx, jy, 27, hx(0xFF4500), 16, 0.8f);
        s_ev.smoke -= dt;
        if(s_ev.smoke <= 0) {
            s_ev.smoke = 0.09f;
            spawn(jx, jy, 26, (fr() - 0.5f) * 0.5f, 0.8f + fr() * 0.5f, 0, 1.3f, 7, hx(0xc8c8c8), 0, false, 9);
        }
        if(ch >= 0) pt(true, rx, ry, 10, lc(1 - ch, ch, 0.1f), 130 + 110 * ch, 0.35f + 0.3f * ch);
        if(bv.on_ground && fabsf(vx) > 5) {
            s_ev.dust -= dt * fabsf(vx);
            if(s_ev.dust <= 0) {
                s_ev.dust = 0.9f;
                spawn(rx - 10, ry - 28, (fr() - 0.5f) * 40, -vx * 0.15f, 0.6f + fr(), fr() - 0.5f, 0.6f, 12, hx(th->dust), 0.02f, false, 22);
            }
        }
        if(speed > 13) pt(true, rx - vx * 1.5f, ry + vy * 1.5f, 0, lc(1, 0.85f, 0.4f), 70, 0.25f);
    }
    if(s_ev.flash > 0.01f) {
        pt(true, s_ev.fx_x, s_ev.fx_y, 30, lc(1, 0.8f, 0.5f), 900 * s_ev.flash, s_ev.flash);
        s_ev.flash *= expf(-dt * 7);
    }
    for(int i = 0; i < FN; i++) {
        if(s_fx[i].life <= 0) continue;
        s_fx[i].life -= dt;
        float a = s_fx[i].life / s_fx[i].ttl;
        if(a <= 0) continue;
        s_fx[i].vy -= s_fx[i].grav * k60;
        s_fx[i].x += s_fx[i].vx * k60;
        s_fx[i].y += s_fx[i].vy * k60;
        s_fx[i].z += s_fx[i].vz * k60;
        pt(s_fx[i].add, s_fx[i].x, s_fx[i].y, s_fx[i].z, s_fx[i].c, s_fx[i].size + s_fx[i].grow * (1 - a), s_fx[i].add ? a : a * 0.75f);
    }
    /* the sun's glow, far along the sun's direction */
    {
        v3 sd = norm(V(-0.42f, 0.78f, 0.46f));
        pt(true, eye.x + sd.x * 17000, eye.y + sd.y * 17000, eye.z + sd.z * 17000, hx(th->sun_c), th->celestial ? 5200 : 3000, 1);
    }
    weather(fmodf(t, 10000), V(s_cam.x, s_cam.y + 150, -250));
    /* points: normal first, then additive (render orders 5-7) */
    sceGuDisable(GU_FOG);
    sceGuDisable(GU_LIGHTING);
    sceGuDepthMask(GU_TRUE);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    sceGuShadeModel(GU_FLAT);
    flush_points(s_pw, s_nw, s_th->part.add, s_th->part.sq ? s_tex_bar : s_tex_wx);
    flush_points(s_pn, s_nn, false, s_tex_disc);
    flush_points(s_pa, s_na, true, s_tex_soft);

    /* back to what psp_present expects */
    sceGuSetMatrix(GU_MODEL, &ident);
    set_lit(false);
    sceGuDisable(GU_BLEND);
    sceGuDisable(GU_FOG);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDisable(GU_CLIP_PLANES);
    sceGuShadeModel(GU_SMOOTH);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexMode(GU_PSM_8888, 0, 0, 0);
    sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
    sceGuTexFilter(GU_NEAREST, GU_NEAREST);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
#undef IN_VIEW
#undef CX
#undef COLS
    sceGuDepthMask(GU_TRUE);

    /* the log, every ~2 s */
    s_cnt.cpu_us = (int)((rr_prof_now() - t_cpu) / 1000);
    s_sum.tris += s_cnt.tris;
    s_sum.calls += s_cnt.calls;
    s_sum.terrain += s_cnt.terrain;
    s_sum.props += s_cnt.props;
    s_sum.figs += s_cnt.figs;
    s_sum.rob += s_cnt.rob;
    s_sum.props_drawn += s_cnt.props_drawn;
    s_sum.parts += s_cnt.parts;
    s_sum.cpu_us += s_cnt.cpu_us;
    if(++s_frames >= 120) {
        int f = s_frames;
        printf("psp3d: %d triangles a frame (terrain %d, props %d of %d drawn: %d, figures %d, Rob %d), %d points, %d draw calls, cpu %.2f ms, list %d KB, meshes %u KB\n",
               s_sum.tris / f, s_sum.terrain / f, s_sum.props_drawn / f, s_ninst, s_sum.props / f, s_sum.figs / f, s_sum.rob / f, s_sum.parts / f,
               s_sum.calls / f, (double)s_sum.cpu_us / f / 1000, sceGuCheckList() / 1024, (unsigned)(s_mesh_bytes / 1024));
        memset(&s_sum, 0, sizeof(s_sum));
        s_frames = 0;
    }
}
