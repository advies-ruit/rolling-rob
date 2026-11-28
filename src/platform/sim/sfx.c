/* Sound effects: three/sfx.js in C. See sfx.h. */
#include "sfx.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../../game/entities.h"
#include "../../game/game.h"

#define LEVEL 0.85f  /* sfx.js: 0.55 into a compressor with make-up gain */
#define NV 24        /* voices at once */
#define NQ 64        /* commands waiting for the audio thread */

enum { K_FREE, K_TONE, K_NOISE, K_BEAM, K_BEAM_OFF };
enum { W_SINE, W_SQUARE, W_SAW, W_TRI };
enum { F_LP, F_HP, F_BP };

/* ---------------- what the main thread asks for ---------------- */

typedef struct {
    uint8_t kind, shape; /* shape: W_* for a tone, F_* for noise */
    float f0, f1;        /* tone: frequency; noise: filter cutoff */
    float dur, vol, a, delay, slide, vib, pan, q;
} cmd_t;

static cmd_t s_q[NQ];
static unsigned s_head, s_tail; /* written by the main thread / the audio thread */
static int s_rate;
static volatile bool s_on;      /* the audio thread drops everything when off */

static void push(const cmd_t * c)
{
    unsigned h = __atomic_load_n(&s_head, __ATOMIC_RELAXED);
    unsigned t = __atomic_load_n(&s_tail, __ATOMIC_ACQUIRE);
    if(h - t >= NQ) return; /* full: this one is lost */
    s_q[h % NQ] = *c;
    __atomic_store_n(&s_head, h + 1, __ATOMIC_RELEASE);
}

typedef struct { float delay, slide, vib, pan, q, a; uint8_t shape; } opt_t;

static void tone(float f0, float f1, float dur, int wave, float vol, opt_t o)
{
    cmd_t c = { K_TONE, (uint8_t)wave, f0, f1, dur, vol, o.a > 0 ? o.a : 0.005f, o.delay, o.slide > 0 ? o.slide : 1,
                o.vib, o.pan, 0 };
    push(&c);
}
static void noise(float c0, float c1, float dur, float vol, opt_t o)
{
    cmd_t c = { K_NOISE, o.shape, c0, c1, dur, vol, o.a > 0 ? o.a : 0.004f, o.delay, 1, 0, o.pan,
                o.q > 0 ? o.q : 0.8f };
    push(&c);
}
#define O(...) ((opt_t){ __VA_ARGS__ })

/* ---------------- the audio thread: voices ---------------- */

typedef struct {
    uint8_t kind, shape;
    int delay, n, na, nd, nf, len;
    float g, ka, kd;          /* envelope: current gain, per-sample factors up / down */
    float f, fk, ph;          /* frequency, its slide factor, phase 0..1 */
    float vph, vinc, vdep;    /* vibrato */
    float pl, pr;
    float R, s1, s2, gc, hn;  /* noise: the filter */
    float bf, bfk, bph, lph;  /* beam: the second oscillator and the LFO */
    bool rel;
} voice_t;

static voice_t s_v[NV];
static float s_sin[1025];
static uint32_t s_rnd_a = 0x9E3779B9u; /* the audio thread's noise */

static inline float sin1(float ph) /* sin(2 pi ph), ph in [0, 1) */
{
    float i = ph * 1024.0f;
    int k = (int)i;
    float f = i - (float)k;
    return s_sin[k] + (s_sin[k + 1] - s_sin[k]) * f;
}
static inline float wrap(float ph) { return ph >= 1.0f ? ph - (float)(int)ph : ph; }
static inline float wave(int w, float ph)
{
    switch(w) {
        case W_SQUARE: return ph < 0.5f ? 1.0f : -1.0f;
        case W_SAW: return 2.0f * ph - 1.0f;
        case W_TRI: return ph < 0.5f ? 4.0f * ph - 1.0f : 3.0f - 4.0f * ph;
        default: return sin1(ph);
    }
}
static inline float white(void)
{
    uint32_t x = s_rnd_a;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s_rnd_a = x;
    return (float)(int32_t)x * (1.0f / 2147483648.0f);
}

/* Web Audio's equal-power StereoPanner; no panner (pan 0) = both at 1 */
static void set_pan(voice_t * v, float pan)
{
    if(pan == 0) {
        v->pl = v->pr = 1;
        return;
    }
    float x = (pan + 1) * 0.25f; /* quarter turns */
    v->pl = sin1(wrap(x + 0.25f));
    v->pr = sin1(x);
}

static void filter_coef(voice_t * v)
{
    float c = v->f;
    if(c > 0.45f * (float)s_rate) c = 0.45f * (float)s_rate;
    v->gc = tanf(3.14159265f * c / (float)s_rate);
    v->hn = 1.0f / (1.0f + 2.0f * v->R * v->gc + v->gc * v->gc);
}

static voice_t * alloc_voice(void)
{
    voice_t * best = &s_v[0];
    for(int i = 0; i < NV; i++) {
        if(s_v[i].kind == K_FREE) return &s_v[i];
        if(s_v[i].kind != K_BEAM && s_v[i].g < best->g) best = &s_v[i]; /* steal the quietest */
    }
    return best;
}

static void start(const cmd_t * c)
{
    float r = (float)s_rate;
    if(c->kind == K_BEAM_OFF) {
        for(int i = 0; i < NV; i++)
            if(s_v[i].kind == K_BEAM && !s_v[i].rel) {
                s_v[i].rel = true;
                s_v[i].kd = powf(0.0001f / fmaxf(s_v[i].g, 0.0002f), 1.0f / (0.12f * r));
            }
        return;
    }
    voice_t * v = alloc_voice();
    memset(v, 0, sizeof(*v));
    v->kind = c->kind;
    v->shape = c->shape;
    v->delay = (int)(c->delay * r);
    set_pan(v, c->pan);
    v->g = 0.0001f;
    if(c->kind == K_BEAM) { /* a hum that rises while the beam pulls */
        v->na = (int)(0.3f * r);
        v->ka = powf(0.14f / 0.0001f, 1.0f / (float)v->na);
        v->len = (int)(3.5f * r);
        v->f = 240;
        v->bf = 360;
        v->nf = (int)(3 * r);
        v->bfk = powf(960.0f / 360.0f, 1.0f / (float)v->nf);
        return;
    }
    v->na = (int)(c->a * r);
    if(v->na < 1) v->na = 1;
    v->nd = (int)(c->dur * r);
    if(v->nd <= v->na) v->nd = v->na + 1;
    v->len = v->nd;
    v->ka = powf(c->vol / 0.0001f, 1.0f / (float)v->na);
    v->kd = powf(0.0001f / c->vol, 1.0f / (float)(v->nd - v->na));
    v->f = c->f0;
    float f1 = c->kind == K_NOISE ? fmaxf(30, c->f1) : fmaxf(20, c->f1);
    v->nf = (int)(c->dur * c->slide * r);
    if(v->nf < 1) v->nf = 1;
    v->fk = powf(f1 / c->f0, 1.0f / (float)v->nf);
    if(c->vib > 0) {
        v->vinc = c->vib / r;
        v->vdep = c->f0 * 0.03f;
    }
    if(c->kind == K_NOISE) {
        /* Web Audio: lowpass/highpass Q in dB, bandpass Q plain */
        float q = c->shape == F_BP ? c->q : powf(10.0f, c->q / 20.0f);
        v->R = 0.5f / q;
        filter_coef(v);
    }
}

static void run_voice(voice_t * v, float * acc, int frames)
{
    int i = 0;
    if(v->delay) {
        if(v->delay >= frames) {
            v->delay -= frames;
            return;
        }
        i = v->delay;
        v->delay = 0;
    }
    float inv = 1.0f / (float)s_rate;
    for(; i < frames; i++) {
        if(v->n >= v->len || (v->rel && v->g < 0.0001f)) {
            v->kind = K_FREE;
            return;
        }
        float s;
        if(v->kind == K_BEAM) {
            if(v->rel) v->g *= v->kd;
            else if(v->n < v->na) v->g *= v->ka;
            v->lph = wrap(v->lph + 6 * inv);
            float l = sin1(v->lph) * 8;
            v->ph = wrap(v->ph + (v->f + l) * inv);
            v->bph = wrap(v->bph + (v->bf + l) * inv);
            if(v->n < v->nf) v->bf *= v->bfk;
            s = (sin1(v->ph) + 0.45f * wave(W_TRI, v->bph)) * v->g;
        }
        else {
            v->g *= v->n < v->na ? v->ka : v->kd;
            if(v->kind == K_TONE) {
                float f = v->f;
                if(v->vinc > 0) {
                    v->vph = wrap(v->vph + v->vinc);
                    f += sin1(v->vph) * v->vdep;
                }
                v->ph = wrap(v->ph + f * inv);
                if(v->ph < 0) v->ph += 1;
                s = wave(v->shape, v->ph);
                if(v->n < v->nf) v->f *= v->fk;
            }
            else {
                if((v->n & 15) == 0) filter_coef(v);
                float x = white();
                float hp = (x - (2 * v->R + v->gc) * v->s1 - v->s2) * v->hn;
                float bp = v->gc * hp + v->s1;
                v->s1 = v->gc * hp + bp;
                float lp = v->gc * bp + v->s2;
                v->s2 = v->gc * bp + lp;
                s = v->shape == F_LP ? lp : v->shape == F_HP ? hp : 2 * v->R * bp;
                if(v->n < v->nf) v->f *= v->fk;
            }
            s *= v->g;
        }
        acc[2 * i] += s * v->pl;
        acc[2 * i + 1] += s * v->pr;
        v->n++;
    }
}

static float s_env, s_cg = 1; /* the compressor */

void sfx_mix(float * out, int frames)
{
    if(s_rate == 0) return;
    unsigned t = __atomic_load_n(&s_tail, __ATOMIC_RELAXED);
    unsigned h = __atomic_load_n(&s_head, __ATOMIC_ACQUIRE);
    bool on = s_on;
    for(; t != h; t++)
        if(on) start(&s_q[t % NQ]);
    __atomic_store_n(&s_tail, t, __ATOMIC_RELEASE);
    if(!on) {
        for(int i = 0; i < NV; i++) s_v[i].kind = K_FREE;
        return;
    }
    bool any = false;
    for(int i = 0; i < NV; i++) any |= s_v[i].kind != K_FREE;
    if(!any) return;

    static float acc[2 * 256];
    const float thr = 0.158f; /* -16 dB, ratio 4 */
    const float rel = expf(-64.0f / (0.2f * (float)s_rate));
    for(int b = 0; b < frames; b += 256) {
        int n = frames - b < 256 ? frames - b : 256;
        memset(acc, 0, sizeof(float) * 2 * (size_t)n);
        for(int i = 0; i < NV; i++)
            if(s_v[i].kind != K_FREE) run_voice(&s_v[i], acc, n);
        float * o = out + 2 * b;
        for(int k = 0; k < n; k += 64) {
            int m = n - k < 64 ? n - k : 64;
            float peak = 0;
            for(int j = 0; j < 2 * m; j++) {
                float a = fabsf(acc[2 * k + j]) * LEVEL;
                if(a > peak) peak = a;
            }
            s_env = peak > s_env ? peak : s_env * rel;
            float g = s_env > thr ? thr * powf(s_env / thr, 0.25f) / s_env : 1.0f;
            float dg = (g - s_cg) / (float)m;
            for(int j = 0; j < m; j++) {
                s_cg += dg;
                float gl = s_cg * LEVEL;
                float l = o[2 * (k + j)] + acc[2 * (k + j)] * gl;
                float r = o[2 * (k + j) + 1] + acc[2 * (k + j) + 1] * gl;
                o[2 * (k + j)] = l > 1 ? 1 : l < -1 ? -1 : l;
                o[2 * (k + j) + 1] = r > 1 ? 1 : r < -1 ? -1 : r;
            }
        }
    }
}

/* ---------------- the sounds (sfx.js S) ---------------- */

static uint32_t s_rnd_m = 12345; /* the main thread's dice */
static float rnd(void)
{
    s_rnd_m = s_rnd_m * 1664525u + 1013904223u;
    return (float)(s_rnd_m >> 8) * (1.0f / 16777216.0f);
}

static rr_sfx_view_t N, L;
static bool s_have_l;

static float pan_of(float x)
{
    float p = (x - N.camera_x - N.view_w / 2) / 1100.0f;
    return p < -0.9f ? -0.9f : p > 0.9f ? 0.9f : p;
}

static void s_jump(int n)
{
    tone(n > 1 ? 330 : 220, n > 1 ? 880 : 620, 0.16f, W_SQUARE, 0.12f, O(0));
    tone(n > 1 ? 660 : 440, n > 1 ? 1500 : 1100, 0.12f, W_SINE, 0.08f, O(0));
}
static void s_launch(float p)
{
    noise(400, 2600 + p * 3000, 0.25f + p * 0.25f, 0.25f + p * 0.25f, O(.shape = F_BP, .q = 1.2f));
    tone(160, 500 + p * 700, 0.22f + p * 0.2f, W_SAW, 0.07f + p * 0.06f, O(0));
}
static void s_land(float k)
{
    tone(140, 48, 0.14f, W_SINE, 0.25f + 0.5f * k, O(0));
    noise(900, 120, 0.09f, 0.15f + 0.35f * k, O(0));
}
static void s_boing(float x) { tone(180, 520, 0.22f, W_TRI, 0.25f, O(.vib = 28, .pan = pan_of(x), .slide = 0.6f)); }
static void s_boom(float x)
{
    float pan = pan_of(x);
    noise(2600, 70, 1.1f, 0.95f, O(.pan = pan));
    noise(6000, 600, 0.18f, 0.4f, O(.pan = pan, .shape = F_HP));
    tone(110, 32, 0.7f, W_SINE, 0.8f, O(.pan = pan));
}
static void s_spit(float x)
{
    float pan = pan_of(x);
    noise(300, 2400, 0.35f, 0.35f, O(.pan = pan, .shape = F_BP, .q = 1.5f, .a = 0.06f));
    noise(1500, 300, 0.5f, 0.15f, O(.pan = pan, .delay = 0.1f));
}
static void s_checkpoint(void)
{
    static const float f[3] = { 784, 1047, 1319 };
    for(int i = 0; i < 3; i++) tone(f[i], f[i], 0.32f, W_TRI, 0.18f, O(.delay = i * 0.09f));
}
static void s_win(void)
{
    static const float notes[7] = { 523, 659, 784, 1047, 784, 1047, 1319 };
    static const float at[7] = { 0, 0.11f, 0.22f, 0.33f, 0.5f, 0.61f, 0.72f };
    for(int i = 0; i < 7; i++) {
        tone(notes[i], notes[i], i == 6 ? 0.8f : 0.16f, W_SQUARE, 0.09f, O(.delay = at[i]));
        tone(notes[i] / 2, notes[i] / 2, 0.16f, W_TRI, 0.12f, O(.delay = at[i]));
    }
    noise(8000, 3000, 0.6f, 0.08f, O(.shape = F_HP, .delay = 0.72f));
}
/* the original's fireworks burst where they appear (no rocket flies up) */
static void s_burst(float x)
{
    float pan = pan_of(x);
    noise(3000, 150, 0.6f, 0.45f, O(.pan = pan));
    for(int i = 0; i < 9; i++)
        noise(9000, 4000, 0.03f, 0.12f,
              O(.pan = pan + (rnd() - 0.5f) * 0.4f, .shape = F_HP, .delay = 0.15f + rnd() * 0.6f));
}
static void s_fall(void) { tone(900, 110, 0.9f, W_SINE, 0.2f, O(.vib = 9)); }
static void s_beam_on(float x)
{
    cmd_t off = { .kind = K_BEAM_OFF };
    push(&off);
    cmd_t c = { .kind = K_BEAM, .pan = pan_of(x) };
    push(&c);
}
static void s_beam_off(void)
{
    cmd_t off = { .kind = K_BEAM_OFF };
    push(&off);
}
static void s_beam_drop(void)
{
    tone(1200, 160, 0.5f, W_SAW, 0.08f, O(0));
    noise(5000, 300, 0.4f, 0.12f, O(0));
}
static void s_charge(float p) { tone(300 + p * 900, 300 + p * 900, 0.05f, W_SQUARE, 0.035f + p * 0.03f, O(0)); }

/* ---------------- after every game step: what changed ---------------- */

static int s_cps, s_fireballs, s_charge_t, s_booms_since;
static bool s_beam, s_near_monster, s_near_saucer;
static uint32_t s_step, s_last_boing, s_last_boom;

static int checkpoints_on(void)
{
    int n = 0;
    for(int i = 0; i < rr_checkpoint_count; i++) n += rr_checkpoints[i].activated;
    return n;
}

static void sfx_step(void)
{
    s_step++;
    s_on = game_sfx_enabled();
    game_get_sfx_view(&N);
    int cps = checkpoints_on();
    bool beam = rr_beam_active;
    int fb = rr_fireball_count;
    if(!s_on || N.title || !s_have_l || N.level != L.level) {
        if(s_beam) s_beam_off();
        s_have_l = !N.title;
        s_booms_since = 0;
        goto keep;
    }

    /* explosions come from the game's own createExplosion() */
    if(N.explosions != L.explosions) {
        s_booms_since++;
        if(s_step - s_last_boom >= 4) { /* two at once (Rob and the mine): one bang */
            s_last_boom = s_step;
            s_boom(N.explosion_x);
        }
    }
    if(N.fireworks != L.fireworks) s_burst(N.firework_x);

    /* jump, or the charged launch (no jump counted for that one) */
    if(L.charging && !N.charging && N.rob_vy < -2) s_launch(L.charge_power);
    else if(N.jumps_used > L.jumps_used) s_jump(N.jumps_used);
    /* landing: it was in the air and fell with some speed */
    if(N.on_ground && !L.on_ground && L.rob_vy > 2.5f) s_land(fminf(1, (L.rob_vy - 2.5f) / 14));

    /* monsters and saucers bounce Rob: the same boxes the game tests */
    {
        float x = N.rob_x, y = N.rob_y, r = (float)N.rob_radius;
        bool m = false, s = false;
        for(int i = 0; i < rr_obstacle_count && !m; i++) {
            const rr_obstacle_t * o = &rr_obstacles[i];
            m = x + r > o->x && x - r < o->x + o->w && y + r > o->y && y - r < o->y + o->h;
        }
        for(int i = 0; i < rr_saucer_count && !s; i++) {
            const rr_saucer_t * u = &rr_saucers[i];
            s = x + r > u->x - 40 && x - r < u->x + 40 && y + r > u->y - 20 && y - r < u->y + 20;
        }
        if(((m && !s_near_monster) || (s && !s_near_saucer)) && s_step - s_last_boing > 36) {
            s_last_boing = s_step;
            s_boing(x);
        }
        s_near_monster = m;
        s_near_saucer = s;
    }

    if(fb >= s_fireballs + 3) { /* Julian spits three at a time */
        const rr_julian_t * j = NULL;
        for(int i = 0; i < rr_julian_count; i++)
            if(!j || fabsf(rr_julians[i].x - N.rob_x) < fabsf(j->x - N.rob_x)) j = &rr_julians[i];
        if(j && fabsf(j->x - N.camera_x - N.view_w / 2) < 1300) s_spit(j->x);
    }
    if(cps > s_cps) s_checkpoint();
    if(beam && !s_beam) {
        int k = rr_beam_saucer_index;
        s_beam_on(k >= 0 && k < rr_saucer_count ? rr_saucers[k].x : N.rob_x);
    }
    if(!beam && s_beam) {
        s_beam_off();
        if(!N.over) s_beam_drop();
    }
    if(N.won && !L.won) s_win();
    else if(N.over && !L.over && !N.won && s_booms_since == 0) s_fall();
    if(N.charging && !N.over) {
        int every = 12 - (int)(N.charge_power * 30 / 3);
        if(++s_charge_t % (every < 3 ? 3 : every) == 0) s_charge(N.charge_power);
    }
    else s_charge_t = 0;
    if(!N.over) s_booms_since = 0;

keep:
    L = N;
    s_cps = cps;
    s_beam = beam && s_on && !N.title;
    s_fireballs = fb;
}

bool sfx_wanted(void)
{
    const char * e = getenv("ROLLING_ROB_SFX");
    return !(e && !strcmp(e, "0"));
}

void sfx_init(int rate)
{
    if(!sfx_wanted() || rate <= 0) return;
    for(int i = 0; i <= 1024; i++) s_sin[i] = sinf(6.2831853f * (float)i / 1024.0f);
    s_rate = rate;
    s_on = game_sfx_enabled();
    game_set_step_hook(sfx_step);
    game_set_sfx_available(true);
}
