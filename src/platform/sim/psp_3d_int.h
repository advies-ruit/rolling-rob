#ifndef ROLLING_ROB_PSP_3D_INT_H
#define ROLLING_ROB_PSP_3D_INT_H

/* Shared between psp_3d.c (the scene, drawing) and psp_3d_models.c (models
 * and textures, built once or per level). See psp_3d.h. */

#include <math.h>
#include <psptypes.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PI 3.14159265f
#define TAU 6.2831853f

typedef struct { float x, y, z; } v3;
static inline v3 V(float x, float y, float z) { return (v3){ x, y, z }; }
static inline v3 add(v3 a, v3 b) { return V(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline v3 sub(v3 a, v3 b) { return V(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline v3 mul(v3 a, float s) { return V(a.x * s, a.y * s, a.z * s); }
static inline float dot(v3 a, v3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline v3 cross(v3 a, v3 b) { return V(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static inline v3 norm(v3 a)
{
    float l = sqrtf(dot(a, a));
    return l > 1e-12f ? mul(a, 1.0f / l) : V(0, 1, 0);
}
static inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static inline float sstep(float a, float b, float x)
{
    x = clampf((x - a) / (b - a), 0, 1);
    return x * x * (3 - 2 * x);
}

typedef struct { float m[3][3]; } m3; /* rows */
m3 euler(float x, float y, float z);  /* three.js order XYZ */
v3 rot(const m3 * r, v3 p);
void mat_trs(ScePspFMatrix4 * o, v3 p, const m3 * r, v3 s);

/* render3d.js mulberry32 / value noise */
extern uint32_t s_mb;
float mulberry(void);
float vnoise(float x, float y, int seed);
float fbm(float x, float y, int seed);

typedef struct { float r, g, b; } rgb;
float s2l(float c);
float l2s(float c);
rgb lin(uint32_t hex); /* THREE.Color(hex): linear */
rgb hsl(float h, float s, float l);
static inline rgb lerpc(rgb a, rgb b, float t) { return (rgb){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t }; }
static inline rgb scalec(rgb a, float s) { return (rgb){ a.r * s, a.g * s, a.b * s }; }
unsigned to_u8(float v);
uint32_t ge_lin(rgb c);       /* linear -> ABGR (sRGB) */
uint32_t ge_hex(uint32_t hex); /* 0xRRGGBB -> ABGR */
uint32_t ge_f(float r, float g, float b);

typedef struct {
    uint32_t c;
    float nx, ny, nz;
    float x, y, z;
} vtx_t;
#define FMT3D (GU_COLOR_8888 | GU_NORMAL_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_3D)
typedef struct {
    vtx_t * v;
    int n, cap;
} mesh_t;
typedef struct {
    float u, v;
    uint32_t c;
    float nx, ny, nz;
    float x, y, z;
} tvtx_t;
#define FMT3DT (GU_TEXTURE_32BITF | FMT3D)
typedef struct {
    tvtx_t * v;
    int n, cap;
} tmesh_t;
typedef struct { mesh_t solid, glow; } fig_t;

extern size_t s_mesh_bytes;
void mesh_push(mesh_t * m, uint32_t c, v3 n, v3 p);
void mesh_free(mesh_t * m);
void mesh_done(mesh_t * m);
void tmesh_push(tmesh_t * m, float u, float v, uint32_t c, v3 n, v3 p);
void tmesh_free(tmesh_t * m);
void fig_free(fig_t * f);

/* models (psp_3d_models.c) */
extern fig_t s_rob, s_mine, s_ufo, s_ufo_low, s_julian, s_gate, s_cp, s_ring;
void build_models(void);
void build_monster(fig_t * f, int type);
/* a colour argument: 0 = not given (the builder's default) */
#define ARG(hex) (0x1000000u | (hex))
enum {
    P_PINE, P_BUSH, P_ROCK, P_CACTUS, P_MESA, P_DEADTREE, P_SPIRE, P_PEAK, P_JUNGLETREE, P_FERN, P_MOONROCK, P_BEACON,
    P_ASTEROID, P_LOLLIPOP, P_CANDYCANE, P_GUMDROP, P_TOWER, P_PYRAMID, P_BONES, P_FLAME, P_CRYSTAL, P_ARCH, P_CLOUD,
};
void build_prop(fig_t * f, int kind, const uint32_t arg[3]);
float prop_radius(int kind);
/* space: moons, ringed planets, the black hole; placed in celestial space */
#define CEL_N 6
extern fig_t s_cel[CEL_N];
extern v3 s_cel_pos[CEL_N];
extern float s_cel_scale[CEL_N];
void build_celestial(void);

/* textures */
#define TEX 128
/* base and glow: TEX x TEX each (glow written only if emissive); kind: see TEX_* */
void build_ground_textures(uint32_t * base, uint32_t * glow, int kind, bool emissive, rgb emis);
enum { TEX_GRASS, TEX_SAND, TEX_SNOW, TEX_CRACKS, TEX_CRATERS, TEX_STRIPES, TEX_GRID, TEX_SPARKLE };
#define FACE_W 256
#define FACE_H 128
void build_face_texture(uint32_t * face, uint32_t ground_hex); /* FACE_W x FACE_H */
#define SPR 32
extern uint32_t s_tex_soft[SPR * SPR], s_tex_disc[SPR * SPR], s_tex_bar[SPR * SPR];
extern uint32_t s_tex_finish[256 * 64], s_tex_julian[128 * 32], s_tex_cp[5][64 * 32];
void build_sprite_textures(void);
void build_label_textures(void); /* needs LVGL (fonts) */

#endif
