/*
 * The 3D prototype's models and textures (see psp_3d.h): render3d.js's
 * figure builders and canvas textures, rebuilt in C.
 *
 * Primitives as three.js builds them (SphereGeometry, BoxGeometry,
 * CylinderGeometry, ConeGeometry, TorusGeometry, IcosahedronGeometry), non
 * indexed with flat normals (three's flatShading). Each part is placed like
 * Fig.add (position, Euler XYZ rotation or "dir", scale); solid parts are lit,
 * glow parts (MeshBasicMaterial there) are not.
 *
 * The canvas textures are drawn at a quarter (cut face) or half (ground)
 * of their size there; they cover the same world units.
 */
#include <malloc.h>
#include <pspgu.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lvgl.h"
#include "psp_3d_int.h"

/* ---------------- maths, noise, colours ---------------- */

v3 rot(const m3 * r, v3 p)
{
    return V(r->m[0][0] * p.x + r->m[0][1] * p.y + r->m[0][2] * p.z,
             r->m[1][0] * p.x + r->m[1][1] * p.y + r->m[1][2] * p.z,
             r->m[2][0] * p.x + r->m[2][1] * p.y + r->m[2][2] * p.z);
}
m3 euler(float x, float y, float z)
{
    float a = cosf(x), b = sinf(x), c = cosf(y), d = sinf(y), e = cosf(z), f = sinf(z);
    float ae = a * e, af = a * f, be = b * e, bf = b * f;
    m3 r = { { { c * e, -c * f, d }, { af + be * d, ae - bf * d, -b * c }, { bf - ae * d, be + af * d, a * c } } };
    return r;
}
/* the rotation taking +y to dir (Quaternion.setFromUnitVectors) */
static m3 from_up(v3 dir)
{
    dir = norm(dir);
    v3 up = V(0, 1, 0), ax = cross(up, dir);
    float s = sqrtf(dot(ax, ax)), c = dot(up, dir);
    if(s < 1e-6f) return c > 0 ? euler(0, 0, 0) : euler(PI, 0, 0);
    ax = mul(ax, 1.0f / s);
    float t = 1 - c, x = ax.x, y = ax.y, z = ax.z;
    m3 r = { { { t * x * x + c, t * x * y - s * z, t * x * z + s * y },
               { t * x * y + s * z, t * y * y + c, t * y * z - s * x },
               { t * x * z - s * y, t * y * z + s * x, t * z * z + c } } };
    return r;
}
void mat_trs(ScePspFMatrix4 * o, v3 p, const m3 * r, v3 s)
{
    o->x = (ScePspFVector4){ r->m[0][0] * s.x, r->m[1][0] * s.x, r->m[2][0] * s.x, 0 };
    o->y = (ScePspFVector4){ r->m[0][1] * s.y, r->m[1][1] * s.y, r->m[2][1] * s.y, 0 };
    o->z = (ScePspFVector4){ r->m[0][2] * s.z, r->m[1][2] * s.z, r->m[2][2] * s.z, 0 };
    o->w = (ScePspFVector4){ p.x, p.y, p.z, 1 };
}

uint32_t s_mb;
float mulberry(void)
{
    uint32_t a = s_mb += 0x6D2B79F5u;
    uint32_t t = (a ^ (a >> 15)) * (1u | a);
    t = (t + (t ^ (t >> 7)) * (61u | t)) ^ t;
    return (float)((double)(t ^ (t >> 14)) / 4294967296.0);
}
static float h2(int ix, int iy, int seed)
{
    uint32_t n = (uint32_t)ix * 374761393u + (uint32_t)iy * 668265263u + (uint32_t)seed;
    n = (n ^ (n >> 13)) * 1274126177u;
    return (float)((double)(n ^ (n >> 16)) / 4294967296.0);
}
float vnoise(float x, float y, int seed)
{
    float fx0 = floorf(x), fy0 = floorf(y);
    int ix = (int)fx0, iy = (int)fy0;
    float fx = x - fx0, fy = y - fy0;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    float a = h2(ix, iy, seed), b = h2(ix + 1, iy, seed), c = h2(ix, iy + 1, seed), d = h2(ix + 1, iy + 1, seed);
    return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
}
float fbm(float x, float y, int seed)
{
    return vnoise(x, y, seed) * 0.55f + vnoise(x * 2.1f, y * 2.1f, seed + 7) * 0.3f + vnoise(x * 4.3f, y * 4.3f, seed + 13) * 0.15f;
}

float s2l(float c) { return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f); }
float l2s(float c)
{
    c = clampf(c, 0, 1);
    return c <= 0.0031308f ? c * 12.92f : 1.055f * powf(c, 1 / 2.4f) - 0.055f;
}
rgb lin(uint32_t hex) { return (rgb){ s2l((float)(hex >> 16 & 255) / 255), s2l((float)(hex >> 8 & 255) / 255), s2l((float)(hex & 255) / 255) }; }
/* Color.setHSL: the result is in the working (linear) space as it stands */
rgb hsl(float h, float s, float l)
{
    h = h - floorf(h);
    float q = l <= 0.5f ? l * (1 + s) : l + s - l * s, p = 2 * l - q;
    float c[3], t[3] = { h + 1.0f / 3, h, h - 1.0f / 3 };
    for(int i = 0; i < 3; i++) {
        float x = t[i];
        if(x < 0) x += 1;
        if(x > 1) x -= 1;
        c[i] = x < 1.0f / 6 ? p + (q - p) * 6 * x : x < 0.5f ? q : x < 2.0f / 3 ? p + (q - p) * 6 * (2.0f / 3 - x) : p;
    }
    return (rgb){ c[0], c[1], c[2] };
}
unsigned to_u8(float v) { return (unsigned)(clampf(v, 0, 1) * 255.0f + 0.5f); }
uint32_t ge_lin(rgb c) { return 0xFF000000u | to_u8(l2s(c.b)) << 16 | to_u8(l2s(c.g)) << 8 | to_u8(l2s(c.r)); }
uint32_t ge_hex(uint32_t hex) { return 0xFF000000u | (hex & 255) << 16 | (hex & 0xFF00) | (hex >> 16 & 255); }
uint32_t ge_f(float r, float g, float b) { return 0xFF000000u | to_u8(b) << 16 | to_u8(g) << 8 | to_u8(r); }

/* ---------------- meshes ---------------- */

size_t s_mesh_bytes;

void mesh_push(mesh_t * m, uint32_t c, v3 n, v3 p)
{
    if(m->n == m->cap) {
        int cap = m->cap ? m->cap * 2 : 192;
        vtx_t * nv = aligned_alloc(16, ((size_t)cap * sizeof(vtx_t) + 15) & ~(size_t)15);
        if(nv == NULL) return;
        if(m->v) {
            memcpy(nv, m->v, (size_t)m->n * sizeof(vtx_t));
            free(m->v);
        }
        m->v = nv;
        m->cap = cap;
    }
    m->v[m->n++] = (vtx_t){ c, n.x, n.y, n.z, p.x, p.y, p.z };
}
void mesh_free(mesh_t * m)
{
    free(m->v);
    *m = (mesh_t){ 0 };
}
void mesh_done(mesh_t * m) { s_mesh_bytes += (size_t)m->cap * sizeof(vtx_t); }
void tmesh_push(tmesh_t * m, float u, float v, uint32_t c, v3 n, v3 p)
{
    if(m->n == m->cap) {
        int cap = m->cap ? m->cap * 2 : 192;
        tvtx_t * nv = aligned_alloc(16, ((size_t)cap * sizeof(tvtx_t) + 15) & ~(size_t)15);
        if(nv == NULL) return;
        if(m->v) {
            memcpy(nv, m->v, (size_t)m->n * sizeof(tvtx_t));
            free(m->v);
        }
        m->v = nv;
        m->cap = cap;
    }
    m->v[m->n++] = (tvtx_t){ u, v, c, n.x, n.y, n.z, p.x, p.y, p.z };
}
void tmesh_free(tmesh_t * m)
{
    free(m->v);
    *m = (tmesh_t){ 0 };
}

/* A primitive's triangles in its own coordinates, before they go into a
 * figure. Their normals are worked out flat and turned outwards: away from
 * the centre for the convex ones, away from the ring for a torus. */
static v3 * s_tri;
static int s_ntri, s_captri;
static float s_torus_r;

static void tri(v3 a, v3 b, v3 c)
{
    if(s_ntri + 3 > s_captri) {
        s_captri = s_captri ? s_captri * 2 : 1536;
        s_tri = realloc(s_tri, (size_t)s_captri * sizeof(v3));
    }
    s_tri[s_ntri++] = a;
    s_tri[s_ntri++] = b;
    s_tri[s_ntri++] = c;
}

static void p_sphere2(float r, int ws, int hs, float th0, float thl)
{
    s_ntri = 0;
    s_torus_r = 0;
    for(int iy = 0; iy < hs; iy++)
        for(int ix = 0; ix < ws; ix++) {
#define SP(i, j) V(-r * cosf((float)(i) / ws * TAU) * sinf(th0 + (float)(j) / hs * thl), r * cosf(th0 + (float)(j) / hs * thl), \
                   r * sinf((float)(i) / ws * TAU) * sinf(th0 + (float)(j) / hs * thl))
            v3 a = SP(ix + 1, iy), b = SP(ix, iy), c = SP(ix, iy + 1), d = SP(ix + 1, iy + 1);
#undef SP
            if(iy != 0 || th0 > 0) tri(a, b, d);
            if(iy != hs - 1 || th0 + thl < PI - 1e-4f) tri(b, c, d);
        }
}
static void sph(float r, int w, int h) { p_sphere2(r, w, h, 0, PI); }
static void dome(float r, int w, int h) { p_sphere2(r, w, h, 0, PI / 2); }
static void box(float w, float h, float d)
{
    s_ntri = 0;
    s_torus_r = 0;
    float x = w / 2, y = h / 2, z = d / 2;
    v3 c[8];
    for(int i = 0; i < 8; i++) c[i] = V(i & 1 ? x : -x, i & 2 ? y : -y, i & 4 ? z : -z);
    static const int f[6][4] = { { 0, 1, 3, 2 }, { 4, 5, 7, 6 }, { 0, 1, 5, 4 }, { 2, 3, 7, 6 }, { 0, 2, 6, 4 }, { 1, 3, 7, 5 } };
    for(int i = 0; i < 6; i++) {
        tri(c[f[i][0]], c[f[i][1]], c[f[i][2]]);
        tri(c[f[i][0]], c[f[i][2]], c[f[i][3]]);
    }
}
static void cyl(float rt, float rb, float h, int seg)
{
    s_ntri = 0;
    s_torus_r = 0;
    for(int i = 0; i < seg; i++) {
        float a0 = (float)i / seg * TAU, a1 = (float)(i + 1) / seg * TAU;
        v3 t0 = V(rt * sinf(a0), h / 2, rt * cosf(a0)), t1 = V(rt * sinf(a1), h / 2, rt * cosf(a1));
        v3 b0 = V(rb * sinf(a0), -h / 2, rb * cosf(a0)), b1 = V(rb * sinf(a1), -h / 2, rb * cosf(a1));
        if(rt > 0) tri(t0, b0, t1);
        if(rb > 0) tri(b0, b1, t1);
        if(rt > 0) tri(V(0, h / 2, 0), t0, t1);
        if(rb > 0) tri(V(0, -h / 2, 0), b1, b0);
    }
}
static void cone(float r, float h, int seg) { cyl(0, r, h, seg); }
static void tor(float R, float r, int rs, int ts, float arc)
{
    s_ntri = 0;
#define TP(j, i) V((R + r * cosf((float)(j) / rs * TAU)) * cosf((float)(i) / ts * arc), \
                   (R + r * cosf((float)(j) / rs * TAU)) * sinf((float)(i) / ts * arc), r * sinf((float)(j) / rs * TAU))
    for(int j = 1; j <= rs; j++)
        for(int i = 1; i <= ts; i++) {
            v3 a = TP(j, i - 1), b = TP(j - 1, i - 1), c = TP(j - 1, i), d = TP(j, i);
            tri(a, b, d);
            tri(b, c, d);
        }
#undef TP
    s_torus_r = R;
}
static void ico(float r, int detail)
{
    s_ntri = 0;
    s_torus_r = 0;
    const float t = 1.6180340f;
    const float vv[12][3] = { { -1, t, 0 }, { 1, t, 0 }, { -1, -t, 0 }, { 1, -t, 0 }, { 0, -1, t }, { 0, 1, t },
                              { 0, -1, -t }, { 0, 1, -t }, { t, 0, -1 }, { t, 0, 1 }, { -t, 0, -1 }, { -t, 0, 1 } };
    static const unsigned char fi[60] = { 0, 11, 5, 0, 5, 1, 0, 1, 7, 0, 7, 10, 0, 10, 11, 1, 5, 9, 5, 11, 4, 11, 10, 2, 10, 7, 6, 7, 1, 8,
                                          3, 9, 4, 3, 4, 2, 3, 2, 6, 3, 6, 8, 3, 8, 9, 4, 9, 5, 2, 4, 11, 6, 2, 10, 8, 6, 7, 9, 8, 1 };
    int n = detail + 1;
    for(int f = 0; f < 20; f++) {
        v3 a = V(vv[fi[f * 3]][0], vv[fi[f * 3]][1], vv[fi[f * 3]][2]);
        v3 b = V(vv[fi[f * 3 + 1]][0], vv[fi[f * 3 + 1]][1], vv[fi[f * 3 + 1]][2]);
        v3 c = V(vv[fi[f * 3 + 2]][0], vv[fi[f * 3 + 2]][1], vv[fi[f * 3 + 2]][2]);
#define IP(i, j) mul(norm(add(a, add(mul(sub(b, a), (float)(i) / n), mul(sub(c, a), (float)(j) / n)))), r)
        for(int i = 0; i < n; i++)
            for(int j = 0; j < n - i; j++) {
                tri(IP(i, j), IP(i + 1, j), IP(i, j + 1));
                if(i + j < n - 1) tri(IP(i + 1, j), IP(i + 1, j + 1), IP(i, j + 1));
            }
#undef IP
    }
}

typedef struct {
    v3 p, r, s;
    bool dir_on;
    v3 dir;
    bool glow;
} place_t;
#define PL(...) ((place_t){ .s = { 1, 1, 1 }, __VA_ARGS__ })

static void add_part(fig_t * f, uint32_t hex, place_t o)
{
    m3 R = o.dir_on ? from_up(o.dir) : euler(o.r.x, o.r.y, o.r.z);
    mesh_t * m = o.glow ? &f->glow : &f->solid;
    uint32_t c = ge_hex(hex);
    for(int i = 0; i < s_ntri; i += 3) {
        v3 a = s_tri[i], b = s_tri[i + 1], cc = s_tri[i + 2];
        v3 n = cross(sub(b, a), sub(cc, a));
        if(dot(n, n) < 1e-14f) continue;
        v3 g = mul(add(a, add(b, cc)), 1.0f / 3);
        v3 ref = V(0, 0, 0);
        if(s_torus_r > 0) {
            float l = sqrtf(g.x * g.x + g.y * g.y);
            if(l > 1e-6f) ref = V(g.x / l * s_torus_r, g.y / l * s_torus_r, 0);
        }
        if(dot(n, sub(g, ref)) < 0) n = mul(n, -1);
        n = norm(rot(&R, norm(V(n.x / o.s.x, n.y / o.s.y, n.z / o.s.z))));
        v3 q[3] = { a, b, cc };
        for(int k = 0; k < 3; k++) mesh_push(m, c, n, add(o.p, rot(&R, V(q[k].x * o.s.x, q[k].y * o.s.y, q[k].z * o.s.z))));
    }
}
static void fig_scale(fig_t * f, float s)
{
    mesh_t * ms[2] = { &f->solid, &f->glow };
    for(int k = 0; k < 2; k++)
        for(int i = 0; i < ms[k]->n; i++) {
            ms[k]->v[i].x *= s;
            ms[k]->v[i].y *= s;
            ms[k]->v[i].z *= s;
        }
}
static void fig_done(fig_t * f)
{
    mesh_done(&f->solid);
    mesh_done(&f->glow);
}
void fig_free(fig_t * f)
{
    if(f->solid.v) s_mesh_bytes -= (size_t)f->solid.cap * sizeof(vtx_t);
    if(f->glow.v) s_mesh_bytes -= (size_t)f->glow.cap * sizeof(vtx_t);
    mesh_free(&f->solid);
    mesh_free(&f->glow);
}

/* ---------------- characters (render3d.js build*) ---------------- */

fig_t s_rob, s_mine, s_ufo, s_ufo_low, s_julian, s_gate, s_cp, s_ring;

static void on_face(fig_t * f, uint32_t hex, float u, float v, float lift, v3 s, bool glow)
{
    const float R = 30;
    float z = sqrtf(fmaxf(1, R * R - u * u - v * v)), nx = u / R, ny = -v / R, nz = z / R, k = R + lift;
    add_part(f, hex, PL(.p = V(nx * k, ny * k, nz * k), .r = V(atan2f(-ny, nz), asinf(nx), 0), .s = s, .glow = glow));
}

static void build_rob(void)
{
    fig_t * f = &s_rob;
    sph(30, 30, 20);
    add_part(f, 0x1a1a1a, PL());
    tor(30.4f, 1.5f, 6, 40, TAU);
    add_part(f, 0x333333, PL(.r = V(0, PI / 2, 0)));
    sph(2.6f, 6, 5);
    for(int i = 0; i < 6; i++) {
        float a = (float)i * PI / 3 + 0.3f;
        add_part(f, 0x555555, PL(.p = V(cosf(a) * 29.5f, sinf(a) * 29.5f, -6)));
    }
    sph(8, 10, 8);
    on_face(f, 0x444444, -12, -18, -1, V(1, 1, 0.3f), false);
    for(int i = -1; i <= 1; i += 2) {
        sph(5.6f, 12, 8);
        on_face(f, 0xFFD700, 8.5f * i, -5, 0.3f, V(1, 1, 0.4f), true);
        box(6, 0.8f, 0.6f);
        on_face(f, 0xFF0000, 8.5f * i, -5, 2.5f, V(1, 1, 1), true);
        box(0.8f, 6, 0.6f);
        on_face(f, 0xFF0000, 8.5f * i, -5, 2.5f, V(1, 1, 1), true);
        sph(2.3f, 8, 6);
        on_face(f, 0x000000, 8.5f * i, -5, 2.6f, V(1, 1, 0.5f), false);
    }
    tor(12, 1.1f, 5, 16, PI - 0.2f);
    add_part(f, 0xFFD700, PL(.p = V(0, -3, 27.4f), .r = V(0, 0, PI + 0.1f), .glow = true));
    box(3, 4, 1.6f);
    for(int u = -8; u <= 8; u += 4) add_part(f, 0xFFFFFF, PL(.p = V((float)u + 0.5f, -10.5f, 27)));
    cyl(1.7f, 1.7f, 18, 8);
    add_part(f, 0xFFFFFF, PL(.p = V(21, -6.5f, 25.5f), .r = V(0, 0, PI / 2)));
    sph(3, 8, 6);
    add_part(f, 0xFF4500, PL(.p = V(30.5f, -6.5f, 25.5f), .glow = true));
    box(20, 7, 7);
    add_part(f, 0x2a2a2a, PL(.p = V(0, -18.5f, 22.5f)));
    box(1.3f, 5, 1);
    for(int u = -8; u <= 8; u += 4) add_part(f, 0x666666, PL(.p = V((float)u, -18.5f, 26.2f)));
    tor(33, 4.5f, 6, 14, PI / 2);
    add_part(f, 0x050505, PL(.r = V(0, 0, -0.75f * PI), .s = V(1, 1, 2.6f)));
    fig_done(f);
}

static void build_mine(void)
{
    fig_t * f = &s_mine;
    static const float D[8][3] = { { 0, 0, 1 }, { 0, 0, -1 }, { 0.6f, 0.6f, 0.55f }, { -0.6f, 0.6f, 0.55f },
                                   { 0.6f, -0.6f, 0.55f }, { -0.6f, -0.6f, 0.55f }, { 0.6f, 0.6f, -0.55f }, { -0.6f, -0.6f, -0.55f } };
    ico(20, 1);
    add_part(f, 0x333333, PL());
    cone(4.5f, 15, 6);
    for(int k = 0; k < 8; k++) {
        float a = (float)k * PI / 4;
        add_part(f, 0x707070, PL(.p = V(cosf(a) * 25, sinf(a) * 25, 0), .r = V(0, 0, a - PI / 2)));
    }
    for(int k = 0; k < 8; k++) {
        v3 d = norm(V(D[k][0], D[k][1], D[k][2]));
        add_part(f, 0x707070, PL(.p = mul(d, 25), .dir_on = true, .dir = d));
    }
    sph(10, 10, 8);
    add_part(f, 0xFFFFFF, PL(.p = V(0, 0, 13.5f), .s = V(1, 1, 0.75f), .glow = true));
    add_part(f, 0xFFFFFF, PL(.p = V(0, 13.5f, 0), .s = V(1, 0.75f, 1), .glow = true));
    cyl(2.2f, 4, 22, 6);
    add_part(f, 0x222222, PL(.p = V(0, -29, 0)));
    fig_done(f);
}

static void build_ufo(fig_t * f, bool low)
{
    static const uint32_t L[3] = { 0xFF0000, 0x00FF00, 0x0000FF };
    if(low) sph(1, 12, 6);
    else sph(1, 20, 10);
    add_part(f, 0xc4c4cc, PL(.s = V(40, 13, 40)));
    tor(40, 2.6f, low ? 4 : 6, low ? 12 : 28, TAU);
    add_part(f, 0x707078, PL(.r = V(PI / 2, 0, 0)));
    if(low) dome(20, 8, 4);
    else dome(20, 14, 7);
    add_part(f, 0x18c8e0, PL(.p = V(0, 9, 0), .s = V(1, 0.75f, 1)));
    if(low) ico(5, 0);
    else sph(5, 8, 6);
    add_part(f, 0xe8ffff, PL(.p = V(-6, 19, 11), .s = V(1, 0.6f, 0.6f), .glow = true));
    if(low) ico(4.6f, 0);
    else sph(4.6f, 8, 6);
    for(int k = 0; k < 6; k++) {
        float a = (float)k * PI / 3;
        add_part(f, L[k % 3], PL(.p = V(cosf(a) * 27, -8.5f, sinf(a) * 27), .glow = true));
    }
    cyl(1, 1, 8, low ? 4 : 5);
    add_part(f, 0x808080, PL(.p = V(0, 28, 0)));
    if(low) ico(3, 0);
    else sph(3, 8, 6);
    add_part(f, 0xFF0000, PL(.p = V(0, 34, 0), .glow = true));
    fig_done(f);
}

static void build_julian(void)
{
    fig_t * f = &s_julian;
    box(100, 120, 56);
    add_part(f, 0x8B0000, PL());
    box(90, 30, 61);
    for(int y = -40; y <= 40; y += 40) add_part(f, 0x4d0000, PL(.p = V(0, (float)y, 0)));
    for(int i = -1; i <= 1; i += 2) {
        cyl(8, 8, 3, 14);
        add_part(f, 0xFFD700, PL(.p = V(20.0f * i, 40, 31), .r = V(PI / 2, 0, 0), .glow = true));
        cyl(4, 4, 3, 10);
        add_part(f, 0xFF0000, PL(.p = V(20.0f * i, 40, 32.6f), .r = V(PI / 2, 0, 0), .glow = true));
        cone(8, 28, 6);
        add_part(f, 0x3a0000, PL(.p = V(46.0f * i, 71, 0), .r = V(0, 0, -0.45f * i)));
        box(34, 10, 66);
        add_part(f, 0x3a0000, PL(.p = V(26.0f * i, -62, 0)));
        box(14, 52, 22);
        add_part(f, 0x6d0000, PL(.p = V(57.0f * i, 4, 0)));
    }
    tor(15, 1.7f, 5, 14, PI - 0.4f);
    add_part(f, 0x000000, PL(.p = V(0, 20, 31.5f), .r = V(0, 0, PI + 0.2f)));
    cone(3, 5.5f, 4);
    for(int i = -12; i <= 12; i += 6) add_part(f, 0xFFFFFF, PL(.p = V((float)i, 7.5f, 32.5f)));
    fig_done(f);
}

/* buildMonster: the 2D drawing's shapes and colours, x 1.7 */
void build_monster(fig_t * f, int type)
{
    switch(type) {
        case 0: /* slime */
            sph(18, 14, 10);
            add_part(f, 0x4CAF50, PL(.p = V(0, -5, 0), .s = V(1, 0.83f, 0.9f)));
            sph(20, 12, 6);
            add_part(f, 0x3d9a42, PL(.p = V(0, -16.5f, 0), .s = V(1, 0.2f, 0.95f)));
            box(6, 8, 3);
            add_part(f, 0x000000, PL(.p = V(-5, 1, 15)));
            add_part(f, 0x000000, PL(.p = V(5, 1, 15)));
            sph(3, 6, 5);
            add_part(f, 0xb8ffb0, PL(.p = V(-7, 6, 12), .glow = true));
            break;
        case 1: /* cactus */
            cyl(8, 8.5f, 30, 8);
            add_part(f, 0x2E7D32, PL());
            sph(8, 8, 5);
            add_part(f, 0x2E7D32, PL(.p = V(0, 15, 0), .s = V(1, 0.6f, 1)));
            for(int i = -1; i <= 1; i += 2) {
                cyl(4, 4, 8, 6);
                add_part(f, 0x2E7D32, PL(.p = V(10.0f * i, 0, 0), .r = V(0, 0, PI / 2)));
                cyl(4, 4, 10, 6);
                add_part(f, 0x35903a, PL(.p = V(13.5f * i, 4, 0)));
                box(2.4f, 3.4f, 1.5f);
                add_part(f, 0x000000, PL(.p = V(3.2f * i, 7, 7.8f)));
            }
            sph(3, 6, 5);
            add_part(f, 0xff6fae, PL(.p = V(0, 19.5f, 0)));
            break;
        case 2: /* yeti */
            box(20, 25, 16);
            add_part(f, 0xE0E0E0, PL(.p = V(0, -2.5f, 0)));
            box(4, 4, 2);
            add_part(f, 0x000000, PL(.p = V(-6, 6, 8)));
            add_part(f, 0x000000, PL(.p = V(6, 6, 8)));
            box(6, 3, 2);
            add_part(f, 0x555555, PL(.p = V(0, -1.5f, 8)));
            for(int i = -1; i <= 1; i += 2) {
                box(5, 15, 7);
                add_part(f, 0xf4f4f4, PL(.p = V(12.5f * i, -3, 0)));
                cone(3.5f, 6, 4);
                add_part(f, 0xffffff, PL(.p = V(6.0f * i, 13, 0)));
            }
            break;
        case 3: /* lava */
            for(int i = -1; i <= 1; i++) {
                cone(5.5f, 30, 6);
                add_part(f, 0xFF4500, PL(.p = V(10.0f * i, 0, 0), .glow = true));
                cone(3, 18, 5);
                add_part(f, 0xFFD040, PL(.p = V(10.0f * i, -6, 3), .glow = true));
            }
            ico(13, 0);
            add_part(f, 0x2a1a14, PL(.p = V(0, -15, 0), .s = V(1.5f, 0.35f, 1)));
            break;
        case 4: /* plant */
            cyl(4.5f, 5.5f, 20, 6);
            add_part(f, 0x1B5E20, PL(.p = V(0, -5, 0)));
            for(int k = 0; k < 5; k++) {
                tor(15.0f - (float)k * 3, 1.3f, 5, 18, TAU);
                add_part(f, k % 2 ? 0xa00000 : 0xFF0000, PL(.p = V(0, 10, 2 + (float)k * 1.2f)));
            }
            sph(15, 12, 8);
            add_part(f, 0x3a0808, PL(.p = V(0, 10, -2), .s = V(1, 1, 0.3f)));
            for(int i = -1; i <= 1; i += 2) {
                cone(5, 16, 4);
                add_part(f, 0x2e7d32, PL(.p = V(8.0f * i, -9, 0), .r = V(0, 0, -1.1f * i)));
            }
            break;
        case 5: /* alien */
            sph(1, 14, 10);
            add_part(f, 0x00FF00, PL(.p = V(0, 5, 0), .s = V(12, 15, 11)));
            sph(4.2f, 8, 6);
            add_part(f, 0x000000, PL(.p = V(-5, 8, 9.2f), .s = V(1, 1.2f, 0.5f)));
            add_part(f, 0x000000, PL(.p = V(5, 8, 9.2f), .s = V(1, 1.2f, 0.5f)));
            cone(7, 10, 6);
            add_part(f, 0x00c000, PL(.p = V(0, -12, 0)));
            for(int i = -1; i <= 1; i += 2) {
                cyl(0.7f, 0.7f, 8, 4);
                add_part(f, 0x00c000, PL(.p = V(5.0f * i, 21, 0), .r = V(0, 0, -0.3f * i)));
                sph(1.8f, 6, 5);
                add_part(f, 0xc0ff40, PL(.p = V(6.3f * i, 25, 0), .glow = true));
            }
            break;
        case 6: { /* candy */
            static const float dots[6][3] = { { -5, 5, 13.3f }, { 5, -5, 13.3f }, { 9, 8, 9 }, { -10, -6, 9.5f }, { 0, 13, 7 }, { -3, -12, 8.5f } };
            sph(15, 14, 10);
            add_part(f, 0xFF69B4, PL());
            sph(3, 6, 5);
            for(int k = 0; k < 6; k++) add_part(f, 0xFFFFFF, PL(.p = V(dots[k][0], dots[k][1], dots[k][2]), .s = V(1, 1, 0.6f)));
            cyl(1.4f, 1.4f, 6, 5);
            add_part(f, 0xffffff, PL(.p = V(0, -16.5f, 0)));
            for(int i = -1; i <= 1; i += 2) {
                cone(6, 9, 5);
                add_part(f, 0xff9fd0, PL(.p = V(19.0f * i, 0, 0), .r = V(0, 0, PI / 2 * i)));
            }
            break;
        }
        case 7: /* robot */
            box(20, 24, 16);
            add_part(f, 0x607D8B, PL());
            box(5, 5, 2);
            add_part(f, 0x00FFFF, PL(.p = V(-4.5f, 5.5f, 8), .glow = true));
            add_part(f, 0x00FFFF, PL(.p = V(4.5f, 5.5f, 8), .glow = true));
            box(10, 3, 2);
            add_part(f, 0x00FFFF, PL(.p = V(0, -3.5f, 8), .glow = true));
            cyl(0.8f, 0.8f, 6, 4);
            add_part(f, 0x90a4ae, PL(.p = V(0, 15, 0)));
            sph(1.8f, 6, 5);
            add_part(f, 0xff4040, PL(.p = V(0, 18.5f, 0), .glow = true));
            for(int i = -1; i <= 1; i += 2) {
                box(5, 4, 8);
                add_part(f, 0x455A64, PL(.p = V(5.5f * i, -14, 0)));
                box(3, 12, 5);
                add_part(f, 0x78909c, PL(.p = V(11.5f * i, 0, 0)));
            }
            break;
        case 8: /* demon */
            box(20, 20, 16);
            add_part(f, 0x8B0000, PL());
            for(int i = -1; i <= 1; i += 2) {
                cone(4, 7, 5);
                add_part(f, 0xFF0000, PL(.p = V(8.0f * i, 13.5f, 0)));
                box(4, 2.4f, 2);
                add_part(f, 0xFFD700, PL(.p = V(4.5f * i, 3, 8), .r = V(0, 0, 0.35f * i), .glow = true));
                box(5, 6, 8);
                add_part(f, 0x5a0000, PL(.p = V(5.5f * i, -12.5f, 0)));
            }
            box(9, 2, 2);
            add_part(f, 0x000000, PL(.p = V(0, -4.5f, 8)));
            break;
        default: /* crystal */
            cone(10, 20, 6);
            add_part(f, 0x9C27B0, PL(.p = V(0, 5, 0)));
            cyl(10, 3, 10, 6);
            add_part(f, 0x7b1fa2, PL(.p = V(0, -10, 0)));
            cone(4.5f, 10, 5);
            add_part(f, 0xce5fe0, PL(.p = V(8, -6, 4), .r = V(0, 0, -0.6f)));
            sph(1.6f, 5, 4);
            add_part(f, 0xFFFFFF, PL(.p = V(0, 15, 0), .glow = true));
            sph(1.3f, 5, 4);
            add_part(f, 0xFFFFFF, PL(.p = V(-5, -5, 8.7f), .glow = true));
            add_part(f, 0xFFFFFF, PL(.p = V(5, -5, 8.7f), .glow = true));
            break;
    }
    fig_scale(f, 1.7f);
    fig_done(f);
}

static void build_gate(void)
{
    fig_t * f = &s_gate;
    for(int i = -1; i <= 1; i += 2) {
        cyl(7, 9, 400, 8);
        add_part(f, 0xFFD700, PL(.p = V(0, 200, 92.0f * i)));
        sph(13, 10, 8);
        add_part(f, 0xFFD700, PL(.p = V(0, 405, 92.0f * i)));
    }
    fig_done(f);
}

static void build_checkpoint(void)
{
    fig_t * f = &s_cp;
    cyl(4, 4, 100, 8);
    add_part(f, 0xFFFFFF, PL(.p = V(4, 50, 0)));
    s_ntri = 0;
    s_torus_r = 0;
    tri(V(8, 100, 0), V(8, 60, 0), V(60, 80, 0));
    add_part(f, 0xFFFFFF, PL(.p = V(0, 0, 1e-3f)));
    fig_done(f);
}

/* ---------------- scenery props (render3d.js PROP) ---------------- */

#define A(i, def) (arg[i] ? (arg[i] & 0xFFFFFF) : (def))

void build_prop(fig_t * f, int kind, const uint32_t arg[3])
{
    switch(kind) {
        case P_PINE: {
            bool snow = arg[0] != 0;
            uint32_t g0 = snow ? 0x3d7a55 : 0x2f6f33, g1 = snow ? 0xdfeaf2 : 0x35803a, g2 = snow ? 0xf6fbff : 0x3c9142;
            cyl(7, 9, 50, 6);
            add_part(f, 0x5b3a1e, PL(.p = V(0, 25, 0)));
            cone(55, 90, 7);
            add_part(f, g0, PL(.p = V(0, 85, 0)));
            cone(42, 75, 7);
            add_part(f, g1, PL(.p = V(0, 130, 0)));
            cone(28, 60, 7);
            add_part(f, g2, PL(.p = V(0, 172, 0)));
            break;
        }
        case P_BUSH:
            ico(26, 0);
            add_part(f, A(0, 0x3f8a3a), PL(.p = V(0, 14, 0), .s = V(1.3f, 0.8f, 1.1f)));
            ico(18, 0);
            add_part(f, A(1, 0x4a9a40), PL(.p = V(22, 10, 6)));
            break;
        case P_ROCK:
            ico(22, 0);
            add_part(f, A(0, 0x8a8a88), PL(.p = V(0, 8, 0), .s = V(1.4f, 0.8f, 1.1f)));
            ico(12, 0);
            add_part(f, A(0, 0x8a8a88), PL(.p = V(24, 4, 8)));
            break;
        case P_CACTUS: {
            uint32_t c = 0x2f8a3a;
            cyl(11, 12, 110, 7);
            add_part(f, c, PL(.p = V(0, 55, 0)));
            sph(11, 7, 4);
            add_part(f, c, PL(.p = V(0, 110, 0)));
            cyl(7, 7, 26, 6);
            add_part(f, c, PL(.p = V(-22, 60, 0), .r = V(0, 0, PI / 2)));
            cyl(7, 7, 40, 6);
            add_part(f, c, PL(.p = V(-33, 78, 0)));
            cyl(7, 7, 22, 6);
            add_part(f, c, PL(.p = V(20, 44, 0), .r = V(0, 0, PI / 2)));
            cyl(7, 7, 32, 6);
            add_part(f, c, PL(.p = V(30, 58, 0)));
            break;
        }
        case P_MESA:
            cyl(60, 82, 120, 7);
            add_part(f, 0xb5651d, PL(.p = V(0, 60, 0)));
            cyl(40, 58, 50, 7);
            add_part(f, 0xc9772e, PL(.p = V(8, 143, 0)));
            break;
        case P_DEADTREE: {
            uint32_t c = A(0, 0x1c1410);
            cyl(6, 10, 120, 5);
            add_part(f, c, PL(.p = V(0, 60, 0)));
            cyl(3, 5, 60, 4);
            add_part(f, c, PL(.p = V(-22, 112, 0), .r = V(0, 0, 0.8f)));
            cyl(3, 5, 55, 4);
            add_part(f, c, PL(.p = V(22, 95, 0), .r = V(0, 0, -0.9f)));
            cyl(2, 4, 50, 4);
            add_part(f, c, PL(.p = V(8, 142, 0), .r = V(0, 0, -0.3f)));
            break;
        }
        case P_SPIRE: {
            uint32_t c = A(0, 0x2a1c18), g = A(1, 0xff6a00);
            cone(36, 190, 5);
            add_part(f, c, PL(.p = V(0, 95, 0)));
            cone(22, 110, 5);
            add_part(f, c, PL(.p = V(32, 55, 10)));
            ico(8, 0);
            add_part(f, g, PL(.p = V(4, 46, 27), .glow = true));
            ico(5, 0);
            add_part(f, g, PL(.p = V(-10, 88, 19), .glow = true));
            ico(6, 0);
            add_part(f, g, PL(.p = V(34, 30, 26), .glow = true));
            break;
        }
        case P_PEAK:
            cone(760, 900, 6);
            add_part(f, A(0, 0x808080), PL(.p = V(0, 450, 0)));
            if(arg[1]) {
                cone(262, 310, 6);
                add_part(f, arg[1] & 0xFFFFFF, PL(.p = V(0, 748, 0)));
            }
            if(arg[2]) {
                cyl(70, 130, 60, 6);
                add_part(f, arg[2] & 0xFFFFFF, PL(.p = V(0, 880, 0), .glow = true));
            }
            break;
        case P_JUNGLETREE:
            cyl(12, 18, 200, 7);
            add_part(f, 0x4a3320, PL(.p = V(0, 100, 0)));
            ico(80, 1);
            add_part(f, 0x1f6b2a, PL(.p = V(0, 232, 0), .s = V(1.3f, 0.7f, 1.3f)));
            ico(55, 0);
            add_part(f, 0x2b8038, PL(.p = V(52, 200, 20)));
            ico(50, 0);
            add_part(f, 0x267532, PL(.p = V(-56, 206, -10)));
            cyl(2, 2, 90, 4);
            add_part(f, 0x2f6b2a, PL(.p = V(40, 150, 30)));
            cyl(2, 2, 70, 4);
            add_part(f, 0x2f6b2a, PL(.p = V(-30, 160, 40)));
            break;
        case P_FERN:
            cone(7, 46, 4);
            for(int k = 0; k < 6; k++) {
                float a = (float)k * PI / 3;
                add_part(f, A(0, 0x2f8a3a), PL(.p = V(cosf(a) * 14, 14, sinf(a) * 14), .r = V(sinf(a) * 0.9f, 0, -cosf(a) * 0.9f)));
            }
            break;
        case P_MOONROCK:
            ico(30, 0);
            add_part(f, 0x6a6a72, PL(.p = V(0, 10, 0), .s = V(1.3f, 0.7f, 1)));
            tor(46, 8, 5, 10, TAU);
            add_part(f, 0x55555c, PL(.p = V(70, 0, 10), .r = V(PI / 2, 0, 0), .s = V(1, 1, 0.5f)));
            break;
        case P_BEACON:
            cone(10, 80, 4);
            add_part(f, 0x7fd8ff, PL(.p = V(0, 40, 0)));
            cyl(14, 18, 8, 6);
            add_part(f, 0x50505a, PL(.p = V(0, 4, 0)));
            ico(6, 0);
            add_part(f, 0xc8f4ff, PL(.p = V(0, 84, 0), .glow = true));
            break;
        case P_ASTEROID:
            ico(26, 0);
            add_part(f, 0x8B7355, PL(.s = V(1.3f, 0.9f, 1)));
            ico(12, 0);
            add_part(f, 0x654321, PL(.p = V(22, 8, 6)));
            break;
        case P_LOLLIPOP:
            cyl(4, 4, 130, 6);
            add_part(f, 0xffffff, PL(.p = V(0, 65, 0)));
            cyl(42, 42, 10, 18);
            add_part(f, 0xffd0e8, PL(.p = V(0, 150, 0), .r = V(PI / 2, 0, 0)));
            tor(30, 5, 5, 18, TAU);
            add_part(f, 0xff4fa0, PL(.p = V(0, 150, 4)));
            tor(14, 5, 5, 12, TAU);
            add_part(f, 0xff4fa0, PL(.p = V(0, 150, 4)));
            break;
        case P_CANDYCANE:
            cyl(7, 7, 120, 8);
            add_part(f, 0xffffff, PL(.p = V(0, 60, 0)));
            tor(7.4f, 2.2f, 4, 8, TAU);
            for(int k = 0; k < 6; k++) add_part(f, 0xe02040, PL(.p = V(0, 12 + (float)k * 19, 0), .r = V(PI / 2, 0, 0.3f)));
            tor(18, 7, 6, 10, PI);
            add_part(f, 0xffffff, PL(.p = V(18, 120, 0)));
            tor(18, 7.5f, 6, 3, 0.6f);
            add_part(f, 0xe02040, PL(.p = V(18, 120, 0), .r = V(0, 0, 1.2f)));
            break;
        case P_GUMDROP:
            dome(30, 10, 6);
            add_part(f, 0xffffff, PL(.s = V(1, 1.2f, 1)));
            break;
        case P_TOWER:
            box(50, 260, 50);
            add_part(f, 0x12122a, PL(.p = V(0, 130, 0)));
            box(52, 4, 52);
            for(int k = 0; k < 5; k++) add_part(f, k % 2 ? 0xff30d0 : 0x00f0ff, PL(.p = V(0, 40 + (float)k * 50, 0), .glow = true));
            box(3, 260, 3);
            for(int i = -1; i <= 1; i += 2)
                for(int j = -1; j <= 1; j += 2) add_part(f, 0x2040ff, PL(.p = V(25.0f * i, 130, 25.0f * j), .glow = true));
            cyl(1.5f, 1.5f, 50, 4);
            add_part(f, 0x8080a0, PL(.p = V(0, 285, 0)));
            ico(5, 0);
            add_part(f, 0xff3060, PL(.p = V(0, 312, 0), .glow = true));
            break;
        case P_PYRAMID:
            cone(60, 90, 4);
            add_part(f, 0x1a1a3a, PL(.p = V(0, 45, 0)));
            cone(20, 30, 4);
            add_part(f, 0x00f0ff, PL(.p = V(0, 78, 0), .glow = true));
            box(86, 3, 86);
            add_part(f, 0xff30d0, PL(.p = V(0, 2, 0), .r = V(0, PI / 4, 0), .glow = true));
            break;
        case P_BONES:
            cone(12, 130, 5);
            add_part(f, 0xd8d0b8, PL(.p = V(0, 60, 0), .r = V(0, 0, 0.18f)));
            cone(9, 90, 5);
            add_part(f, 0xc8c0a8, PL(.p = V(30, 40, 8), .r = V(0, 0, -0.3f)));
            cone(7, 60, 5);
            add_part(f, 0xd8d0b8, PL(.p = V(-26, 26, -6), .r = V(0, 0, 0.5f)));
            break;
        case P_FLAME:
            ico(20, 0);
            add_part(f, 0x1e0a0a, PL(.p = V(0, 4, 0), .s = V(1.4f, 0.5f, 1.2f)));
            cone(17, 72, 6);
            add_part(f, 0xff4a00, PL(.p = V(0, 44, 0), .glow = true));
            cone(9, 44, 6);
            add_part(f, 0xffd040, PL(.p = V(0, 34, 4), .glow = true));
            break;
        case P_CRYSTAL:
            cone(22, 90, 5);
            add_part(f, 0xffffff, PL(.p = V(0, 62, 0)));
            cyl(22, 8, 20, 5);
            add_part(f, 0xe8e8ff, PL(.p = V(0, 8, 0)));
            cone(12, 50, 5);
            add_part(f, 0xffffff, PL(.p = V(26, 26, 6), .r = V(0, 0, -0.5f)));
            ico(5, 0);
            add_part(f, 0xffffff, PL(.p = V(0, 108, 0), .glow = true));
            break;
        case P_ARCH: {
            static const uint32_t C[6] = { 0xff2020, 0xff9a00, 0xffe600, 0x30d030, 0x2090ff, 0x9040e0 };
            for(int k = 0; k < 6; k++) {
                tor(330.0f - (float)k * 17, 9, 5, 26, PI);
                add_part(f, C[k], PL(.glow = true));
            }
            break;
        }
        case P_CLOUD: {
            uint32_t c = A(0, 0xffffff);
            ico(60, 1);
            add_part(f, c, PL(.s = V(1.5f, 0.6f, 1)));
            ico(46, 1);
            add_part(f, c, PL(.p = V(70, 4, 10), .s = V(1.3f, 0.6f, 1)));
            ico(42, 1);
            add_part(f, c, PL(.p = V(-72, -2, -8), .s = V(1.3f, 0.6f, 1)));
            ico(36, 1);
            add_part(f, c, PL(.p = V(10, 26, 0)));
            break;
        }
    }
    fig_done(f);
}
#undef A

/* a rough radius per kind, for culling */
float prop_radius(int kind)
{
    switch(kind) {
        case P_PEAK: return 1100;
        case P_ARCH: return 360;
        case P_JUNGLETREE: case P_TOWER: return 320;
        case P_MESA: case P_CLOUD: return 170;
        case P_PINE: case P_LOLLIPOP: case P_SPIRE: case P_DEADTREE: case P_CANDYCANE: case P_BONES: return 200;
        default: return 120;
    }
}

/* ---------------- space (buildCelestial) ---------------- */

fig_t s_cel[CEL_N];
v3 s_cel_pos[CEL_N];
float s_cel_scale[CEL_N];

void build_celestial(void)
{
    if(s_cel[0].solid.n) return;
    for(int i = 0; i < 3; i++) { /* moons with craters */
        fig_t * f = &s_cel[i];
        ico(1, 2);
        add_part(f, 0xd8d8d8, PL());
        sph(0.2f, 8, 6);
        for(int k = 0; k < 5; k++) {
            float a = (float)k / 5 * TAU;
            add_part(f, 0x8a8a8a, PL(.p = V(cosf(a) * 0.6f, sinf(a) * 0.6f, 0.72f), .s = V(1, 1, 0.25f)));
        }
        fig_done(f);
        s_cel_scale[i] = 260.0f + (float)i * 110;
        s_cel_pos[i] = V(-5200.0f + (float)i * 3900, 900.0f + (float)i * 700, -11000.0f - (float)i * 800);
    }
    static const uint32_t PC[2][2] = { { 0xFF6B9D, 0x8B008B }, { 0x6a30c0, 0x1a0033 } };
    for(int i = 0; i < 2; i++) { /* ringed planets */
        fig_t * f = &s_cel[3 + i];
        ico(1, 2);
        add_part(f, PC[i][0], PL());
        sph(1.01f, 16, 3);
        add_part(f, PC[i][1], PL(.s = V(1, 0.25f, 1), .p = V(0, -0.3f, 0)));
        tor(1.6f, 0.09f, 4, 40, TAU);
        add_part(f, 0xc89664, PL(.r = V(PI / 2 - 0.35f, 0, 0.2f), .s = V(1, 1, 0.3f)));
        tor(1.85f, 0.06f, 4, 40, TAU);
        add_part(f, 0xffc896, PL(.r = V(PI / 2 - 0.35f, 0, 0.2f), .s = V(1, 1, 0.3f)));
        fig_done(f);
        s_cel_scale[3 + i] = 420.0f + (float)i * 220;
        s_cel_pos[3 + i] = V(-1800.0f + (float)i * 6400, 2300.0f - (float)i * 900, -12500);
    }
    fig_t * f = &s_cel[5]; /* the black hole and its accretion disk, unlit */
    sph(1, 16, 12);
    add_part(f, 0x000000, PL(.glow = true));
    for(int k = 0; k < 5; k++) {
        tor(1.3f + (float)k * 0.42f, 0.05f, 4, 40, TAU);
        add_part(f, k % 2 ? 0xff6400 : 0xffb040, PL(.r = V(PI / 2 - 0.5f, 0, 0.3f), .s = V(1, 1, 0.4f), .glow = true));
    }
    fig_done(f);
    s_cel_scale[5] = 300;
    s_cel_pos[5] = V(3300, 3300, -12000);
}

/* ---------------- canvas textures ---------------- */

/* a tiny canvas: ABGR pixels, coordinates in the original canvas' units
 * scaled by s; wrap = a repeating texture */
typedef struct {
    uint32_t * px;
    int w, h;
    float s;
    bool wrap;
} canvas_t;

static void c_px(canvas_t * c, int x, int y, rgb col, float a)
{
    if(c->wrap) {
        x &= c->w - 1;
        y &= c->h - 1;
    }
    else if(x < 0 || y < 0 || x >= c->w || y >= c->h) return;
    uint32_t * p = &c->px[y * c->w + x];
    float r = (float)(*p & 255) / 255, g = (float)(*p >> 8 & 255) / 255, b = (float)(*p >> 16 & 255) / 255;
    *p = ge_f(r + (col.r - r) * a, g + (col.g - g) * a, b + (col.b - b) * a);
}
static rgb RGB(uint32_t hex) { return (rgb){ (float)(hex >> 16 & 255) / 255, (float)(hex >> 8 & 255) / 255, (float)(hex & 255) / 255 }; }
static void c_fill(canvas_t * c, rgb col, float a)
{
    for(int y = 0; y < c->h; y++)
        for(int x = 0; x < c->w; x++) c_px(c, x, y, col, a);
}
static void c_rect(canvas_t * c, float x, float y, float w, float h, rgb col, float a)
{
    int x0 = (int)floorf(x * c->s), y0 = (int)floorf(y * c->s), x1 = (int)ceilf((x + w) * c->s), y1 = (int)ceilf((y + h) * c->s);
    if(x1 <= x0) x1 = x0 + 1;
    if(y1 <= y0) y1 = y0 + 1;
    for(int yy = y0; yy < y1; yy++)
        for(int xx = x0; xx < x1; xx++) c_px(c, xx, yy, col, a);
}
static void c_ellipse(canvas_t * c, float cx, float cy, float rx, float ry, rgb col, float a)
{
    float X = cx * c->s, Y = cy * c->s, RX = fmaxf(rx * c->s, 0.5f), RY = fmaxf(ry * c->s, 0.5f);
    for(int y = (int)floorf(Y - RY); y <= (int)ceilf(Y + RY); y++)
        for(int x = (int)floorf(X - RX); x <= (int)ceilf(X + RX); x++) {
            float dx = ((float)x + 0.5f - X) / RX, dy = ((float)y + 0.5f - Y) / RY;
            if(dx * dx + dy * dy <= 1) c_px(c, x, y, col, a);
        }
}
static void c_circle(canvas_t * c, float cx, float cy, float r, rgb col, float a) { c_ellipse(c, cx, cy, r, r, col, a); }
/* a stroke: pixels within half the line width of the segment, each once */
static void c_line(canvas_t * c, float x0, float y0, float x1, float y1, float lw, rgb col, float a)
{
    float X0 = x0 * c->s, Y0 = y0 * c->s, X1 = x1 * c->s, Y1 = y1 * c->s, hw = fmaxf(lw * c->s * 0.5f, 0.5f);
    float dx = X1 - X0, dy = Y1 - Y0, l2 = dx * dx + dy * dy;
    for(int y = (int)floorf(fminf(Y0, Y1) - hw); y <= (int)ceilf(fmaxf(Y0, Y1) + hw); y++)
        for(int x = (int)floorf(fminf(X0, X1) - hw); x <= (int)ceilf(fmaxf(X0, X1) + hw); x++) {
            float px = (float)x + 0.5f, py = (float)y + 0.5f;
            float t = l2 > 0 ? clampf(((px - X0) * dx + (py - Y0) * dy) / l2, 0, 1) : 0;
            float ex = X0 + dx * t - px, ey = Y0 + dy * t - py;
            if(ex * ex + ey * ey <= hw * hw) c_px(c, x, y, col, a);
        }
}

/* groundTex(kind, emissive): base 256 x 256 there, 128 here */
void build_ground_textures(uint32_t * base, uint32_t * glow, int kind, bool emissive, rgb emis)
{
    static const int len[] = { 5, 4, 4, 6, 7, 7, 4, 7 }; /* kind.length: grass sand snow cracks craters stripes grid sparkle */
    canvas_t c = { base, TEX, TEX, (float)TEX / 256, true };
    s_mb = (uint32_t)(len[kind] * 77);
    c_fill(&c, RGB(0xd8d8d8), 1);
    for(int i = 0; i < 900; i++) {
        float v = (170 + floorf(mulberry() * 85)) / 255;
        float x = mulberry() * 256, y = mulberry() * 256, w = 2 + mulberry() * 4, h = 2 + mulberry() * 4;
        c_rect(&c, x, y, w, h, (rgb){ v, v, v }, 1);
    }
    switch(kind) {
        case TEX_GRASS:
            for(int i = 0; i < 240; i++) {
                float x = mulberry() * 256, y = mulberry() * 256, dx = (mulberry() - 0.5f) * 6, dy = -5 - mulberry() * 7;
                c_line(&c, x, y, x + dx, y + dy, 1.5f, RGB(0x283c1e), 0.35f);
            }
            break;
        case TEX_SAND:
            for(int i = 0; i < 14; i++) {
                float y = (float)i * 19 + mulberry() * 6, px = 0, py = y;
                for(int k = 1; k <= 24; k++) { /* bezierCurveTo(80, y - 10, 170, y + 10, 256, y) */
                    float t = (float)k / 24, u = 1 - t;
                    float x = 3 * u * u * t * 80 + 3 * u * t * t * 170 + t * t * t * 256;
                    float yy = u * u * u * y + 3 * u * u * t * (y - 10) + 3 * u * t * t * (y + 10) + t * t * t * y;
                    c_line(&c, px, py, x, yy, 2, RGB(0x78501e), 0.25f);
                    px = x, py = yy;
                }
            }
            break;
        case TEX_CRATERS:
            for(int i = 0; i < 12; i++) {
                float x = mulberry() * 256, y = mulberry() * 256, rad = 6 + mulberry() * 22;
                c_circle(&c, x, y, rad, RGB(0x3c3c46), 0.4f);
                for(int k = 0; k < 10; k++) {
                    float a0 = 3.6f + (float)k * 0.2f, a1 = a0 + 0.2f;
                    c_line(&c, x + cosf(a0) * rad, y + sinf(a0) * rad, x + cosf(a1) * rad, y + sinf(a1) * rad, 2, RGB(0xffffff), 0.45f);
                }
            }
            break;
        case TEX_STRIPES:
            for(int y = 0; y < TEX; y++)
                for(int x = 0; x < TEX; x++) {
                    float d = fmodf((float)x / c.s - (float)y / c.s + 4 * 64, 64);
                    if(d < 26) c_px(&c, x, y, RGB(0xffffff), 0.5f);
                }
            break;
        case TEX_CRACKS:
            for(int i = 0; i < 10; i++) {
                float x = mulberry() * 256, y = mulberry() * 256;
                for(int k = 0; k < 4; k++) {
                    float nx = x + (mulberry() - 0.5f) * 80, ny = y + (mulberry() - 0.5f) * 80;
                    c_line(&c, x, y, nx, ny, 2, RGB(0), 0.5f);
                    x = nx, y = ny;
                }
            }
            break;
        case TEX_GRID: c_fill(&c, RGB(0x000014), 0.35f); break;
        default: break;
    }
    if(!emissive) return;
    /* the emissive map, already in its colour (added on top) */
    canvas_t g = { glow, TEX, TEX, (float)TEX / 256, true };
    s_mb = (uint32_t)(len[kind] * 77 + 5);
    c_fill(&g, RGB(0), 1);
    rgb col = { l2s(0.03f + emis.r) - l2s(0.03f), l2s(0.03f + emis.g) - l2s(0.03f), l2s(0.03f + emis.b) - l2s(0.03f) };
    if(kind == TEX_GRID) {
        for(int i = 0; i <= 4; i++) {
            c_line(&g, (float)i * 64, 0, (float)i * 64, 256, 3, col, 1);
            c_line(&g, 0, (float)i * 64, 256, (float)i * 64, 3, col, 1);
        }
    }
    else if(kind == TEX_CRACKS) {
        for(int i = 0; i < 4; i++) {
            float x = mulberry() * 256, y = mulberry() * 256;
            for(int k = 0; k < 5; k++) {
                float nx = x + (mulberry() - 0.5f) * 90, ny = y + (mulberry() - 0.5f) * 90;
                c_line(&g, x, y, nx, ny, 2.5f, col, 1);
                x = nx, y = ny;
            }
        }
    }
    else
        for(int i = 0; i < 26; i++) {
            float a = 0.3f + mulberry() * 0.5f, x = mulberry() * 256, y = mulberry() * 256;
            c_rect(&g, x, y, 3, 3, col, a);
        }
}

/* faceTex(groundHex): 1024 x 512 there, 256 x 128 here */
void build_face_texture(uint32_t * face, uint32_t ground_hex)
{
    canvas_t c = { face, FACE_W, FACE_H, (float)FACE_W / 1024, false };
    const float w = 1024, h = 512;
    rgb base = lin(ground_hex);
    base = (rgb){ l2s(base.r * 0.92f), l2s(base.g * 0.92f), l2s(base.b * 0.92f) };
    s_mb = 4711;
    c_fill(&c, base, 1);
    for(int i = 0; i < 9; i++) { /* strata */
        float y = 30 + (float)i * 56 + mulberry() * 20, a = 0.06f + mulberry() * 0.1f;
        for(int px = 0; px < FACE_W; px++) {
            float x = ((float)px + 0.5f) / c.s;
            float x0 = floorf(x / 128) * 128, x1 = x0 + 128, t = (x - x0) / 128;
            float k = (float)(1 + i % 3);
            float top = y + (sinf(x0 / 1024 * TAU * k) * (1 - t) + sinf(x1 / 1024 * TAU * k) * t) * 14;
            float bot = y + 30;
            for(int py = (int)floorf(top * c.s); py < (int)ceilf(bot * c.s); py++) c_px(&c, px, py, RGB(0), a);
        }
    }
    for(int i = 0; i < 70; i++) {
        float x = mulberry() * w, y = mulberry() * 60;
        c_line(&c, x, y, x, y + 8, 2, RGB(0), 0.3f);
    }
    for(int i = 0; i < 26; i++) {
        float x = mulberry() * w, y = 20 + mulberry() * (h - 40), r = 6 + mulberry() * 5;
        c_circle(&c, x, y, r, RGB(0), 0.2f);
    }
    rgb gold = RGB(0xFFD700);
    for(int i = 0; i < 7; i++) {
        float x = mulberry() * (w - 90), y = 30 + mulberry() * (h - 90);
        c_line(&c, x, y, x + 30, y + 15, 3, gold, 1);
        c_line(&c, x + 30, y + 15, x + 50, y + 10, 3, gold, 1);
        c_line(&c, x + 50, y + 10, x + 70, y + 25, 3, gold, 1);
        c_circle(&c, x + 30, y + 15, 4, gold, 1);
        c_circle(&c, x + 50, y + 10, 5, gold, 1);
    }
    for(int i = 0; i < 6; i++) {
        float x = mulberry() * (w - 90), y = 60 + mulberry() * (h - 100), px = x, py = y;
        for(int k = 1; k <= 8; k++) {
            float t = (float)k / 8, u = 1 - t;
            float qx = u * u * x + 2 * u * t * (x + 30) + t * t * (x + 70), qy = u * u * y + 2 * u * t * (y + 10) + t * t * (y + 5);
            c_line(&c, px, py, qx, qy, 4, gold, 0.6f);
            px = qx, py = qy;
        }
    }
    for(int i = 0; i < 5; i++) {
        float x = mulberry() * (w - 60), y = 40 + mulberry() * (h - 80);
        c_line(&c, x, y, x + 20, y + 10, 3, RGB(0xc0c0c0), 0.7f);
        c_line(&c, x + 20, y + 10, x + 40, y + 5, 3, RGB(0xc0c0c0), 0.7f);
    }
    for(int i = 0; i < 8; i++) {
        float x = 20 + mulberry() * (w - 40), y = 30 + mulberry() * (h - 60), k = i % 2 ? 6 : 8;
        rgb col = RGB(i % 2 ? 0xFF00FF : 0x00FFFF);
        c_ellipse(&c, x, y, k * 0.75f, k, col, 1); /* the diamond, as small as a pixel or two here */
        c_rect(&c, x - 2, y - 2, 3, 3, RGB(0xffffff), 1);
    }
    for(int i = 0; i < 4; i++) { /* moles */
        float x = 60 + (float)i * 250 + mulberry() * 60, y = 40 + mulberry() * 30;
        c_ellipse(&c, x, y, 15, 8, RGB(0x654321), 0.8f);
        c_circle(&c, x, y - 8, 10, RGB(0x654321), 1);
        c_circle(&c, x, y - 5, 3, RGB(0xFFB6C1), 1);
        c_rect(&c, x - 5, y - 10, 2, 2, RGB(0), 1);
        c_rect(&c, x + 3, y - 10, 2, 2, RGB(0), 1);
        c_rect(&c, x - 12, y, 5, 3, RGB(0x8B4513), 1);
        c_rect(&c, x + 7, y, 5, 3, RGB(0x8B4513), 1);
    }
}

/* ---------------- sprites and labels ---------------- */

uint32_t s_tex_soft[SPR * SPR] __attribute__((aligned(16)));
uint32_t s_tex_disc[SPR * SPR] __attribute__((aligned(16)));
uint32_t s_tex_bar[SPR * SPR] __attribute__((aligned(16)));
uint32_t s_tex_finish[256 * 64] __attribute__((aligned(16)));
uint32_t s_tex_julian[128 * 32] __attribute__((aligned(16)));
uint32_t s_tex_cp[5][64 * 32] __attribute__((aligned(16)));

/* the point shapes of the particle shaders: soft (additive), a disc, a bar */
void build_sprite_textures(void)
{
    for(int y = 0; y < SPR; y++)
        for(int x = 0; x < SPR; x++) {
            float dx = ((float)x + 0.5f) / SPR - 0.5f, dy = ((float)y + 0.5f) / SPR - 0.5f, r = sqrtf(dx * dx + dy * dy);
            float soft = powf(fmaxf(0, 1 - r * 2), 1.6f);
            float disc = 1 - sstep(0.42f, 0.5f, r);
            float bar = fabsf(dx) <= 0.22f ? 1.0f : 0.0f;
            s_tex_soft[y * SPR + x] = (uint32_t)to_u8(soft) << 24 | 0xFFFFFF;
            s_tex_disc[y * SPR + x] = (uint32_t)to_u8(disc) << 24 | 0xFFFFFF;
            s_tex_bar[y * SPR + x] = (uint32_t)to_u8(bar) << 24 | 0xFFFFFF;
        }
}

/* textTex: the text in `fill` with a black outline, centred, drawn with
 * LVGL's font over what the texture holds (ABGR, straight alpha) */
static void label(uint32_t * px, int w, int h, const char * text, const lv_font_t * font, uint32_t fill, int outline)
{
    lv_draw_buf_t * buf = lv_draw_buf_create((uint32_t)w, (uint32_t)h, LV_COLOR_FORMAT_ARGB8888, 0);
    if(buf == NULL) return;
    lv_draw_buf_clear(buf, NULL);
    static lv_obj_t * canvas;
    if(canvas == NULL) {
        canvas = lv_canvas_create(lv_layer_top());
        lv_obj_set_hidden(canvas, true);
    }
    lv_canvas_set_draw_buf(canvas, buf);
    lv_layer_t layer;
    lv_canvas_init_layer(canvas, &layer);
    lv_point_t size;
    lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int x0 = (w - size.x) / 2, y0 = (h - size.y) / 2;
    lv_draw_label_dsc_t dsc;
    lv_draw_label_dsc_init(&dsc);
    dsc.font = font;
    dsc.text = text;
    dsc.color = lv_color_hex(0);
    for(int oy = -outline; oy <= outline; oy++)
        for(int ox = -outline; ox <= outline; ox++) {
            if(ox == 0 && oy == 0) continue;
            lv_area_t a = { x0 + ox, y0 + oy, x0 + ox + size.x, y0 + oy + size.y };
            lv_draw_label(&layer, &dsc, &a);
        }
    dsc.color = lv_color_hex(fill);
    lv_area_t a = { x0, y0, x0 + size.x, y0 + size.y };
    lv_draw_label(&layer, &dsc, &a);
    lv_canvas_finish_layer(canvas, &layer);
    for(int y = 0; y < h; y++) {
        const uint32_t * src = (const uint32_t *)(buf->data + (size_t)y * buf->header.stride);
        for(int x = 0; x < w; x++) {
            uint32_t c = src[x], al = c >> 24, d = px[y * w + x], da = d >> 24;
            float A = (float)al / 255, DA = (float)da / 255, OA = A + DA * (1 - A);
            if(OA <= 0) continue;
            unsigned ch[3];
            for(int k = 0; k < 3; k++) {
                float sc = (float)(c >> (16 - 8 * k) & 255) / 255; /* ARGB: r, g, b */
                float dc = (float)(d >> (8 * k) & 255) / 255;     /* ABGR: r, g, b */
                ch[k] = to_u8((sc * A + dc * DA * (1 - A)) / OA);
            }
            px[y * w + x] = (uint32_t)to_u8(OA) << 24 | ch[2] << 16 | ch[1] << 8 | ch[0];
        }
    }
    lv_canvas_set_draw_buf(canvas, NULL);
    lv_draw_buf_destroy(buf);
}

void build_label_textures(void)
{
    /* FINISH on a chequered banner with a dark box (512 x 128 there) */
    for(int y = 0; y < 64; y++)
        for(int x = 0; x < 256; x++) {
            uint32_t c = ((x / 16 + y / 16) % 2) ? 0xFF111111u : 0xFFF4F4F4u;
            if(x >= 48 && x < 208 && y >= 9 && y < 55) {
                /* rgba(0,0,0,0.55) */
                unsigned v = (unsigned)((float)(c & 255) * 0.45f);
                c = 0xFF000000u | v << 16 | v << 8 | v;
            }
            s_tex_finish[y * 256 + x] = c;
        }
    label(s_tex_finish, 256, 64, "FINISH", &lv_font_montserrat_40, 0xFFD700, 2);
    memset(s_tex_julian, 0, sizeof(s_tex_julian));
    label(s_tex_julian, 128, 32, "JULIAN", &lv_font_montserrat_24, 0xFFD700, 1);
    for(int i = 0; i < 5; i++) {
        char t[4] = { 'C', 'P', (char)('1' + i), 0 };
        memset(s_tex_cp[i], 0, sizeof(s_tex_cp[i]));
        label(s_tex_cp[i], 64, 32, t, &lv_font_montserrat_22, 0xFFFFFF, 1);
    }
}

void build_models(void)
{
    build_rob();
    build_mine();
    build_ufo(&s_ufo, false);
    build_ufo(&s_ufo_low, true);
    build_julian();
    build_gate();
    build_checkpoint();
    tor(42, 3, 4, 24, TAU); /* the charge ring (8 x 40 there) */
    add_part(&s_ring, 0xFFFFFF, PL(.glow = true));
    fig_done(&s_ring);
    build_sprite_textures();
    build_label_textures();
}
