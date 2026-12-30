/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the M-VAVE FM-1. Copyright (C) 2026 Stephen (BENCH).
 * bench_dev_v07.c: the devices added in v0.7 (included by bench_engine.c, before the type table).
 * RING MOD, FREQ SHIFTER, TONE BURST, GATE (amplitude gate), GEIGER (counter), LOGIC, COUNTER, COMPUTER (analog
 * computer) and ECHO (tape echo; one per patch: it owns the one delay line). */

static inline float bd_soft(float x) { return x / (1.0f + (x < 0.0f ? -x : x)); }   /* a soft clip, -1..1 */
static inline int edge_up(float v, float *last)
{
    int e = v > 0.5f && *last <= 0.5f;
    *last = v;
    return e;
}

/* ---- RING MOD (Ringmodulator): X x Y, with some of X leaking through (BALANCED: none) */
static const char *const RING_IN[2] = {"X", "Y"};
static const uint8_t RING_KIND[2] = {K_AUDIO, K_AUDIO};
static const char *const RING_OUT[1] = {"OUT"};
static const uint8_t RING_OK[1] = {K_AUDIO};
static const par_t RING_PAR[2] = {{"LEAK", F_PCT, 0, 100, 0, 0, 0}, {"LEVEL", F_DB, -60, 6, 0, 0, 0}};
static const sect_t RING_SECT[1] = {{"MAIN", 2, {0, 1}}};

static void ring_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float leak = (float)d->p[0] * 0.01f, lvl = bd_db(d->p[1]);
    uint32_t i;
    for (i = 0; i < n; i++)
        out[0][i] = (in[0][i] * in[1][i] + leak * in[0][i]) * lvl;
}

/* ---- FREQ SHIFTER (Frequenzumsetzer): every partial moved by the same number of Hz (not a pitch shift).
 * Two allpass chains make a 90-degree pair, a quadrature oscillator moves it up (UP) and down (DOWN). */
static const char *const RANGES[3] = {"X1", "X10", "X100"};
static const char *const FSH_IN[2] = {"SIGNAL", "SHIFT"};
static const uint8_t FSH_KIND[2] = {K_AUDIO, K_MOD};
static const char *const FSH_OUT[2] = {"UP", "DOWN"};
static const uint8_t FSH_OK[2] = {K_AUDIO, K_AUDIO};
static const par_t FSH_PAR[4] = {
    {"SHIFT", F_SHZ, -1000, 1000, 50, 0, 0}, {"RANGE", F_ENUM, 0, 2, 0, RANGES, 0},
    {"MIX", F_PCT, 0, 100, 100, 0, 0}, {"LEVEL", F_DB, -60, 6, 0, 0, 0}};
static const sect_t FSH_SECT[1] = {{"MAIN", 4, {0, 1, 2, 3}}};

static float ap_chain(const float *c, float *z, float x)   /* four first-order allpasses; z: 8 floats (x1, y1) */
{
    uint32_t k;
    for (k = 0; k < 4u; k++) {
        float y = c[k] * (x - z[2u * k + 1u]) + z[2u * k];
        z[2u * k] = x;
        z[2u * k + 1u] = y;
        x = y;
    }
    return x;
}
static const float HIL_A[4] = {0.47940086558884f, 0.87621849353931f, 0.97659758950819f, 0.99749925593555f};
static const float HIL_B[4] = {0.16175849836770f, 0.73302893234149f, 0.94534970032911f, 0.99059915668453f};

typedef struct { float za[8], zb[8], dly, ph; } fsh_t;
static fsh_t fsh_state[MAXDEV] BENCH_POOL;

static void fsh_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    fsh_t *s = &fsh_state[d - devs];
    float base = (float)d->p[0] * (d->p[1] == 2 ? 100.0f : d->p[1] == 1 ? 10.0f : 1.0f) * 0.1f;
    float mix = (float)d->p[2] * 0.01f, lvl = bd_db(d->p[3]), ph = s->ph;
    int fm = in[1] != zbuf;
    uint32_t i;
    for (i = 0; i < n; i++) {
        float x = in[0][i], re, im, c, sn, f = fm ? base + in[1][i] * 500.0f : base;
        re = s->dly;                                     /* the A chain, one sample late, against the B chain */
        s->dly = ap_chain(HIL_A, s->za, x);
        im = ap_chain(HIL_B, s->zb, x);
        ph += f * (1.0f / FS_F);
        ph -= (float)(int32_t)ph;
        if (ph < 0.0f)
            ph += 1.0f;
        c = bd_sin_turn(ph + 0.25f >= 1.0f ? ph - 0.75f : ph + 0.25f);
        sn = bd_sin_turn(ph);
        out[0][i] = ((re * c - im * sn) * mix + x * (1.0f - mix)) * lvl;
        out[1][i] = ((re * c + im * sn) * mix + x * (1.0f - mix)) * lvl;
    }
    s->ph = ph;
}

/* ---- TONE BURST (Tonimpulsgenerator): lets OPEN cycles through, then holds CLOSED cycles back. The cycles are
 * the CLOCK's pulses, or, with nothing on CLOCK, the signal's own rising zero crossings */
static const char *const TB_IN[2] = {"SIGNAL", "CLOCK"};
static const uint8_t TB_KIND[2] = {K_AUDIO, K_PULSE};
static const char *const TB_OUT[2] = {"OUT", "GATE"};
static const uint8_t TB_OK[2] = {K_AUDIO, K_PULSE};
static const par_t TB_PAR[4] = {
    {"OPEN", F_INT, 1, 64, 4, 0, 0}, {"CLOSED", F_INT, 0, 64, 4, 0, 0}, {"FADE", F_MS, 1, 50, 2, 0, 0}, {"LEVEL", F_DB, -60, 6, 0, 0, 0}};
static const sect_t TB_SECT[1] = {{"MAIN", 4, {0, 1, 2, 3}}};

static void tb_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float cnt = d->st[0], g = d->st[1], lc = d->st[2], lx = d->st[3], lvl = bd_db(d->p[3]);
    float fc = bd_clamp(4.0f / MS_SAMPLES(d->p[2]), 0.0f, 1.0f);
    int32_t open = d->p[0], per = d->p[0] + d->p[1];
    int ownclk = in[1] == zbuf;
    uint32_t i;
    for (i = 0; i < n; i++) {
        float x = in[0][i];
        int tick = ownclk ? (x > 0.0f && lx <= 0.0f) : edge_up(in[1][i], &lc);
        lx = x;
        if (tick) {
            cnt += 1.0f;
            if (cnt >= (float)per)
                cnt = 0.0f;
        }
        g += (((int32_t)cnt < open ? 1.0f : 0.0f) - g) * fc;
        out[0][i] = x * g * lvl;
        out[1][i] = (int32_t)cnt < open ? 1.0f : 0.0f;
    }
    d->st[0] = cnt; d->st[1] = g; d->st[2] = lc; d->st[3] = lx;
}

/* ---- GATE (Amplitudentor): opens while the signal is louder than THRESHOLD */
static const char *const GATE_IN[2] = {"SIGNAL", "THRESH"};
static const uint8_t GATE_KIND[2] = {K_AUDIO, K_MOD};
static const char *const GATE_OUT[2] = {"OUT", "GATE"};
static const uint8_t GATE_OK[2] = {K_AUDIO, K_PULSE};
static const par_t GATE_PAR[4] = {
    {"THRESH", F_PCT, 0, 100, 10, 0, 0}, {"ATTACK", F_MS, 1, 200, 2, 0, 0},
    {"RELEASE", F_MS, 1, 2000, 80, 0, 0}, {"LEVEL", F_DB, -60, 6, 0, 0, 0}};
static const sect_t GATE_SECT[1] = {{"MAIN", 4, {0, 1, 2, 3}}};

static void gate_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float env = d->st[0], g = d->st[1], lvl = bd_db(d->p[3]);
    float ca = bd_clamp(4.0f / MS_SAMPLES(d->p[1]), 0.0f, 1.0f), cr = bd_clamp(4.0f / MS_SAMPLES(d->p[2]), 0.0f, 1.0f);
    float ce = bd_clamp(4.0f / MS_SAMPLES(5), 0.0f, 1.0f);
    uint32_t i;
    for (i = 0; i < n; i++) {
        float x = in[0][i], ax = x < 0.0f ? -x : x, th = (float)d->p[0] * 0.01f, open;
        if (in[1] != zbuf)
            th = bd_clamp(th + in[1][i], 0.0f, 1.0f);
        env += (ax - env) * (ax > env ? 1.0f : ce);
        open = env > th ? 1.0f : 0.0f;
        g += (open - g) * (open > g ? ca : cr);
        out[0][i] = x * g * lvl;
        out[1][i] = open;
    }
    d->st[0] = env; d->st[1] = g;
}

/* ---- GEIGER (Geigerzähler): clicks at random, RATE a second on average; BURST makes them come in clusters */
static const char *const GEI_IN[1] = {"RATE"};
static const uint8_t GEI_KIND[1] = {K_MOD};
static const char *const GEI_OUT[2] = {"CLICK", "TRIG"};
static const uint8_t GEI_OK[2] = {K_AUDIO, K_PULSE};
static const par_t GEI_PAR[3] = {{"RATE", F_HZ, 1, 2000, 40, 0, 0}, {"BURST", F_PCT, 0, 100, 20, 0, 0}, {"LEVEL", F_DB, -60, 0, -6, 0, 0}};
static const sect_t GEI_SECT[1] = {{"MAIN", 3, {0, 1, 2}}};

static void gei_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float env = d->st[0], tc = d->st[1], hot = d->st[2], lvl = bd_db(d->p[2]);
    float rate = (float)d->p[0] * 0.1f, burst = (float)d->p[1] * 0.01f;
    uint32_t i;
    if (!d->rnd)
        d->rnd = 0x6A09E667u;
    if (in[0] != zbuf)
        rate *= bd_exp2(in[0][0] * 5.0f);
    for (i = 0; i < n; i++) {
        float p = (rate * (1.0f + hot * 40.0f * burst)) * (1.0f / FS_F), u = bd_noise(&d->rnd) * 0.5f + 0.5f;
        if (u < p) {
            env = 1.0f;
            tc = MS_SAMPLES(2);
            hot = 1.0f;                                 /* a click makes the next ones likelier for a while */
        }
        hot *= 0.9995f;
        out[0][i] = bd_noise(&d->rnd) * env * lvl;
        out[1][i] = tc > 0.0f ? 1.0f : 0.0f;
        env *= 0.93f;
        if (tc > 0.0f)
            tc -= 1.0f;
    }
    d->st[0] = env; d->st[1] = tc; d->st[2] = hot;
}

/* ---- LOGIC (Logik): A and B as true above THRESHOLD */
static const char *const LOG_IN[2] = {"A", "B"};
static const uint8_t LOG_KIND[2] = {K_PULSE, K_PULSE};
static const char *const LOG_OUT[4] = {"AND", "OR", "XOR", "NOT A"};
static const uint8_t LOG_OK[4] = {K_PULSE, K_PULSE, K_PULSE, K_PULSE};
static const par_t LOG_PAR[1] = {{"THRESH", F_PCT, 1, 99, 50, 0, 0}};
static const sect_t LOG_SECT[1] = {{"MAIN", 1, {0}}};

static void log_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float th = (float)d->p[0] * 0.01f;
    uint32_t i;
    for (i = 0; i < n; i++) {
        int a = in[0][i] > th, b = in[1][i] > th;
        out[0][i] = (float)(a && b);
        out[1][i] = (float)(a || b);
        out[2][i] = (float)(a != b);
        out[3][i] = (float)!a;
    }
}

/* ---- COUNTER (Zähler): counts CLOCK pulses; /N high for the first half of every N, /2 /4 /8 binary */
static const char *const CNT_IN[2] = {"CLOCK", "RESET"};
static const uint8_t CNT_KIND[2] = {K_PULSE, K_PULSE};
static const char *const CNT_OUT[5] = {"/N", "/2", "/4", "/8", "COUNT"};
static const uint8_t CNT_OK[5] = {K_PULSE, K_PULSE, K_PULSE, K_PULSE, K_MOD};
static const par_t CNT_PAR[1] = {{"DIVIDE", F_INT, 2, 16, 3, 0, 0}};
static const sect_t CNT_SECT[1] = {{"MAIN", 1, {0}}};

static void cnt_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float lc = d->st[1], lr = d->st[2];
    uint32_t c = (uint32_t)d->st[0], N = (uint32_t)d->p[0], i;
    for (i = 0; i < n; i++) {
        if (edge_up(in[1][i], &lr))
            c = 0;
        if (edge_up(in[0][i], &lc))
            c++;
        out[0][i] = (c % N) < (N + 1u) / 2u ? 1.0f : 0.0f;
        out[1][i] = (float)(c & 1u);                    /* /2: changes with every pulse, a cycle every 2 */
        out[2][i] = (float)((c >> 1) & 1u);
        out[3][i] = (float)((c >> 2) & 1u);
        out[4][i] = (float)(c % N) / (float)N;
    }
    d->st[0] = (float)(c & 0xFFFFu); d->st[1] = lc; d->st[2] = lr;
}

/* ---- COMPUTER (Analogrechner): A and B scaled, then sum, difference, product, min, max, |A| */
static const char *const CMP_IN[2] = {"A", "B"};
static const uint8_t CMP_KIND[2] = {K_MOD, K_MOD};
static const char *const CMP_OUT[6] = {"SUM", "DIFF", "PROD", "MIN", "MAX", "ABS A"};
static const uint8_t CMP_OK[6] = {K_MOD, K_MOD, K_MOD, K_MOD, K_MOD, K_MOD};
static const par_t CMP_PAR[3] = {
    {"GAIN A", F_PCT, -200, 200, 100, 0, 0}, {"GAIN B", F_PCT, -200, 200, 100, 0, 0}, {"OFFSET", F_PCT, -100, 100, 0, 0, 0}};
static const sect_t CMP_SECT[1] = {{"MAIN", 3, {0, 1, 2}}};

static void cmp_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float ga = (float)d->p[0] * 0.01f, gb = (float)d->p[1] * 0.01f, of = (float)d->p[2] * 0.01f;
    uint32_t i;
    for (i = 0; i < n; i++) {
        float a = in[0][i] * ga, b = in[1][i] * gb;
        out[0][i] = a + b + of;
        out[1][i] = a - b + of;
        out[2][i] = a * b + of;
        out[3][i] = (a < b ? a : b) + of;
        out[4][i] = (a > b ? a : b) + of;
        out[5][i] = (a < 0.0f ? -a : a) + of;
    }
}

/* ---- ECHO (Bandecho): one delay line (1 s, 16 bit), one per patch. v0.9: TYPE
 *  TAPE       feedback through a darkening, saturating loop, a little wow (v0.8's echo)
 *  BBD        a bucket-brigade chip: darker each repeat, a little clock hiss, a faster wobble, up to 600 ms
 *  DIGITAL    clean and bright, no wow, hard-limited feedback
 *  PING-PONG  two lines (up to 500 ms each): the repeats go L, R, L ... (outputs L and R) */
#define ECHO_N 44118u
#define ECHO_H (ECHO_N / 2u)
static int16_t echo_buf[ECHO_N] BENCH_POOL;
static const char *const ECHO_IN[2] = {"SIGNAL", "TIME"};
static const uint8_t ECHO_KIND[2] = {K_AUDIO, K_MOD};
static const char *const ECHO_OUT[4] = {"OUT", "WET", "L", "R"};
static const uint8_t ECHO_OK[4] = {K_AUDIO, K_AUDIO, K_AUDIO, K_AUDIO};
static const char *const ECHO_TYPES[4] = {"TAPE", "BBD", "DIGITAL", "PING-PONG"};
static const par_t ECHO_PAR[7] = {
    {"TIME", F_MS, 10, 1000, 300, 0, 0}, {"FEEDBACK", F_PCT, 0, 110, 45, 0, 0}, {"TONE", F_PCT, 0, 100, 60, 0, 0},
    {"MIX", F_PCT, 0, 100, 35, 0, 0}, {"WOW", F_PCT, 0, 100, 15, 0, 0}, {"LEVEL", F_DB, -60, 6, 0, 0, 0},
    {"TYPE", F_ENUM, 0, 3, 0, ECHO_TYPES, PF_NOMOD}};
static const sect_t ECHO_SECT[2] = {{"MAIN", 4, {6, 0, 1, 3}}, {"TONE", 3, {2, 4, 5}}};

static float echo_tap(uint32_t base, uint32_t len, uint32_t w, float back)
{
    float pos = (float)w - back, fr, a, b;
    uint32_t ip;
    while (pos < 0.0f)
        pos += (float)len;
    ip = (uint32_t)pos;
    fr = pos - (float)ip;
    a = (float)echo_buf[base + ip % len];
    b = (float)echo_buf[base + (ip + 1u) % len];
    return (a + (b - a) * fr) * (1.0f / 32767.0f);
}

static void echo_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float lpr = d->st[0], dt = d->st[1], wph = d->st[2], lp = d->st[3], lp2 = d->st[5];
    int type = d->p[6];
    float fb = (float)d->p[1] * 0.01f, tone = 0.05f + 0.95f * (float)d->p[2] * 0.01f * (float)d->p[2] * 0.01f;
    float mix = (float)d->p[3] * 0.01f, wow = (float)d->p[4] * 0.01f * 40.0f, lvl = bd_db(d->p[5]);
    float target = MS_SAMPLES(d->p[0]), wrate = 0.6f, maxd = (float)(ECHO_N - 4u);
    uint32_t w = (uint32_t)d->st[4], i, len = type == 3 ? ECHO_H : ECHO_N;
    if ((int)d->st[6] != type + 1) {                    /* a new type: the line starts empty */
        for (i = 0; i < ECHO_N; i++)
            echo_buf[i] = 0;
        d->st[6] = (float)(type + 1);
        w = 0;
        lp = lp2 = lpr = 0.0f;
    }
    if (type == 1) {                                    /* BBD */
        tone = tone * 0.4f + 0.02f;
        wow *= 0.15f;
        wrate = 3.1f;
        maxd = MS_SAMPLES(600);
    } else if (type == 2) {                             /* DIGITAL */
        tone = 1.0f;
        wow = 0.0f;
    } else if (type == 3) {                             /* PING-PONG */
        maxd = (float)(ECHO_H - 4u);
    }
    if (in[1] != zbuf)
        target *= bd_exp2(in[1][0] * 2.0f);             /* TIME in: +-1 = 4x longer / shorter */
    target = bd_clamp(target, 32.0f, maxd);
    if (dt < 1.0f)
        dt = target;
    if (w >= len)
        w = 0;
    for (i = 0; i < n; i++) {
        float x = in[0][i], y, s, back;
        dt += (target - dt) * 0.0005f;                  /* a time change glides, like a tape speed change */
        wph += wrate / FS_F;
        if (wph >= 1.0f)
            wph -= 1.0f;
        back = dt + wow * (1.0f + bd_sin_turn(wph));
        y = echo_tap(0, len, w, back);
        lp += (y - lp) * tone;                          /* each repeat darker (TAPE, BBD) */
        if (type == 1) {
            lp2 += (lp - lp2) * (tone + 0.1f);
            s = bd_soft(x + lp2 * fb) + bd_noise(&d->rnd) * 0.0006f;   /* (the clock's hiss) */
            echo_buf[w] = (int16_t)(bd_clamp(s, -1.0f, 1.0f) * 32767.0f);
            out[1][i] = lp2 * lvl;
            out[0][i] = out[2][i] = out[3][i] = (x * (1.0f - mix) + lp2 * mix) * lvl;
        } else if (type == 3) {
            float yr = echo_tap(ECHO_H, ECHO_H, w, back);
            lpr += (yr - lpr) * tone;
            echo_buf[w] = (int16_t)(bd_soft(x + lpr * fb) * 32767.0f);              /* L: the input, and R's repeats */
            echo_buf[ECHO_H + w] = (int16_t)(bd_soft(lp) * 32767.0f);              /* R: L's repeats */
            out[1][i] = (lp + lpr) * 0.5f * lvl;
            out[2][i] = (x * (1.0f - mix) + lp * mix) * lvl;
            out[3][i] = (x * (1.0f - mix) + lpr * mix) * lvl;
            out[0][i] = (x * (1.0f - mix) + (lp + lpr) * 0.5f * mix) * lvl;
        } else {
            s = type == 2 ? bd_clamp(x + lp * fb, -1.0f, 1.0f) : bd_soft(x + lp * fb);
            echo_buf[w] = (int16_t)(s * 32767.0f);
            out[1][i] = lp * lvl;
            out[0][i] = out[2][i] = out[3][i] = (x * (1.0f - mix) + lp * mix) * lvl;
        }
        w = w + 1u >= len ? 0u : w + 1u;
    }
    d->st[0] = lpr; d->st[1] = dt; d->st[2] = wph; d->st[3] = lp; d->st[4] = (float)w; d->st[5] = lp2;
}
