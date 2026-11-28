/*
 * The rendered look's Rob, drawn live by the PSP's GE (its 3D chip) instead
 * of blitted from the prerendered sheet (art-3d/rob-3d.png, 64 turns,
 * 1024 x 1024: 4 MB to decode, more than the PSP's heap had to spare).
 *
 * The model is the one the sheet was rendered from (makeRob()), rebuilt here in
 * triangles: the glossy black helmet, the cloth cowl under it, the yellow
 * lenses with their red cross-hairs, the gold grin with its teeth, the
 * grille at the chin, the cigarette with its ember. Units as there: the
 * ball's radius is 1, x right, y up, z towards the viewer. The light is the
 * studio's (render.js addLights): the sun from the upper left, a cool rim
 * light from behind on the right, a sky / ground fill. The GE lights per
 * vertex (no shadows, no environment reflections), so it is close to the
 * sheet, not the same.
 *
 * Rob is drawn twice his size into a small target in VRAM and drawn from
 * there at his size with bilinear filtering: every pixel the average of
 * four, which smooths his outline (the GE has no anti-aliasing of its own).
 * The smoke and the ember's glow are soft sprites drawn after him, in 2D.
 */
#include "psp_rob3d.h"

#include <math.h>
#include <pspge.h>
#include <pspgu.h>
#include <pspgum.h>
#include <pspkernel.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------- building the model ---------------- */

typedef struct {
    float nx, ny, nz;
    float x, y, z;
} vtx_t;

typedef struct {
    vtx_t * v;
    int n, cap;
    unsigned diffuse, specular, emissive;
    float power;
} part_t;

typedef struct { float x, y, z; } v3;

static v3 add(v3 a, v3 b) { return (v3){ a.x + b.x, a.y + b.y, a.z + b.z }; }
static v3 sub(v3 a, v3 b) { return (v3){ a.x - b.x, a.y - b.y, a.z - b.z }; }
static v3 mul(v3 a, float s) { return (v3){ a.x * s, a.y * s, a.z * s }; }
static float dot(v3 a, v3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static v3 cross(v3 a, v3 b) { return (v3){ a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
static v3 norm(v3 a)
{
    float l = sqrtf(dot(a, a));
    return l > 1e-9f ? mul(a, 1.0f / l) : (v3){ 0, 0, 1 };
}

/* An orientation: the local x, y, z axes in model space. */
typedef struct { v3 x, y, z; } basis_t;
static const basis_t IDENT = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
static v3 apply(const basis_t * b, v3 p) { return add(add(mul(b->x, p.x), mul(b->y, p.y)), mul(b->z, p.z)); }

/* three.js Object3D.lookAt for an object at p looking at 3p: local z along p */
static basis_t facing(v3 p)
{
    basis_t b;
    b.z = norm(p);
    b.x = norm(cross((v3){ 0, 1, 0 }, b.z));
    b.y = cross(b.z, b.x);
    return b;
}

#define U (1.0f / 30.0f) /* one unit of the original's 2D picture */

/* the 2D picture's (x, y) (y down) on the ball's front, lifted a little */
static v3 face(float x, float y, float lift)
{
    float X = x * U, Y = -y * U, Z = sqrtf(fmaxf(0.0f, 1.0f - X * X - Y * Y));
    return mul((v3){ X, Y, Z }, 1.0f + lift);
}

static void push(part_t * p, v3 pos, v3 n)
{
    if(p->n == p->cap) {
        p->cap = p->cap ? p->cap * 2 : 256;
        p->v = realloc(p->v, sizeof(vtx_t) * (size_t)p->cap);
    }
    p->v[p->n++] = (vtx_t){ n.x, n.y, n.z, pos.x, pos.y, pos.z };
}

/* A (nu+1) x (nv+1) grid of positions, each with a point it faces away
 * from (for the normal's sign); normals from the neighbours. */
typedef struct {
    int nu, nv;
    v3 * pos, * ref;
} grid_t;

static grid_t grid_new(int nu, int nv)
{
    grid_t g = { nu, nv, NULL, NULL };
    g.pos = malloc(sizeof(v3) * (size_t)((nu + 1) * (nv + 1)));
    g.ref = malloc(sizeof(v3) * (size_t)((nu + 1) * (nv + 1)));
    return g;
}

#define AT(g, i, j) ((j) * ((g)->nu + 1) + (i))

static void grid_emit(part_t * p, grid_t * g, bool wrap_u)
{
    int nu = g->nu, nv = g->nv;
    v3 * n = malloc(sizeof(v3) * (size_t)((nu + 1) * (nv + 1)));
    for(int j = 0; j <= nv; j++) {
        for(int i = 0; i <= nu; i++) {
            int i0 = i > 0 ? i - 1 : (wrap_u ? nu - 1 : 0), i1 = i < nu ? i + 1 : (wrap_u ? 1 : nu);
            int j0 = j > 0 ? j - 1 : 0, j1 = j < nv ? j + 1 : nv;
            v3 du = sub(g->pos[AT(g, i1, j)], g->pos[AT(g, i0, j)]);
            v3 dv = sub(g->pos[AT(g, i, j1)], g->pos[AT(g, i, j0)]);
            v3 c = cross(du, dv);
            if(dot(c, c) < 1e-14f) c = sub(g->pos[AT(g, i, j)], g->ref[AT(g, i, j)]); /* a pole */
            c = norm(c);
            if(dot(c, sub(g->pos[AT(g, i, j)], g->ref[AT(g, i, j)])) < 0) c = mul(c, -1.0f);
            n[AT(g, i, j)] = c;
        }
    }
    for(int j = 0; j < nv; j++) {
        for(int i = 0; i < nu; i++) {
            int a = AT(g, i, j), b = AT(g, i + 1, j), c = AT(g, i, j + 1), d = AT(g, i + 1, j + 1);
            push(p, g->pos[a], n[a]); push(p, g->pos[c], n[c]); push(p, g->pos[b], n[b]);
            push(p, g->pos[b], n[b]); push(p, g->pos[c], n[c]); push(p, g->pos[d], n[d]);
        }
    }
    free(n);
    free(g->pos);
    free(g->ref);
}

/* an ellipsoid of radii r at c, turned by b */
static void ellipsoid(part_t * p, v3 c, v3 r, const basis_t * b, int nu, int nv)
{
    grid_t g = grid_new(nu, nv);
    for(int j = 0; j <= nv; j++) {
        float v = (float)M_PI * (float)j / (float)nv;
        for(int i = 0; i <= nu; i++) {
            float u = 2.0f * (float)M_PI * (float)i / (float)nu;
            v3 l = { sinf(v) * cosf(u) * r.x, cosf(v) * r.y, sinf(v) * sinf(u) * r.z };
            g.pos[AT(&g, i, j)] = add(c, apply(b, l));
            g.ref[AT(&g, i, j)] = c;
        }
    }
    grid_emit(p, &g, true);
}

/* a box of size s at c, turned by b (flat faces) */
static void box(part_t * p, v3 c, v3 s, const basis_t * b)
{
    static const int F[6][3] = { { 0, 1, 2 }, { 0, 2, 1 }, { 1, 2, 0 }, { 1, 0, 2 }, { 2, 0, 1 }, { 2, 1, 0 } };
    (void)F;
    v3 ax[3] = { b->x, b->y, b->z };
    float h[3] = { s.x * 0.5f, s.y * 0.5f, s.z * 0.5f };
    for(int k = 0; k < 3; k++) {
        int k1 = (k + 1) % 3, k2 = (k + 2) % 3;
        for(int sg = -1; sg <= 1; sg += 2) {
            v3 n = mul(ax[k], (float)sg);
            v3 fc = add(c, mul(ax[k], h[k] * (float)sg));
            v3 e1 = mul(ax[k1], h[k1]), e2 = mul(ax[k2], h[k2]);
            v3 q[4] = { sub(sub(fc, e1), e2), add(sub(fc, e2), e1), add(add(fc, e1), e2), sub(add(fc, e2), e1) };
            push(p, q[0], n); push(p, q[1], n); push(p, q[2], n);
            push(p, q[0], n); push(p, q[2], n); push(p, q[3], n);
        }
    }
}

/* a tube of radius r along the points (open ends) */
static void tube(part_t * p, const v3 * pts, int n, float r, int segs)
{
    grid_t g = grid_new(segs, n - 1);
    for(int j = 0; j < n; j++) {
        v3 t = norm(sub(pts[j < n - 1 ? j + 1 : j], pts[j > 0 ? j - 1 : j]));
        v3 any = fabsf(t.y) < 0.9f ? (v3){ 0, 1, 0 } : (v3){ 1, 0, 0 };
        v3 a = norm(cross(t, any)), b = cross(t, a);
        for(int i = 0; i <= segs; i++) {
            float u = 2.0f * (float)M_PI * (float)i / (float)segs;
            g.pos[AT(&g, i, j)] = add(pts[j], add(mul(a, cosf(u) * r), mul(b, sinf(u) * r)));
            g.ref[AT(&g, i, j)] = pts[j];
        }
    }
    grid_emit(p, &g, true);
}

enum { P_COWL, P_HELMET, P_LENS, P_RED, P_PUPIL, P_GOLD, P_TEETH, P_PLATE, P_RIB, P_PAPER, P_FILTER, P_EMBER, P_COUNT };
static part_t s_parts[P_COUNT];

/* GE colours are 0xAABBGGRR */
static unsigned abgr(unsigned rgb)
{
    return 0xFF000000u | (rgb & 0xFF) << 16 | (rgb & 0xFF00) | (rgb >> 16 & 0xFF);
}

static void material(int k, unsigned diffuse, unsigned specular, float power, unsigned emissive)
{
    s_parts[k].diffuse = abgr(diffuse);
    s_parts[k].specular = abgr(specular);
    s_parts[k].emissive = abgr(emissive);
    s_parts[k].power = power;
}

static void build(void)
{
    /* the cowl: a lathe of the original's cape outline round the bottom of
     * the ball, soft folds strongest towards the rim (render.js) */
    {
        enum { M = 31, SEG = 48 };
        float pr[M], py[M];
        for(int k = 0; k < M; k++) {
            float d = 45.0f - 1.5f * (float)k;
            float t = fminf(1.0f, fmaxf(0.0f, (d - 26.0f) / 19.0f)), s = t * t * (3.0f - 2.0f * t);
            float r = 0.992f + (35.0f * U + 0.01f - 0.992f) * (1.0f - s);
            pr[k] = fmaxf(sinf(d * (float)M_PI / 180.0f) * r, 1e-4f);
            py[k] = -cosf(d * (float)M_PI / 180.0f) * r;
        }
        grid_t g = grid_new(SEG, M - 1);
        for(int j = 0; j < M; j++) {
            for(int i = 0; i <= SEG; i++) {
                float ph = 2.0f * (float)M_PI * (float)i / (float)SEG;
                v3 c = { pr[j] * sinf(ph), py[j], pr[j] * cosf(ph) };
                float a = atan2f(c.z, c.x), rim = sqrtf(c.x * c.x + c.z * c.z) / 0.72f;
                c = mul(c, 1.0f + rim * rim * (0.012f * sinf(a * 11.0f) + 0.007f * sinf(a * 23.0f + 1.0f)));
                g.pos[AT(&g, i, j)] = c;
                g.ref[AT(&g, i, j)] = (v3){ 0, c.y + 0.5f, 0 }; /* outwards and down */
            }
        }
        grid_emit(&s_parts[P_COWL], &g, true);
    }
    ellipsoid(&s_parts[P_HELMET], (v3){ 0, 0, 0 }, (v3){ 1, 1, 1 }, &IDENT, 32, 20);

    /* eyes: a yellow lens, a red cross-hair over it, a black pupil */
    for(int e = -1; e <= 1; e += 2) {
        float x = 8.0f * (float)e;
        v3 p = face(x, -5.0f, -0.02f);
        basis_t b = facing(p);
        ellipsoid(&s_parts[P_LENS], p, (v3){ 5 * U, 5 * U, 5 * U * 0.45f }, &b, 16, 10);
        v3 q = face(x, -5.0f, 0.075f);
        b = facing(q);
        box(&s_parts[P_RED], q, (v3){ 4.4f * U, 0.9f * U, 0.6f * U }, &b);
        box(&s_parts[P_RED], q, (v3){ 0.9f * U, 4.4f * U, 0.6f * U }, &b);
        ellipsoid(&s_parts[P_PUPIL], add(q, mul(b.z, 0.3f * U)), (v3){ 1.9f * U, 1.9f * U, 1.9f * U * 0.4f }, &b, 10, 6);
    }
    /* the grin, gold, and the teeth in it */
    {
        v3 grin[17];
        for(int i = 0; i <= 16; i++) {
            float a = 0.1f + ((float)M_PI - 0.2f) * (float)i / 16.0f;
            grin[i] = face(12.0f * cosf(a), 3.0f + 12.0f * sinf(a), 0.02f);
        }
        tube(&s_parts[P_GOLD], grin, 17, 1.1f * U, 8);
        for(int i = -8; i <= 8; i += 4) {
            v3 p = face((float)i + 1.5f, 10.0f, 0.005f);
            basis_t b = facing(p);
            box(&s_parts[P_TEETH], p, (v3){ 3 * U, 4 * U, 1.4f * U }, &b);
        }
    }
    /* the breathing apparatus at the chin: a plate formed to the ball with
     * rounded edges, its ribs standing on it */
    {
        enum { NX = 22, NY = 9 };
        grid_t g = grid_new(NX, NY);
        for(int j = 0; j <= NY; j++) {
            for(int i = 0; i <= NX; i++) {
                float fx = (float)i / NX, fy = (float)j / NY;
                float e = fminf(fminf(fx * 20.0f, (1.0f - fx) * 20.0f), fminf(fy * 7.0f, (1.0f - fy) * 7.0f)) / 1.4f;
                float t = fminf(1.0f, e), lift = 0.006f + 0.058f * sqrtf(t * (2.0f - t));
                g.pos[AT(&g, i, j)] = face(-10.8f + fx * 21.6f, 14.2f + fy * 8.6f, lift);
                g.ref[AT(&g, i, j)] = (v3){ 0, 0, 0 };
            }
        }
        grid_emit(&s_parts[P_PLATE], &g, false);
        for(int i = -8; i <= 8; i += 4) {
            v3 pts[7];
            for(int k = 0; k <= 6; k++) pts[k] = face((float)i, 16.0f + (float)k * 5.0f / 6.0f, 0.066f);
            tube(&s_parts[P_RIB], pts, 7, 0.65f * U, 6);
        }
    }
    /* the cigarette, sticking out to the right; its group sits at
     * (12u, -6.5u, 0.62) */
    {
        v3 o = { 12 * U, -6.5f * U, 0.62f };
        v3 paper[2] = { o, add(o, (v3){ 18 * U, 0, 0 }) };
        tube(&s_parts[P_PAPER], paper, 2, 1.6f * U, 12);
        v3 filter[2] = { o, add(o, (v3){ 5 * U, 0, 0 }) };
        tube(&s_parts[P_FILTER], filter, 2, 1.65f * U, 12);
        ellipsoid(&s_parts[P_EMBER], add(o, (v3){ 18.5f * U, 0, 0 }), (v3){ 2.2f * U * 0.7f, 2.2f * U, 2.2f * U }, &IDENT, 10, 6);
    }

    /* materials: render.js's colours; gloss as specular power */
    material(P_COWL, 0x101012, 0x2a2a36, 6, 0);
    material(P_HELMET, 0x161618, 0xc8c8c8, 24, 0);
    material(P_LENS, 0xffd700, 0xffffff, 40, 0x8c6500);
    material(P_RED, 0xff1a10, 0x606060, 16, 0x4d0000);
    material(P_PUPIL, 0x050505, 0xa0a0a0, 30, 0);
    material(P_GOLD, 0x8a6a10, 0xffe080, 20, 0x201800);
    material(P_TEETH, 0xfaf8f0, 0x808080, 20, 0);
    material(P_PLATE, 0x2a2a2c, 0xa0a0a0, 16, 0);
    material(P_RIB, 0x7a7a80, 0xe0e0e0, 20, 0);
    material(P_PAPER, 0xf6f4ee, 0x303030, 8, 0);
    material(P_FILTER, 0xd89a48, 0x303030, 8, 0);
    material(P_EMBER, 0xff4500, 0x000000, 1, 0xff3000);
    for(int k = 0; k < P_COUNT; k++) sceKernelDcacheWritebackRange(s_parts[k].v, sizeof(vtx_t) * (unsigned)s_parts[k].n);
}

/* ---------------- the smoke's soft puff ---------------- */

#define PUFF 32
static uint32_t __attribute__((aligned(16))) s_puff[PUFF * PUFF];

static void build_puff(void)
{
    /* render.js: a radial gradient, alpha 1 at the centre, .45 halfway, 0 at the edge */
    for(int y = 0; y < PUFF; y++) {
        for(int x = 0; x < PUFF; x++) {
            float dx = ((float)x + 0.5f) / (PUFF / 2) - 1.0f, dy = ((float)y + 0.5f) / (PUFF / 2) - 1.0f;
            float d = sqrtf(dx * dx + dy * dy), a = d < 0.5f ? 1.0f - d * 1.1f : fmaxf(0.0f, 0.45f * (1.0f - d) / 0.5f);
            s_puff[y * PUFF + x] = (uint32_t)(a * 255.0f + 0.5f) << 24 | 0xFFFFFFu;
        }
    }
    sceKernelDcacheWritebackRange(s_puff, sizeof(s_puff));
}

/* ---------------- per frame ---------------- */

#define TGT 128 /* the render target, TGT x TGT, Rob at twice his size */

static uint8_t * s_vram;
static uint32_t s_tgt_off, s_z_off; /* offsets in VRAM */
static bool s_ready, s_want;
static float s_x, s_y, s_r, s_rot;
static bool s_preview;
static float s_preview_rot;

void psp_rob3d_init(void * vram_base, uint32_t free_off)
{
    s_vram = vram_base;
    s_tgt_off = free_off;
    s_z_off = free_off + TGT * TGT * 4;
    build();
    build_puff();
    FILE * f = fopen("psp_rob_preview.txt", "r");
    if(f) {
        fclose(f);
        s_preview = true;
    }
    s_ready = true;
}

void psp_rob3d_set(float x, float y, float radius, float rotation)
{
    s_x = x;
    s_y = y;
    s_r = radius;
    s_rot = rotation;
    s_want = true;
}

void psp_rob3d_clear(void)
{
    s_want = false;
}

typedef struct {
    float u, v;
    unsigned color;
    float x, y, z;
} tv_t;

static void sprite(float u0, float v0, float u1, float v1, float x0, float y0, float x1, float y1, unsigned color)
{
    tv_t * v = sceGuGetMemory(2 * sizeof(tv_t));
    v[0] = (tv_t){ u0, v0, color, x0, y0, 0 };
    v[1] = (tv_t){ u1, v1, color, x1, y1, 0 };
    sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D, 2, NULL, v);
}

/* One Rob at (x, y), radius r pixels, drawn ss times his size into the
 * target and shrunk back (ss 2: smoothed outline; 1: the preview). */
static void draw_one(float x, float y, float r, float rot, float ss,
                     uint32_t fb_off, int fb_stride, int screen_w, int screen_h)
{
    float s_x = x, s_y = y, s_r = r, s_rot = rot; /* shadow the globals */
    const float scale = ss * s_r;                   /* target pixels per model unit */
    const float half = (float)TGT * 0.5f / scale;   /* the target's half width in units */

    /* 1. Rob into the target, lit, depth-tested */
    sceGuDrawBufferList(GU_PSM_8888, (void *)s_tgt_off, TGT);
    sceGuDepthBuffer((void *)s_z_off, TGT);
    sceGuOffset(2048 - TGT / 2, 2048 - TGT / 2);
    sceGuViewport(2048, 2048, TGT, TGT);
    sceGuScissor(0, 0, TGT, TGT);
    sceGuDisable(GU_BLEND);
    sceGuDisable(GU_TEXTURE_2D);
    sceGuClearColor(0);
    sceGuClearDepth(0);
    sceGuClearStencil(0);
    sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT | GU_STENCIL_BUFFER_BIT);
    /* The GE writes a pixel's alpha only through the stencil (in 8888 the
     * alpha byte is the stencil): every pixel Rob covers gets 0xFF. */
    sceGuEnable(GU_STENCIL_TEST);
    sceGuStencilFunc(GU_ALWAYS, 0xFF, 0xFF);
    sceGuStencilOp(GU_KEEP, GU_KEEP, GU_REPLACE);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuDepthRange(65535, 0);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuDepthMask(GU_FALSE);
    sceGuDisable(GU_CULL_FACE);
    sceGuShadeModel(GU_SMOOTH);

    sceGumMatrixMode(GU_PROJECTION);
    sceGumLoadIdentity();
    sceGumOrtho(-half, half, -half, half, -4.0f, 4.0f);
    sceGumMatrixMode(GU_VIEW);
    sceGumLoadIdentity();
    sceGumMatrixMode(GU_MODEL);
    sceGumLoadIdentity();
    ScePspFVector3 rz = { 0, 0, -s_rot }; /* the game turns clockwise, y down */
    sceGumRotateXYZ(&rz);

    /* the studio's light (render.js addLights) */
    sceGuEnable(GU_LIGHTING);
    sceGuLightMode(GU_SEPARATE_SPECULAR_COLOR);
    ScePspFVector3 sun = { -0.55f, 0.75f, 0.6f }, rim = { 0.67f, 0.33f, -0.67f }, ground = { 0, -1, 0.2f };
    sceGuEnable(GU_LIGHT0);
    sceGuLight(0, GU_DIRECTIONAL, GU_DIFFUSE_AND_SPECULAR, &sun);
    sceGuLightColor(0, GU_DIFFUSE, 0xFFD6F1FF);
    sceGuLightColor(0, GU_SPECULAR, 0xFFFFFFFF);
    sceGuEnable(GU_LIGHT1);
    sceGuLight(1, GU_DIRECTIONAL, GU_DIFFUSE_AND_SPECULAR, &rim);
    sceGuLightColor(1, GU_DIFFUSE, 0xFFFFD4A8);
    sceGuLightColor(1, GU_SPECULAR, 0xFFFFD4A8);
    sceGuEnable(GU_LIGHT2);
    sceGuLight(2, GU_DIRECTIONAL, GU_DIFFUSE, &ground);
    sceGuLightColor(2, GU_DIFFUSE, 0xFF324A5A); /* the hemisphere's ground colour */
    sceGuDisable(GU_LIGHT3);
    sceGuAmbient(0xFF5A5048);                   /* the sky's fill, sky blue */

    for(int k = 0; k < P_COUNT; k++) {
        const part_t * p = &s_parts[k];
        if(p->n == 0) continue;
        sceGuColorMaterial(0);
        sceGuModelColor(p->emissive, p->diffuse, p->diffuse, p->specular);
        sceGuSpecular(p->power);
        sceGuAmbientColor(p->diffuse);
        sceGumDrawArray(GU_TRIANGLES, GU_NORMAL_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_3D, p->n, NULL, p->v);
    }
    sceGuDisable(GU_LIGHTING);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDisable(GU_STENCIL_TEST);

    /* 2. the target onto the frame at Rob's size, averaged 2 x 2;
     * its colours are premultiplied (cleared to transparent black) */
    sceGuDrawBufferList(GU_PSM_8888, (void *)fb_off, fb_stride);
    sceGuOffset(2048 - screen_w / 2, 2048 - screen_h / 2);
    sceGuViewport(2048, 2048, screen_w, screen_h);
    sceGuScissor(0, 0, screen_w, screen_h);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuEnable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_FIX, GU_ONE_MINUS_SRC_ALPHA, 0xFFFFFFFF, 0);
    sceGuTexMode(GU_PSM_8888, 0, 0, 0);
    sceGuTexImage(0, TGT, TGT, TGT, s_vram + s_tgt_off);
    sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexFlush();
    float hs = (float)TGT * 0.5f / ss;
    sprite(0, 0, TGT, TGT, s_x - hs, s_y - hs, s_x + hs, s_y + hs, 0xFFFFFFFF);

    /* 3. the ember's glow and the smoke: soft puffs that turn with Rob */
    sceGuTexImage(0, PUFF, PUFF, PUFF, s_puff);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    sceGuTexFlush();
    float c = cosf(-s_rot), s = sinf(-s_rot);
#define AT_ROB(lx, ly, sx, sy) do { float X = (lx) * c - (ly) * s, Y = (lx) * s + (ly) * c; sx = s_x + X * s_r; sy = s_y - Y * s_r; } while(0)
    float gx, gy;
    AT_ROB(12 * U + 18.5f * U, -6.5f * U, gx, gy);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_FIX, 0, 0xFFFFFFFF); /* additive */
    float gr = 6.0f * U * s_r;
    sprite(0, 0, PUFF, PUFF, gx - gr, gy - gr, gx + gr, gy + gr, 0x992060FFu); /* 0xff6020 at .6 */
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    for(int i = 0; i < 5; i++) {
        float o = 0.5f + (float)i * 0.5f, px, py;
        AT_ROB((30.0f + o * 8.0f) * U, -(6.5f - o * 12.0f) * U, px, py);
        float pr = (3.0f + o * 2.0f) * 2.4f * U * 0.5f * s_r;
        unsigned a = (unsigned)((0.8f - (float)i * 0.12f) * 255.0f); /* render.js: .6 - .1i, but its puffs are lit white */
        sprite(0, 0, PUFF, PUFF, px - pr, py - pr, px + pr, py + pr, a << 24 | 0xF4F4F4u);
    }
#undef AT_ROB
    /* back to what psp_present expects */
    sceGuTexFilter(GU_NEAREST, GU_NEAREST);
    sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
}

void psp_rob3d_draw(uint32_t fb_off, int fb_stride, int screen_w, int screen_h)
{
    if(!s_ready) return;
    if(s_want && s_r > 0.5f) draw_one(s_x, s_y, s_r, s_rot, 2.0f, fb_off, fb_stride, screen_w, screen_h);
    if(s_preview) {
        /* psp_rob3d_init found psp_rob_preview.txt: a large Rob to look at,
         * turning slowly, on the right */
        /* s_preview_rot stays 0 for now: the upright pose */
        draw_one(400.0f, 150.0f, 30.0f, s_preview_rot, 1.0f, fb_off, fb_stride, screen_w, screen_h);
    }
}
