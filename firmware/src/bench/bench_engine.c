/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the M-VAVE FM-1. Copyright (C) 2026 Stephen (BENCH).
 * bench_engine.c: devices, cables and the render.
 *
 * - A device has inputs, outputs and parameters. Every output can go to any number of inputs (no mults needed).
 * - A cable is pure: on or off, no level. Everything patched into one input ADDS, as voltages would; the input's own
 *   amount then scales the sum: an attenuverter (-100..+100 %) on modulation inputs, an attenuator (0..100 %) on audio
 *   inputs. Pulse inputs have no amount: they fire when the signal rises through 0.5.
 * - Devices render in signal order. A loop is allowed: the cable that closes it reads the previous block (2.9 ms late),
 *   which is part of the sound.
 * - Parameters and amounts are integers, set by the main loop; floats exist only inside the audio ISR (render). The
 *   main loop builds the routing into the spare of two tables and swaps them; the ISR picks the table up at the next
 *   block. */
#define MAXDEV 26                   /* the SCOPE (device 0), the OUTPUT (device 1) and 24 devices */
#define MAXUSER 24
#define D_OUT 1u                    /* the OUTPUT's slot: always there, never removed */
#define MAXIN 28                    /* a device's inputs, then one input per knob (parameter): its modulation */
#define MAXOUT 10
#define MAXPAR 18
#define MAXCAB 128
#define OB_N 192                    /* output buffers, shared out to the devices as they are added */
#define BLK HALF_FRAMES

enum { K_AUDIO, K_MOD, K_PULSE };
enum { F_HZ, F_CENT, F_DB, F_PCT, F_ENUM, F_PAN, F_MS, F_TEN, F_INT, F_SHZ, F_ST, F_NOTE, F_PER, F_CC };   /* F_PER: a period, 10 us;
                                                                                         F_CC: a MIDI controller, -1 LEARN */
enum { FAM_SRC, FAM_MOD, FAM_PROC, FAM_LOGIC, FAM_OUT, FAM_SEQ, FAM_SYS };
#define PF_NOMOD 1u                 /* a knob without a modulation input */

typedef struct { const char *name; uint8_t fmt; int32_t min, max, def; const char *const *names; uint8_t fl; } par_t;
#define IT_A 0x80u                  /* a section item: a parameter index, or IT_A | an input's amount, */
#define IT_S 0x40u                  /* or IT_S | a value of the selected step (sequencers) */
typedef struct { const char *title; uint8_t n; uint8_t item[4]; } sect_t;

typedef struct bdev bdev_t;
typedef void (*render_fn)(bdev_t *d, const float *const *in, float *const *out, uint32_t n);
typedef struct {
    const char *name, *de;          /* OSC, Messgenerator */
    uint8_t family, nin, nout, npar, nsect;
    const char *const *in_name;
    const uint8_t *in_kind;
    const char *const *out_name;
    const uint8_t *out_kind;
    const par_t *par;
    const sect_t *sect;
    render_fn render;
} type_t;

struct bdev {
    uint8_t used, type, num;
    volatile uint8_t at;            /* a sequencer: the step playing (ISR) */
    int32_t p[MAXPAR];              /* parameters (main loop; the ISR lays modulation over them for one block) */
    int16_t amt[MAXIN];             /* input amounts, % (main loop) */
    int16_t step[2][16];            /* a sequencer's steps (main loop) */
    float st[16];                   /* state (ISR only) */
    uint32_t rnd;
    volatile uint8_t vis[12];       /* what the pages show of the ISR's state (XY SEQ, MATRIX positions) */
    volatile uint16_t touch;        /* XY SEQ: the keys held (main loop) */
};
typedef struct { int8_t sd, so, dd, di, am; } cab_t;   /* dd < 0: a cable being set up, not connected; am: its amount, % (v0.12) */

static bdev_t devs[MAXDEV] BENCH_POOL;
static cab_t cabs[MAXCAB] BENCH_POOL;
static uint32_t ncab;

/* v0.11: knob recording (REC). A lock holds one knob's value for one step of a sequencer: while that sequencer is on
 * that step, the knob plays the lock's value, its modulation on top. The main loop writes them, the ISR reads them */
#define NLOCK 128
typedef struct { uint8_t dev, par, seq, step; int32_t val; } lock_t;
static lock_t locks[NLOCK] BENCH_POOL;
static volatile uint32_t nlocks;
static uint8_t dev_locks[MAXDEV];           /* how many locks each device has (the ISR skips devices with none) */
static void locks_count(void)
{
    uint32_t i;
    uint8_t c[MAXDEV];
    for (i = 0; i < MAXDEV; i++)
        c[i] = 0;
    for (i = 0; i < nlocks; i++)
        if (locks[i].dev < MAXDEV && c[locks[i].dev] < 255u)
            c[locks[i].dev]++;
    for (i = 0; i < MAXDEV; i++)
        dev_locks[i] = c[i];
}
/* sets (or replaces) a lock: 0, or -1 when the table is full */
static int lock_set(uint32_t dev, uint32_t par, uint32_t seq, uint32_t step, int32_t val)
{
    uint32_t i, n = nlocks;
    for (i = 0; i < n; i++)
        if (locks[i].dev == dev && locks[i].par == par && locks[i].seq == seq && locks[i].step == step) {
            locks[i].val = val;
            return 0;
        }
    if (n >= NLOCK)
        return -1;
    locks[n].dev = (uint8_t)dev; locks[n].par = (uint8_t)par; locks[n].seq = (uint8_t)seq; locks[n].step = (uint8_t)step;
    locks[n].val = val;
    nlocks = n + 1u;                                    /* (the entry first, then the count: the ISR never sees half) */
    locks_count();
    return 0;
}
/* drops the locks of a device, or the locks that follow it (a sequencer): their number */
static uint32_t locks_drop(uint32_t di)
{
    uint32_t i, k = 0, n = nlocks;
    for (i = 0; i < n; i++)
        if (locks[i].dev != di && locks[i].seq != di)
            locks[k++] = locks[i];
    nlocks = k;
    locks_count();
    return n - k;
}
static void locks_clear(void)
{
    nlocks = 0;
    locks_count();
}

static float obp[OB_N][BLK] BENCH_POOL;   /* the outputs' buffers */
static uint8_t obi[MAXDEV][MAXOUT];       /* device output -> its buffer */
static uint8_t ob_used[OB_N];
#define OBUF(d, o) obp[obi[d][o]]
static float ibuf[8][BLK] BENCH_POOL;     /* (an input with more than one source, or an amount below 100 %) */
static float zbuf[BLK];             /* silence: an input nothing is patched into */
static float eng_scope[BLK];        /* what the SCOPE device receives (the HOME scope) */
static uint8_t eng_scope_live;
static float eng_outl[BLK] BENCH_POOL, eng_outr[BLK] BENCH_POOL;   /* the OUTPUT device's L and R */
static float eng_out3[BLK] BENCH_POOL, eng_out4[BLK] BENCH_POOL;   /* its 3 and 4 (USB only), limited on their own */
static volatile uint8_t eng_play;       /* PLAY: the sequencers run (stopped at power-up) */

typedef struct {
    uint8_t n, order[MAXDEV];
    uint8_t nsrc[MAXDEV][MAXIN];
    uint8_t first[MAXDEV][MAXIN];
    uint8_t srcd[MAXCAB], srco[MAXCAB];
    float sra[MAXCAB];                  /* v0.12: each cable's own amount (1 on a pulse input) */
} route_t;
static route_t routes[2] BENCH_POOL;
static volatile uint8_t route_cur;

/* ================================================================== the devices */
static const char *const WAVES[5] = {"SIN", "RECT", "SAW", "TRI", "CLICK"};
static const char *const COLOURS[5] = {"WHITE", "PINK", "BROWN", "BLUE", "VIOLET"};
static const char *const CURVES[2] = {"LIN", "EXP"};

/* ---- GEN (Messgenerator): sine, rect, saw, tri, click */
static const char *const GEN_IN[4] = {"FREQ", "FM", "AM", "SYNC"};
static const uint8_t GEN_KIND[4] = {K_MOD, K_MOD, K_MOD, K_PULSE};
static const char *const GEN_OUT[6] = {"OUT", "SIN", "RECT", "SAW", "TRI", "CLICK"};
static const par_t GEN_PAR[5] = {
    {"FREQ", F_HZ, 1, 200000, 4400, 0, 0}, {"FINE", F_CENT, -100, 100, 0, 0, 0}, {"DRIFT", F_PCT, 0, 100, 0, 0, 0},
    {"WAVE", F_ENUM, 0, 4, 0, WAVES, 0}, {"LEVEL", F_DB, -60, 0, -6, 0, 0}};
static const uint8_t GEN_OK[6] = {K_AUDIO, K_AUDIO, K_AUDIO, K_AUDIO, K_AUDIO, K_PULSE};
static const sect_t GEN_SECT[2] = {{"MAIN", 4, {0, 3, 2, 4}}, {"FINE", 1, {1}}};

static void gen_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float base = (float)d->p[0] * 0.1f * bd_exp2((float)d->p[1] * (1.0f / 1200.0f));
    float lvl = bd_db(d->p[4]), ph = d->st[0], drift = d->st[1], last_sync = d->st[2];
    int fexp = in[0] != zbuf, ffm = in[1] != zbuf, fam = in[2] != zbuf;
    uint32_t i, w = (uint32_t)d->p[3];
    if (d->p[2]) {                                      /* DRIFT: a slow random wander, up to +-1/2 semitone x % */
        drift = drift * 0.995f + bd_noise(&d->rnd) * 0.02f;
        base *= bd_exp2(drift * (float)d->p[2] * (1.0f / 2400.0f));
    }
    for (i = 0; i < n; i++) {
        float f = base, inc, s, r, sw, tr, ck = 0.0f, g = lvl;
        if (fexp)
            f *= bd_exp2(in[0][i] * 5.0f);              /* FREQ: +-1 = +-5 octaves */
        if (ffm)
            f += in[1][i] * base * 4.0f;                /* FM: linear, +-1 = +-4 x the frequency (through zero) */
        if (fam)
            g *= bd_clamp(1.0f + in[2][i], 0.0f, 2.0f);
        if (in[3][i] > 0.5f && last_sync <= 0.5f)
            ph = 0.0f;
        last_sync = in[3][i];
        inc = bd_clamp(f * (1.0f / FS_F), -0.45f, 0.45f);
        ph += inc;
        if (ph >= 1.0f) { ph -= 1.0f; ck = 1.0f; }
        else if (ph < 0.0f) { ph += 1.0f; ck = 1.0f; }
        s = bd_sin_turn(ph);
        r = ph < 0.5f ? 1.0f : -1.0f;
        sw = 2.0f * ph - 1.0f;
        tr = ph < 0.5f ? 4.0f * ph - 1.0f : 3.0f - 4.0f * ph;
        out[1][i] = s * g;
        out[2][i] = r * g;
        out[3][i] = sw * g;
        out[4][i] = tr * g;
        out[5][i] = ck * g;
        out[0][i] = w == 0u ? out[1][i] : w == 1u ? out[2][i] : w == 2u ? out[3][i] : w == 3u ? out[4][i] : out[5][i];
    }
    d->st[0] = ph;
    d->st[1] = drift;
    d->st[2] = last_sync;
}

/* ---- NOISE: five colours */
static const char *const NOISE_IN[2] = {"LEVEL", "COLOUR"};
static const uint8_t NOISE_KIND[2] = {K_MOD, K_MOD};
static const char *const NOISE_OUT[1] = {"OUT"};
static const par_t NOISE_PAR[2] = {{"FARBE", F_ENUM, 0, 4, 1, COLOURS, 0}, {"LEVEL", F_DB, -60, 0, -12, 0, 0}};
static const uint8_t NOISE_OK[1] = {K_AUDIO};
static const sect_t NOISE_SECT[1] = {{"MAIN", 2, {0, 1}}};

static void noise_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float b0 = d->st[0], b1 = d->st[1], b2 = d->st[2], br = d->st[3], p1 = d->st[4], p2 = d->st[5];
    float lvl = bd_db(d->p[1]);
    int32_t c = d->p[0] + (int32_t)(in[1][0] * 4.0f + (in[1][0] < 0.0f ? -0.5f : 0.5f));   /* COLOUR: per block */
    int flvl = in[0] != zbuf;
    uint32_t i;
    if (!d->rnd)
        d->rnd = 0x9E3779B9u ^ (uint32_t)(uintptr_t)d;
    c = c < 0 ? 0 : c > 4 ? 4 : c;
    for (i = 0; i < n; i++) {
        float w = bd_noise(&d->rnd), v, g = lvl;
        if (c == 1) {                                   /* pink (Kellet, economy) */
            b0 = 0.99765f * b0 + w * 0.0990460f;
            b1 = 0.96300f * b1 + w * 0.2965164f;
            b2 = 0.57000f * b2 + w * 1.0526913f;
            v = (b0 + b1 + b2 + w * 0.1848f) * 0.25f;
        } else if (c == 2) {                            /* brown: integrated */
            br = (br + 0.02f * w) * (1.0f / 1.02f);
            v = br * 3.5f;
        } else if (c == 3) {                            /* blue: differentiated */
            v = (w - p1) * 0.5f;
        } else if (c == 4) {                            /* violet: twice differentiated */
            v = (w - 2.0f * p1 + p2) * 0.25f;
        } else {
            v = w;
        }
        p2 = p1;
        p1 = w;
        if (flvl)
            g *= bd_clamp(1.0f + in[0][i], 0.0f, 2.0f);
        out[0][i] = bd_clamp(v, -1.0f, 1.0f) * g;
    }
    d->st[0] = b0; d->st[1] = b1; d->st[2] = b2; d->st[3] = br; d->st[4] = p1; d->st[5] = p2;
}

/* ---- AMPLIFIER */
static const char *const AMP_IN[2] = {"SIGNAL", "GAIN"};
static const uint8_t AMP_KIND[2] = {K_AUDIO, K_MOD};
static const char *const AMP_OUT[1] = {"OUT"};
static const par_t AMP_PAR[3] = {
    {"GAIN", F_PCT, 0, 100, 100, 0, 0}, {"CURVE", F_ENUM, 0, 1, 0, CURVES, 0}, {"LEVEL", F_DB, -60, 0, 0, 0, 0}};
static const uint8_t AMP_OK[1] = {K_AUDIO};
static const sect_t AMP_SECT[1] = {{"MAIN", 3, {0, 1, 2}}};

static void amp_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float base = (float)d->p[0] * 0.01f, lvl = bd_db(d->p[2]);
    int ex = d->p[1] == 1;
    uint32_t i;
    for (i = 0; i < n; i++) {
        float g = bd_clamp(base + in[1][i], 0.0f, 2.0f);
        if (ex)
            g *= g;
        out[0][i] = in[0][i] * g * lvl;
    }
}

/* ---- MIXER: four channels to a stereo pair (patch MAIN L / R into the OUTPUT, or anywhere). v0.9: OUT 1 .. OUT 4 too,
 * each channel alone after its level (before the pan): for the OUTPUT's 3 and 4 (USB AUDIO = 4 OUTS), or anywhere */
static const char *const MIX_IN[8] = {"IN 1", "IN 2", "IN 3", "IN 4", "LVL 1", "LVL 2", "LVL 3", "LVL 4"};
static const uint8_t MIX_KIND[8] = {K_AUDIO, K_AUDIO, K_AUDIO, K_AUDIO, K_MOD, K_MOD, K_MOD, K_MOD};
static const char *const MIX_OUT[6] = {"MAIN L", "MAIN R", "OUT 1", "OUT 2", "OUT 3", "OUT 4"};
static const par_t MIX_PAR[9] = {
    {"CH 1", F_DB, -60, 0, -6, 0, 0}, {"CH 2", F_DB, -60, 0, -6, 0, 0}, {"CH 3", F_DB, -60, 0, -6, 0, 0}, {"CH 4", F_DB, -60, 0, -6, 0, 0},
    {"PAN 1", F_PAN, -100, 100, 0, 0, 0}, {"PAN 2", F_PAN, -100, 100, 0, 0, 0}, {"PAN 3", F_PAN, -100, 100, 0, 0, 0},
    {"PAN 4", F_PAN, -100, 100, 0, 0, 0}, {"SUMME", F_DB, -60, 0, 0, 0, 0}};
static const uint8_t MIX_OK[6] = {K_AUDIO, K_AUDIO, K_AUDIO, K_AUDIO, K_AUDIO, K_AUDIO};
static const sect_t MIX_SECT[2] = {{"LEVELS", 4, {0, 1, 2, 3}}, {"PAN", 4, {4, 5, 6, 7}}};

static void mix_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float gl[4], gr[4], gc[4], m = bd_db(d->p[8]);
    uint32_t c, i;
    for (c = 0; c < 4u; c++) {
        float p = (float)(d->p[4 + c] + 100) * (1.0f / 800.0f), g = bd_db(d->p[c]) * m;   /* equal power */
        gl[c] = bd_sin_turn(0.25f + p) * g;
        gr[c] = bd_sin_turn(p) * g;
        gc[c] = bd_db(d->p[c]);
    }
    for (i = 0; i < n; i++) {
        float l = 0.0f, r = 0.0f;
        for (c = 0; c < 4u; c++) {
            float x = in[c][i];
            if (in[4 + c] != zbuf)
                x *= bd_clamp(1.0f + in[4 + c][i], 0.0f, 2.0f);
            l += x * gl[c];
            r += x * gr[c];
            out[2 + c][i] = x * gc[c];
        }
        out[0][i] = l;
        out[1][i] = r;
    }
}

/* ---- SCOPE: the HOME scope's input (always there, device 0, not on HOME's grid) */
static const char *const SCOPE_IN[1] = {"SCOPE"};
static const uint8_t SCOPE_KIND[1] = {K_AUDIO};
static void scope_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    uint32_t i;
    (void)d;
    (void)out;
    for (i = 0; i < n; i++)
        eng_scope[i] = in[0][i];
    eng_scope_live = in[0] != zbuf;
}

/* ---- OUTPUT: the FM-1's output, always there (like an ensemble's out in Reaktor). Whatever is patched into L or R
 * adds up; MONO sends L to both sides. After it, always (bench_render): a DC blocker and a limiter at -1 dB that can't be
 * switched off, so no patch, randomize or feedback can put out more than that */
static const char *const OUT_IN[4] = {"L", "R", "3", "4"};   /* 3, 4: USB only (USB AUDIO = 4 OUTS) */
static const uint8_t OUT_KIND[4] = {K_AUDIO, K_AUDIO, K_AUDIO, K_AUDIO};
#define OUT_NIN 4u
static const char *const OUT_LIMS[2] = {"SOFT", "CLEAN"};
static const char *const OUT_MONO[3] = {"OFF", "L→L+R", "SUM"};
static const par_t OUT_PAR[4] = {
    {"LEVEL", F_DB, -60, 0, -6, 0, 0}, {"WIDTH", F_PCT, 0, 100, 100, 0, 0}, {"LIMIT", F_ENUM, 0, 1, 0, OUT_LIMS, PF_NOMOD},
    {"MONO", F_ENUM, 0, 2, 1, OUT_MONO, PF_NOMOD}};
static const sect_t OUT_SECT[1] = {{"LEVEL", 4, {0, 1, 2, 3}}};
static volatile int32_t eng_meter[2];           /* the OUTPUT's peaks, 0..1000 (for the page), the ISR writes */

static float soft_sat(float x)                  /* a gentle saturation, |out| < 1.5 */
{
    float a = bd_clamp(x, -3.0f, 3.0f);
    return a * (27.0f + a * a) / (27.0f + 9.0f * a * a);
}
static void out_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float g = bd_db(d->p[0]), w = (float)d->p[1] * 0.01f, pl = d->st[0], pr = d->st[1];
    int mono = d->p[3], sat = d->p[2] == 0;
    int rmiss = in[1] == zbuf;
    uint32_t i;
    (void)out;
    for (i = 0; i < n; i++) {
        float l = in[0][i], r = in[1][i], m, sd;
        if (mono == 2 || (mono == 1 && rmiss)) {    /* L -> L+R when nothing comes into R; SUM: both into the middle */
            l = mono == 2 ? 0.5f * (l + r) : l;
            r = l;
        }
        m = 0.5f * (l + r);
        sd = 0.5f * (l - r) * w;
        l = (m + sd) * g;
        r = (m - sd) * g;
        if (sat) {
            l = soft_sat(l);
            r = soft_sat(r);
        }
        eng_outl[i] = l;
        eng_outr[i] = r;
        eng_out3[i] = bd_clamp(soft_sat(in[2][i] * g), -0.891f, 0.891f);
        eng_out4[i] = bd_clamp(soft_sat(in[3][i] * g), -0.891f, 0.891f);
        l = l < 0.0f ? -l : l;
        r = r < 0.0f ? -r : r;
        pl = l > pl ? l : pl * 0.9995f;
        pr = r > pr ? r : pr * 0.9995f;
    }
    d->st[0] = pl;
    d->st[1] = pr;
    eng_meter[0] = (int32_t)(bd_clamp(pl, 0.0f, 1.0f) * 1000.0f);
    eng_meter[1] = (int32_t)(bd_clamp(pr, 0.0f, 1.0f) * 1000.0f);
}

/* the safety stage after the OUTPUT: DC blocker, then a peak limiter (instant attack, 80 ms release) at -1 dB, then a
 * hard ceiling. Not a setting: it is always there */
#define LIM_CEIL 0.891f
static float lim_env, dc_xl, dc_yl, dc_xr, dc_yr;
static void safety(float *l, float *r, uint32_t n)
{
    float rel = 0.99972f;                       /* ~80 ms at 44.1 kHz */
    uint32_t i;
    for (i = 0; i < n; i++) {
        float a = l[i], b = r[i], pk, gn;
        if (a != a || b != b)                   /* (a NaN from a runaway: silence, and the filters start again) */
            a = b = dc_xl = dc_yl = dc_xr = dc_yr = lim_env = 0.0f;
        dc_yl = a - dc_xl + 0.9975f * dc_yl;
        dc_xl = a;
        dc_yr = b - dc_xr + 0.9975f * dc_yr;
        dc_xr = b;
        a = dc_yl;
        b = dc_yr;
        pk = a < 0.0f ? -a : a;
        if ((b < 0.0f ? -b : b) > pk)
            pk = b < 0.0f ? -b : b;
        lim_env = pk > lim_env ? pk : lim_env * rel;
        gn = lim_env > LIM_CEIL ? LIM_CEIL / lim_env : 1.0f;
        a *= gn;
        b *= gn;
        l[i] = bd_clamp(a, -LIM_CEIL, LIM_CEIL);
        r[i] = bd_clamp(b, -LIM_CEIL, LIM_CEIL);
    }
}

enum { T_SCOPE, T_GEN, T_NOISE, T_AMP, T_MIX, T_TIEF, T_PULSE, T_IMP, T_SH, T_FOLL, T_FILT, T_KEYS, T_TIME, T_PULSES,
       T_VOLT, T_RING, T_FSH, T_TB, T_GATE, T_GEI, T_LOG, T_CNT, T_CMP, T_ECHO, T_OUT, T_XY, T_MTX, T_FBANK, T_REV,
       T_QUANT, T_ROT, T_XF, T_SW, T_MIDI, T_COUNT };   /* (patches store these numbers: new types only ever go last) */

#include "bench_midi.h"
#include "bench_dev_v05.c"
#include "bench_dev_seq.c"
#include "bench_dev_v07.c"
#include "bench_dev_v09.c"
#include "bench_dev_v10.c"
#include "bench_dev_v12.c"
#include "bench_dev_v08.c"


static const type_t TYPES[T_COUNT] = {   /* name (English), subtitle (German) */
    {"SCOPE", "Oszillograph", FAM_SYS, 1, 0, 0, 0, SCOPE_IN, SCOPE_KIND, 0, 0, 0, 0, scope_render},
    {"OSC", "Messgenerator", FAM_SRC, 4, 6, 5, 2, GEN_IN, GEN_KIND, GEN_OUT, GEN_OK, GEN_PAR, GEN_SECT, gen_render},
    {"NOISE", "Rauschen", FAM_SRC, 2, 1, 2, 1, NOISE_IN, NOISE_KIND, NOISE_OUT, NOISE_OK, NOISE_PAR, NOISE_SECT, noise_render},
    {"AMP", "Verstärker", FAM_PROC, 2, 1, 3, 1, AMP_IN, AMP_KIND, AMP_OUT, AMP_OK, AMP_PAR, AMP_SECT, amp_render},
    {"MIXER", "Mischpult", FAM_OUT, 8, 6, 9, 2, MIX_IN, MIX_KIND, MIX_OUT, MIX_OK, MIX_PAR, MIX_SECT, mix_render},
    {"LFO", "Tiefton", FAM_MOD, 2, 5, 5, 2, TIEF_IN, TIEF_KIND, TIEF_OUT, TIEF_OK, TIEF_PAR, TIEF_SECT, tief_render},
    {"PULSE", "Impulsgenerator", FAM_MOD, 2, 2, 4, 1, PULSE_IN, PULSE_KIND, PULSE_OUT, PULSE_OK, PULSE_PAR, PULSE_SECT, pulse_render},
    {"ENVELOPE", "Impulsformer", FAM_MOD, 2, 3, 7, 2, IMP_IN, IMP_KIND, IMP_OUT, IMP_OK, IMP_PAR, IMP_SECT, imp_render},
    {"S&H", "Abtast-Halte", FAM_MOD, 2, 1, 2, 1, SH_IN, SH_KIND, SH_OUT, SH_OK, SH_PAR, SH_SECT, sh_render},
    {"FOLLOWER", "Hüllkurvenfolger", FAM_MOD, 1, 2, 4, 1, FOLL_IN, FOLL_KIND, FOLL_OUT, FOLL_OK, FOLL_PAR, FOLL_SECT, foll_render},
    {"FILTER", "Filter", FAM_PROC, 3, 4, 4, 1, FILT_IN, FILT_KIND, FILT_OUT, FILT_OK, FILT_PAR, FILT_SECT, filt_render},
    {"KEYS", "Tastatur", FAM_SRC, 0, 6, 2, 1, 0, 0, KEYS_OUT, KEYS_OK, KEYS_PAR, KEYS_SECT, keys_render},
    {"TIME", "Taktgeber", FAM_SEQ, 2, 4, 7, 2, TIME_IN, TIME_KIND, TIME_OUT, TIME_OK, TIME_PAR, TIME_SECT, time_render},
    {"PULSES", "Impulse", FAM_SEQ, 2, 2, 2, 1, PSEQ_IN, PSEQ_KIND, PSEQ_OUT, PSEQ_OK, PSEQ_PAR, PSEQ_SECT, pseq_render},
    {"VOLTAGE", "Spannung", FAM_SEQ, 3, 1, 7, 2, VSEQ_IN, VSEQ_KIND, VSEQ_OUT, VSEQ_OK, VSEQ_PAR, VSEQ_SECT, vseq_render},
    {"RING MOD", "Ringmodulator", FAM_PROC, 2, 1, 2, 1, RING_IN, RING_KIND, RING_OUT, RING_OK, RING_PAR, RING_SECT, ring_render},
    {"SHIFTER", "Frequenzumsetzer", FAM_PROC, 2, 2, 4, 1, FSH_IN, FSH_KIND, FSH_OUT, FSH_OK, FSH_PAR, FSH_SECT, fsh_render},
    {"BURST", "Tonimpulsgenerator", FAM_PROC, 2, 2, 4, 1, TB_IN, TB_KIND, TB_OUT, TB_OK, TB_PAR, TB_SECT, tb_render},
    {"GATE", "Amplitudentor", FAM_PROC, 2, 2, 4, 1, GATE_IN, GATE_KIND, GATE_OUT, GATE_OK, GATE_PAR, GATE_SECT, gate_render},
    {"GEIGER", "Geigerzähler", FAM_SRC, 1, 2, 3, 1, GEI_IN, GEI_KIND, GEI_OUT, GEI_OK, GEI_PAR, GEI_SECT, gei_render},
    {"LOGIC", "Logik", FAM_LOGIC, 2, 4, 1, 1, LOG_IN, LOG_KIND, LOG_OUT, LOG_OK, LOG_PAR, LOG_SECT, log_render},
    {"COUNTER", "Zähler", FAM_LOGIC, 2, 5, 1, 1, CNT_IN, CNT_KIND, CNT_OUT, CNT_OK, CNT_PAR, CNT_SECT, cnt_render},
    {"COMPUTER", "Analogrechner", FAM_LOGIC, 2, 6, 3, 1, CMP_IN, CMP_KIND, CMP_OUT, CMP_OK, CMP_PAR, CMP_SECT, cmp_render},
    {"ECHO", "Bandecho", FAM_PROC, 2, 4, 7, 2, ECHO_IN, ECHO_KIND, ECHO_OUT, ECHO_OK, ECHO_PAR, ECHO_SECT, echo_render},
    {"OUTPUT", "Ausgang", FAM_OUT, 4, 0, 4, 1, OUT_IN, OUT_KIND, 0, 0, OUT_PAR, OUT_SECT, out_render},
    {"XY SEQ", "Kartesisch", FAM_SEQ, 6, 6, XY_NPAR, XY_NSECT, XY_IN, XY_KIND, XY_OUT, XY_OK, XY_PAR, XY_SECT, xy_render},
    {"MATRIX", "Programmierer", FAM_SEQ, 4, 10, 5, 2, MTX_IN, MTX_KIND, MTX_OUT, MTX_OK, MTX_PAR, MTX_SECT, mtx_render},
    {"FILTERBANK", "Terzfilter", FAM_PROC, 1, 3, 10, 3, FB_IN, FB_KIND, FB_OUT, FB_OK, FB_PAR, FB_SECT, fb_render},
    {"REVERB", "Hallraum", FAM_PROC, 1, 2, 6, 2, REV_IN, REV_KIND, REV_OUT, REV_OK, REV_PAR, REV_SECT, rev_render},
    {"QUANTIZER", "Tonleiter", FAM_LOGIC, 3, 2, 4, 1, QNT_IN, QNT_KIND, QNT_OUT, QNT_OK, QNT_PAR, QNT_SECT, qnt_render},
    {"ROTARY", "Drehlautsprecher", FAM_PROC, 4, 2, 6, 2, ROT_IN, ROT_KIND, ROT_OUT, ROT_OK, ROT_PAR, ROT_SECT, rot_render},
    {"XFADE", "Überblender", FAM_PROC, 3, 2, 3, 1, XF_IN, XF_KIND, XF_OUT, XF_OK, XF_PAR, XF_SECT, xf_render},
    {"SWITCH", "Schrittschalter", FAM_LOGIC, 10, 10, 5, 2, SW_IN, SW_KIND, SW_OUT, SW_OK, SW_PAR, SW_SECT, sw_render},
    {"MIDI", "MIDI-Eingang", FAM_SRC, 0, 9, 6, 2, 0, 0, MIDI_OUT, MIDI_OK, MIDI_PAR, MIDI_SECT, midi_render},
};

#include "bench_clock.c"

/* inputs: a type's own (0 .. nin-1), then one per knob (nin + k): that knob's modulation, applied once per block */
static uint32_t in_total(const type_t *t) { return (uint32_t)t->nin + t->npar; }
static const char *in_nm(const type_t *t, uint32_t i) { return i < t->nin ? t->in_name[i] : t->par[i - t->nin].name; }
static uint32_t in_kd(const type_t *t, uint32_t i) { return i < t->nin ? t->in_kind[i] : K_MOD; }
static int in_shown(const type_t *t, uint32_t i)        /* a knob input is offered unless the type has its own input of */
{                                                       /* that name, or the knob takes no modulation */
    uint32_t k, j;
    if (i < t->nin)
        return 1;
    if (i >= in_total(t))
        return 0;
    k = i - t->nin;
    if (t->par[k].fl & PF_NOMOD)
        return 0;
    for (j = 0; j < t->nin; j++) {
        const char *a = t->in_name[j], *b = t->par[k].name;
        while (*a && *a == *b) { a++; b++; }
        if (!*a && !*b)
            return 0;
    }
    return 1;
}

static int is_seq(uint32_t type) { return type == T_TIME || type == T_PULSES || type == T_VOLT; }
static int has_steps(uint32_t type) { return is_seq(type) || type == T_XY || type == T_MTX; }

static void seq_defaults(bdev_t *d)
{
    static const int16_t V8[8] = {0, 7, -5, 12, 0, 14, -10, 5};   /* x 5 octaves / 100: about a fifth, -2/3 oct.. */
    static const int16_t ON8[8] = {1, 0, 1, 1, 0, 1, 1, 1};
    static const int16_t XY16[16] = {0, 3, 7, 10, 5, 12, 2, 7, -2, 2, 5, 12, -5, 0, 3, 5};   /* semitones from C3 */
    static const int16_t MX16[16] = {32, 10, 75, 44, 6, 91, 22, 50, 88, 40, 66, 19, 25, 70, 33, 99};
    uint32_t i;
    for (i = 0; i < SEQ_STEPS; i++) {
        d->step[0][i] = d->type == T_TIME ? 0 : d->type == T_PULSES ? ON8[i % 8] : d->type == T_XY ? XY16[i]
                      : d->type == T_MTX ? MX16[i] : V8[i % 8];
        d->step[1][i] = d->type == T_TIME ? 4 : 1;       /* TIME: every step x1 (v0.9: equal steps) */
    }
    if (d->type == T_PULSES)
        d->step[1][2] = 3;                              /* one ratchet, to hear it */
    if (d->type == T_XY) {
        d->step[1][0] = (int16_t)0xFFFF;                /* ACCESS: every location */
        d->step[1][1] = (int16_t)0xFFFF;                /* X GATES */
        d->step[1][2] = 0;                              /* Y GATES */
        for (i = 3; i < SEQ_STEPS; i++)
            d->step[1][i] = 0;
    }
}

/* ================================================================== the render (audio ISR) */
/* a knob's value with its modulation (m: the sum of what is patched into its input, times the amount): times and
 * frequencies move in octaves (+-1 = +-4 octaves), everything else across its whole range */
static int32_t par_mod(const par_t *pp, int32_t v, float m)
{
    float x;
    if (pp->fmt == F_HZ || pp->fmt == F_MS || pp->fmt == F_PER) {
        x = (float)(v < 1 ? 1 : v) * bd_exp2(bd_clamp(m, -1.0f, 1.0f) * 4.0f);
    } else {
        x = (float)v + m * (float)(pp->max - pp->min);
        x += x >= 0.0f ? 0.5f : -0.5f;
    }
    x = bd_clamp(x, (float)pp->min, (float)pp->max);
    return (int32_t)x;
}

static volatile uint8_t eng_aud;               /* v0.12: the main loop renders on its own (CHAOS listens): no MIDI in or out */
static void bench_render(float *l, float *r, uint32_t n)
{
    const route_t *rt = &routes[route_cur];
    const float *in[MAXIN];
    float *out[MAXOUT];
    int32_t keep[MAXPAR];
    uint32_t k, i, j, s;
    if (!eng_aud)
        clock_midi_in();                                /* MIDI in: clock, Start / Stop, notes (bench_clock.c) */
    for (k = 0; k < rt->n; k++) {
        uint32_t di = rt->order[k], nm = 0;
        bdev_t *d = &devs[di];
        const type_t *t = &TYPES[d->type];
        for (i = 0; i < t->nin; i++) {                     /* v0.12: each cable through its own amount */
            uint32_t ns = rt->nsrc[di][i], f = rt->first[di][i];
            if (!ns) {
                in[i] = zbuf;
            } else if (ns == 1u && rt->sra[f] == 1.0f) {
                in[i] = OBUF(rt->srcd[f], rt->srco[f]);
            } else {
                float *b = ibuf[i], a = rt->sra[f];
                const float *x = OBUF(rt->srcd[f], rt->srco[f]);
                for (j = 0; j < n; j++)
                    b[j] = x[j] * a;
                for (s = 1; s < ns; s++) {                  /* the sources add, like voltages */
                    x = OBUF(rt->srcd[f + s], rt->srco[f + s]);
                    a = rt->sra[f + s];
                    for (j = 0; j < n; j++)
                        b[j] += x[j] * a;
                }
                in[i] = b;
            }
        }
        for (i = 0; i < t->npar; i++)
            keep[i] = d->p[i];
        if (dev_locks[di]) {                                /* v0.11: recorded knobs, on their steps */
            uint32_t nl = nlocks;
            for (j = 0; j < nl; j++) {
                const lock_t *lk = &locks[j];
                if (lk->dev == di && lk->par < t->npar && lk->seq < MAXDEV && devs[lk->seq].used && devs[lk->seq].at == lk->step) {
                    d->p[lk->par] = lk->val;
                    nm++;
                }
            }
        }
        for (i = 0; i < t->npar; i++) {                     /* the knobs' own inputs: once per block */
            uint32_t ii = t->nin + i, ns = rt->nsrc[di][ii], f = rt->first[di][ii];
            float m = 0.0f;
            if (!ns)
                continue;
            for (s = 0; s < ns; s++)
                m += OBUF(rt->srcd[f + s], rt->srco[f + s])[n - 1u] * rt->sra[f + s];
            d->p[i] = par_mod(&t->par[i], d->p[i], m);      /* (the main loop can't run inside this ISR: it never */
            nm++;                                           /* sees the modulated value) */
        }
        for (i = 0; i < t->nout; i++)
            out[i] = OBUF(di, i);
        t->render(d, in, out, n);
        if (nm)
            for (i = 0; i < t->npar; i++)
                d->p[i] = keep[i];
    }
    for (j = 0; j < n; j++) {
        l[j] = eng_outl[j];
        r[j] = eng_outr[j];
    }
    safety(l, r, n);
    if (!eng_aud)
        clock_block(n);                                 /* clock out, SYNC OUT */
}

/* v0.12: CHAOS listens to a new patch before you hear it. The audio ISR renders it in place of the sound (v0.12.1: one
 * block a half, as the sound itself: no extra load; the output silent meanwhile), PLAY on and the middle key held for
 * the first half: 150 blocks (0.44 s). It measures each side's level and how noisy it is (zero crossings), and
 * bench_audio.c the most time a half took (aud_us_max), for the main loop (bench_ui.c, chaos_check). Too slow twice
 * in a row: the listen stops (aud_abort) and the patch fails, without the OVERLOAD mute. */
#define AUD_BLOCKS 150u
#define AUD_FROM 40u
static volatile uint8_t aud_on, aud_done;
static volatile int32_t aud_rl, aud_rr, aud_zc;      /* RMS x 10000 each side; zero crossings per 1000 samples */
static volatile uint32_t aud_us_max;                 /* the longest half while listening (us; bench_audio.c) */
static uint32_t aud_k, aud_ns, aud_nz, aud_held;
static float aud_el, aud_er, aud_prev;
static uint8_t aud_play;
static float aud_l[BLK] BENCH_POOL, aud_r[BLK] BENCH_POOL;
static float aud_sqrt(float x)                          /* (no libm: Newton, from above) */
{
    float g = x > 1.0f ? x : 1.0f;
    uint32_t i;
    if (x <= 0.0f)
        return 0.0f;
    for (i = 0; i < 24u; i++)
        g = 0.5f * (g + x / g);
    return g;
}
static void aud_start(void)                             /* main loop */
{
    aud_done = 0;
    aud_k = 0;
    aud_us_max = 0;
    RING_PUBLISH();
    aud_on = 1;
}
static void aud_end(void)                               /* the audio ISR: the listen is over, the panel as it was */
{
    if (aud_k) {
        eng_play = aud_play;
        keys_held = aud_held;
    }
    eng_aud = 0;
    eng_restart++;                                      /* (the sequencers from the top again) */
    aud_on = 0;
    RING_PUBLISH();
    aud_done = 1;
}
static void aud_abort(void)                             /* the audio ISR: too slow, the patch fails */
{
    if (!aud_on)
        return;
    aud_rl = aud_rr = 0;
    aud_zc = 0;
    aud_us_max = 0xFFFFu;
    aud_end();
}
static void aud_isr(void)                               /* the audio ISR, while aud_on: one block */
{
    uint32_t i;
    if (aud_k == 0u) {
        aud_play = eng_play;
        aud_held = keys_held;
        eng_play = 1;
        keys_held = 1u << 12;
        keys_trig++;
        eng_aud = 1;
        aud_el = aud_er = aud_prev = 0.0f;
        aud_ns = aud_nz = 0;
    }
    bench_render(aud_l, aud_r, BLK);
    if (aud_k == AUD_BLOCKS / 2u)
        keys_held = 0;
    if (aud_k >= AUD_FROM)
        for (i = 0; i < BLK; i++) {
            float m = aud_l[i] + aud_r[i];
            aud_el += aud_l[i] * aud_l[i];
            aud_er += aud_r[i] * aud_r[i];
            if ((m > 0.0f) != (aud_prev > 0.0f) && (m > 0.002f || m < -0.002f))
                aud_nz++;
            aud_prev = m;
            aud_ns++;
        }
    if (++aud_k >= AUD_BLOCKS) {
        float nsf = aud_ns ? (float)aud_ns : 1.0f;
        aud_rl = (int32_t)(aud_sqrt(aud_el / nsf) * 10000.0f);
        aud_rr = (int32_t)(aud_sqrt(aud_er / nsf) * 10000.0f);
        aud_zc = (int32_t)((float)aud_nz * 1000.0f / nsf);
        aud_end();
    }
}
/* the scope's signal this block: the SCOPE input, or the output when nothing is patched to it */
static const float *bench_scope_sig(const float *mainl) { return eng_scope_live ? eng_scope : mainl; }

/* ================================================================== the patch (main loop) */
static void route_build(void)
{
    route_t *rt = &routes[route_cur ^ 1u];
    uint8_t indeg[MAXDEV], done[MAXDEV];
    uint32_t i, j, k, c, m = 0;
    for (i = 0; i < MAXDEV; i++)
        indeg[i] = done[i] = 0;
    for (c = 0; c < ncab; c++)
        if (cabs[c].dd >= 0 && cabs[c].sd >= 0 && cabs[c].sd != cabs[c].dd)
            indeg[(uint8_t)cabs[c].dd]++;
    rt->n = 0;
    for (k = 0; k < MAXDEV; k++) {                      /* Kahn: sources first; a loop's devices in slot order */
        int pick = -1;
        for (i = 0; i < MAXDEV && pick < 0; i++)
            if (devs[i].used && !done[i] && !indeg[i] && i != D_OUT)
                pick = (int)i;
        for (i = 0; i < MAXDEV && pick < 0; i++)
            if (devs[i].used && !done[i] && i != D_OUT)
                pick = (int)i;
        if (pick < 0)
            break;
        done[pick] = 1;
        rt->order[rt->n++] = (uint8_t)pick;
        for (c = 0; c < ncab; c++)
            if (cabs[c].sd == pick && cabs[c].dd >= 0 && cabs[c].dd != pick && indeg[(uint8_t)cabs[c].dd])
                indeg[(uint8_t)cabs[c].dd]--;
    }
    if (devs[D_OUT].used)
        rt->order[rt->n++] = (uint8_t)D_OUT;            /* the OUTPUT last: everything patched into it is this block's */
    eng_master = -1;                                    /* the master TIME: the first one (bench_clock.c) */
    for (i = 0; i < MAXDEV && eng_master < 0; i++)
        if (devs[i].used && devs[i].type == T_TIME)
            eng_master = (int8_t)i;
    for (i = 0; i < MAXDEV; i++)
        for (j = 0; j < MAXIN; j++) {
            rt->first[i][j] = (uint8_t)m;
            rt->nsrc[i][j] = 0;
            if (!devs[i].used || j >= in_total(&TYPES[devs[i].type]))
                continue;
            for (c = 0; c < ncab && m < MAXCAB; c++)
                if (cabs[c].dd == (int8_t)i && cabs[c].di == (int8_t)j && cabs[c].sd >= 0 && devs[(uint8_t)cabs[c].sd].used &&
                    cabs[c].so < (int8_t)TYPES[devs[(uint8_t)cabs[c].sd].type].nout) {
                    rt->srcd[m] = (uint8_t)cabs[c].sd;
                    rt->srco[m] = (uint8_t)cabs[c].so;
                    rt->sra[m] = j < TYPES[devs[i].type].nin && TYPES[devs[i].type].in_kind[j] == K_PULSE ? 1.0f
                                                                                                       : (float)cabs[c].am * 0.01f;
                    m++;
                    rt->nsrc[i][j]++;
                }
        }
    RING_PUBLISH();
    route_cur ^= 1u;                                    /* the ISR takes it at its next block */
    RING_PUBLISH();
    eng_overload = 0;                                   /* (v0.12.1: the patch changed: try the sound again; still too
                                                           heavy, the ISR mutes it again within 6 ms) */
}

static uint32_t ob_free(void)
{
    uint32_t i, n = 0;
    for (i = 0; i < OB_N; i++)
        n += !ob_used[i];
    return n;
}
static uint32_t dev_count(void)                         /* the devices on HOME (not the SCOPE, not the OUTPUT) */
{
    uint32_t i, n = 0;
    for (i = 2; i < MAXDEV; i++)
        n += devs[i].used;
    return n;
}

static int dev_add_at(uint32_t i, uint32_t type, uint32_t num)
{
    bdev_t *d = &devs[i];
    const type_t *t = &TYPES[type];
    uint32_t j, k;
    if (i >= MAXDEV || d->used || type >= T_COUNT || ob_free() < t->nout)
        return -1;
    for (k = 0; k < MAXOUT; k++) {
        obi[i][k] = 0;
        if (k < t->nout) {
            for (j = 0; ob_used[j]; j++)
                ;
            ob_used[j] = 1;
            obi[i][k] = (uint8_t)j;
            for (j = 0; j < BLK; j++)
                OBUF(i, k)[j] = 0.0f;
        }
    }
    for (j = 0; j < 16u; j++)
        d->st[j] = 0.0f;
    for (j = 0; j < 12u; j++)
        d->vis[j] = 0;
    d->touch = 0;
    d->type = (uint8_t)type;
    d->num = (uint8_t)num;
    d->rnd = 0x2545F491u * (i + 1u);
    for (k = 0; k < MAXPAR; k++)
        d->p[k] = k < t->npar ? t->par[k].def : 0;
    for (k = 0; k < MAXIN; k++)
        d->amt[k] = 100;
    d->at = 0;
    seq_defaults(d);
    dev_state_clear(d, i);                              /* the devices' own buffers (bench_dev_v07.c, _v08.c) */
    d->used = 1;
    return (int)i;
}

static int dev_add(uint32_t type)
{
    uint32_t i, num = 1;
    for (i = 0; i < MAXDEV; i++)
        if (devs[i].used && devs[i].type == type && devs[i].num >= num)
            num = devs[i].num + 1u;
    for (i = type == T_SCOPE ? 0u : type == T_OUT ? D_OUT : 2u; i < MAXDEV; i++)
        if (!devs[i].used)
            return dev_add_at(i, type, num);
    return -1;
}

static void wait_blocks(uint32_t n)                     /* the ISR has finished with the old routing */
{
    uint32_t h = eng_halves, t0 = fm1_ms;
    while (eng_run && eng_halves - h < n && fm1_ms - t0 < 50u)
        fm1_wdt_feed();
}

static void dev_free(uint32_t di)                       /* (after the ISR has stopped using it) */
{
    uint32_t k;
    for (k = 0; k < TYPES[devs[di].type].nout; k++)
        ob_used[obi[di][k]] = 0;
    devs[di].used = 0;
}

static void dev_remove(uint32_t di)
{
    uint32_t c, k = 0;
    if (di < 2u || di >= MAXDEV || !devs[di].used)
        return;                                         /* (the SCOPE and the OUTPUT stay) */
    for (c = 0; c < ncab; c++)
        if (cabs[c].sd != (int8_t)di && cabs[c].dd != (int8_t)di)
            cabs[k++] = cabs[c];
    ncab = k;
    locks_drop(di);
    devs[di].used = 0;
    route_build();
    wait_blocks(2);
    devs[di].used = 1;
    dev_free(di);
}

static void devs_clear(void)                            /* every device gone (the ISR must not be rendering: eng_run 0, */
{                                                       /* or after route_build with nothing and wait_blocks) */
    uint32_t i;
    for (i = 0; i < MAXDEV; i++)
        if (devs[i].used)
            dev_free(i);
    for (i = 0; i < OB_N; i++)
        ob_used[i] = 0;
    ncab = 0;
    locks_clear();
}

static int cab_add(int sd, int so, int dd, int di)
{
    if (ncab >= MAXCAB)
        return -1;
    cabs[ncab].sd = (int8_t)sd;
    cabs[ncab].so = (int8_t)so;
    cabs[ncab].dd = (int8_t)dd;
    cabs[ncab].di = (int8_t)di;
    cabs[ncab].am = (int8_t)(dd >= 0 && dd < MAXDEV && di >= 0 && di < MAXIN ? devs[dd].amt[di] : 100);   /* the input's own */
    return (int)ncab++;
}
/* an input's amount: for its cables now, and for the next one patched in (the generators and DICE use it) */
static void in_amt_set(uint32_t di, uint32_t in, int32_t a)
{
    uint32_t c;
    devs[di].amt[in] = (int16_t)a;
    for (c = 0; c < ncab; c++)
        if (cabs[c].dd == (int8_t)di && cabs[c].di == (int8_t)in)
            cabs[c].am = (int8_t)a;
}
static void cab_cleanup(void)                           /* cables left at "-" go */
{
    uint32_t c, k = 0;
    for (c = 0; c < ncab; c++)
        if (cabs[c].dd >= 0 && cabs[c].sd >= 0)
            cabs[k++] = cabs[c];
    ncab = k;
}
static int cab_exists(int sd, int so, int dd, int di, int except)
{
    uint32_t c;
    for (c = 0; c < ncab; c++)
        if ((int)c != except && cabs[c].sd == sd && cabs[c].so == so && cabs[c].dd == dd && cabs[c].di == di)
            return 1;
    return 0;
}

/* the starter patch: TIME clocks PULSES (its GATE holds the envelope open) and VOLTAGE (into the pitch); the envelope
 * opens the amplifier and sweeps a low-pass filter on a cross-modulated oscillator pair and a little noise; an LFO
 * drifts the filter; the keys also fire the envelope and transpose. AMP 1 goes straight to the OUTPUT */
static void patch_reset_devs(void)
{
    route_t *rt = &routes[route_cur ^ 1u];
    rt->n = 0;                                          /* nothing renders while the devices are rebuilt */
    RING_PUBLISH();
    route_cur ^= 1u;
    RING_PUBLISH();
    wait_blocks(2);
    devs_clear();
    dev_add(T_SCOPE);
    dev_add(T_OUT);
}
static void patch_default(void)
{
    int sc, g1, g2, nz, amp, kb, ev, tf, fl, tm, ps, vs;
    patch_reset_devs();
    sc = 0;
    tm = dev_add(T_TIME);
    ps = dev_add(T_PULSES);
    vs = dev_add(T_VOLT);
    kb = dev_add(T_KEYS);
    tf = dev_add(T_TIEF);
    g1 = dev_add(T_GEN);
    g2 = dev_add(T_GEN);
    nz = dev_add(T_NOISE);
    ev = dev_add(T_IMP);
    fl = dev_add(T_FILT);
    amp = dev_add(T_AMP);
    devs[tf].p[0] = 3;                                  /* LFO 1: 0.3 Hz */
    devs[g1].p[0] = 2200;                               /* OSC 1: 220 Hz, a little drift */
    devs[g1].p[2] = 20;
    devs[g2].p[0] = 3300;                               /* OSC 2: 330 Hz, TRI */
    devs[g2].p[3] = 3;
    devs[nz].p[1] = -30;
    devs[ev].p[0] = 5;                                  /* ENVELOPE 1: ADSR, 5 ms / 180 ms / 40 % / 260 ms */
    devs[ev].p[1] = 180;
    devs[ev].p[2] = 40;
    devs[ev].p[3] = 260;
    devs[ev].p[5] = 1;
    devs[fl].p[0] = 8000;                               /* FILTER 1: LOW, 800 Hz, RES 2.5 */
    devs[fl].p[1] = 25;
    devs[fl].p[2] = 2;
    devs[amp].p[0] = 0;                                 /* AMP 1 opens only by the envelope */
    devs[amp].p[2] = -3;
    cab_add(tm, 1, ps, 0);                              /* TIME STEP  -> PULSES STEP */
    cab_add(tm, 2, ps, 1);                              /* TIME PHASE -> PULSES PHASE */
    cab_add(tm, 1, vs, 0);                              /* TIME STEP  -> VOLTAGE STEP */
    cab_add(ps, 1, ev, 0);                              /* PULSES GATE -> ENVELOPE TRIG (the gate's length is heard) */
    cab_add(kb, 0, ev, 0);                              /* KEYS GATE -> ENVELOPE TRIG (adds) */
    cab_add(vs, 0, g1, 0);                              /* VOLTAGE -> OSC 1 FREQ */
    cab_add(kb, 2, g1, 0);                              /* KEYS PITCH -> OSC 1 FREQ (adds) */
    cab_add(g2, 1, g1, 1);                              /* OSC 2 SIN -> OSC 1 FM */
    in_amt_set(g1, 1, 20);
    cab_add(g1, 3, fl, 0);                              /* OSC 1 SAW -> FILTER 1 */
    cab_add(nz, 0, fl, 0);                              /* NOISE 1 -> FILTER 1 (adds) */
    cab_add(tf, 0, fl, 1);                              /* LFO 1 -> FILTER 1 FREQ */
    in_amt_set(fl, 1, 30);
    cab_add(ev, 0, fl, 1);                              /* ENVELOPE 1 -> FILTER 1 FREQ (adds) */
    cab_add(fl, 0, amp, 0);                             /* FILTER 1 -> AMP 1 SIGNAL */
    cab_add(ev, 0, amp, 1);                             /* ENVELOPE 1 -> AMP 1 GAIN */
    cab_add(amp, 0, (int)D_OUT, 0);                     /* AMP 1 -> OUTPUT L (MONO: L to both sides) */
    cab_add(amp, 0, sc, 0);                             /* AMP 1 -> SCOPE */
    eng_play = 0;                                       /* PLAY starts it */
    route_build();
}
