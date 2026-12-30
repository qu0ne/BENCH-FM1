/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the M-VAVE FM-1. Copyright (C) 2026 Stephen (BENCH).
 * bench_dev_seq.c: the three sequencers (included by bench_engine.c, before the type table).
 * TIME is the clock: each step has its own duration (milliseconds, or quarters of BASE), and it puts out a pulse at
 * each step, the step number, the phase inside the step and the step's length. PULSES and VOLTAGE follow TIME through
 * their STEP and PHASE inputs: they have no clock of their own, so they go where TIME goes, in its direction.
 * They run while PLAY is on (eng_play). Steps live in bdev.step[][] (main loop); the step playing goes back in bdev.at. */

#define SEQ_STEPS 16

/* ---- TIME (Taktgeber). v0.9: one RATE for every step (a 16th: 4 steps = a beat), shown as MS, HZ or BPM; each step
 * stretches by a RATIO (quarters: 4 = x1, the default: all equal). SYNC MIDI: the steps follow a MIDI clock (TRS or USB)
 * at a division (DIV) while one comes in, else they run on RATE. A restart (PLAY, MIDI Start, SEL + PLAY) puts every
 * TIME back on its first step. BASE (p[3]) is v0.8's base time, kept only so old patches load (it is not shown) */
static const char *const DIRS[4] = {"FWD", "BWD", "PING", "RAND"};
static const char *const UNITS[3] = {"MS", "HZ", "BPM"};
static const char *const SYNCS[2] = {"FREE", "MIDI"};
static const char *const DIVS[8] = {"1/32", "1/16", "1/8", "1/4", "1/2", "1 BAR", "1/16T", "1/8T"};
static const uint8_t DIV_TICKS[8] = {3, 6, 12, 24, 48, 96, 4, 8};   /* MIDI clocks (24 a beat) per x1 step */
static const char *const TIME_IN[2] = {"RATE", "RESET"};
static const uint8_t TIME_KIND[2] = {K_MOD, K_PULSE};
static const char *const TIME_OUT[4] = {"PULSE", "STEP", "PHASE", "LENGTH"};
static const uint8_t TIME_OK[4] = {K_PULSE, K_MOD, K_MOD, K_MOD};
#define TP_RATE 4
#define TP_SYNC 5
#define TP_DIV 6
#define TIME_RATE_DEF 12500                 /* the step in 10 us: 125 ms = 120 BPM in 16ths */
static const par_t TIME_PAR[7] = {
    {"LENGTH", F_INT, 1, 16, 8, 0, 0}, {"DIR", F_ENUM, 0, 3, 0, DIRS, 0}, {"UNIT", F_ENUM, 0, 2, 2, UNITS, PF_NOMOD},
    {"BASE", F_MS, 10, 4000, 250, 0, PF_NOMOD}, {"RATE", F_PER, 1000, 400000, TIME_RATE_DEF, 0, 0},
    {"SYNC", F_ENUM, 0, 1, 0, SYNCS, PF_NOMOD}, {"DIV", F_ENUM, 0, 7, 1, DIVS, PF_NOMOD}};
static const sect_t TIME_SECT[2] = {{"STEPS", 4, {IT_S | 1, IT_S | 2, 0, 1}}, {"CLOCK", 4, {2, TP_RATE, TP_SYNC, TP_DIV}}};

/* the MIDI clock, as the audio ISR sees it this block (bench_clock.c sets them before the devices render) */
static uint32_t clk_new;                    /* MIDI clocks that came in since the last block */
static float clk_est = 920.0f;              /* samples per clock (measured; 120 BPM until one comes) */
static float clk_since;                     /* samples since the last clock */
static uint8_t clk_live;                    /* a clock came in during the last half second */
static volatile uint32_t eng_restart;       /* bumped by PLAY, MIDI Start, SEL + PLAY: every sequencer to its start */

static uint32_t time_ratio(const bdev_t *d, uint32_t i)   /* quarters, 1..16 (4 = x1) */
{
    int32_t r = d->step[1][i];
    return (uint32_t)(r < 1 ? 1 : r > 16 ? 16 : r);
}
static float time_step_samples(const bdev_t *d, uint32_t i, float rate)
{
    float s = (float)d->p[TP_RATE] * (FS_F / 100000.0f) * (float)time_ratio(d, i) * 0.25f / rate;
    return s < 64.0f ? 64.0f : s;
}

static void time_next(bdev_t *d, int32_t *idx, int32_t *dir, int32_t len)
{
    switch (d->p[1]) {
    case 1: *idx = *idx > 0 ? *idx - 1 : len - 1; break;
    case 2:
        if (len > 1) {
            if (*idx + *dir >= len || *idx + *dir < 0)
                *dir = -*dir;
            *idx += *dir;
        }
        break;
    case 3: *idx = (int32_t)((bd_noise(&d->rnd) * 0.5f + 0.5f) * (float)len) % len; break;
    default: *idx = *idx + 1 < len ? *idx + 1 : 0;
    }
}

static void time_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float pos = d->st[1], lr = d->st[3], pc = d->st[4], acc = d->st[5];
    int32_t idx = (int32_t)d->st[0], dir = d->st[2] < 0 ? -1 : 1, len = d->p[0];
    float rate = in[0] != zbuf ? bd_exp2(in[0][0] * 3.0f) : 1.0f;   /* RATE: +-1 = 8x faster / slower (per block) */
    int midi = d->p[TP_SYNC] == 1 && clk_live;
    float need = (float)(DIV_TICKS[d->p[TP_DIV] & 7] * 4u);           /* quarter-clocks for a x1 step */
    uint32_t i;
    float dur;
    if (idx >= len)
        idx = 0;
    if ((uint32_t)d->st[6] != (eng_restart & 0xFFFFu)) {  /* a restart: the first step (the last, backwards) */
        d->st[6] = (float)(eng_restart & 0xFFFFu);
        idx = d->p[1] == 1 ? len - 1 : 0;
        pos = 0.0f;
        acc = 0.0f;
        dir = 1;
        pc = eng_play ? MS_SAMPLES(2) : 0.0f;
    }
    if (midi) {                                         /* the clocks of this block, at its start (2.9 ms grid) */
        if (eng_play)
            acc += 4.0f * (float)clk_new;
        while (acc >= need * (float)time_ratio(d, (uint32_t)idx) * 0.25f) {
            acc -= need * (float)time_ratio(d, (uint32_t)idx) * 0.25f;
            time_next(d, &idx, &dir, len);
            pc = MS_SAMPLES(2);
        }
        dur = need * (float)time_ratio(d, (uint32_t)idx) * 0.25f;
        pos = acc + (clk_since < clk_est ? clk_since / clk_est : 1.0f) * 4.0f;
        pos = pos > dur ? dur : pos;
        for (i = 0; i < n; i++) {
            if (in[1][i] > 0.5f && lr <= 0.5f) {
                idx = d->p[1] == 1 ? len - 1 : 0;
                acc = 0.0f;
                pc = MS_SAMPLES(2);
            }
            lr = in[1][i];
            out[0][i] = pc > 0.0f && eng_play ? 1.0f : 0.0f;
            out[1][i] = ((float)idx + 0.5f) * (1.0f / SEQ_STEPS);
            out[2][i] = pos / dur;
            out[3][i] = dur * 0.25f * clk_est * (1.0f / (4.0f * FS_F));
            if (pc > 0.0f)
                pc -= 1.0f;
        }
        pos = 0.0f;
    } else {
        dur = time_step_samples(d, (uint32_t)idx, rate);
        for (i = 0; i < n; i++) {
            if (in[1][i] > 0.5f && lr <= 0.5f) {           /* RESET: back to the first step (the last, backwards) */
                idx = d->p[1] == 1 ? len - 1 : 0;
                pos = 0.0f;
                dir = 1;
                pc = MS_SAMPLES(2);
                dur = time_step_samples(d, (uint32_t)idx, rate);
            }
            lr = in[1][i];
            if (eng_play) {
                pos += 1.0f;
                if (pos >= dur) {                           /* the next step */
                    pos -= dur;
                    if (pos >= dur)
                        pos = 0.0f;
                    time_next(d, &idx, &dir, len);
                    dur = time_step_samples(d, (uint32_t)idx, rate);
                    pc = MS_SAMPLES(2);
                }
            }
            out[0][i] = pc > 0.0f && eng_play ? 1.0f : 0.0f;
            out[1][i] = ((float)idx + 0.5f) * (1.0f / SEQ_STEPS);   /* a PULSES / VOLTAGE STEP input reads it back */
            out[2][i] = pos / dur;
            out[3][i] = dur * (1.0f / (4.0f * FS_F));               /* 4 s = 1.0 */
            if (pc > 0.0f)
                pc -= 1.0f;
        }
        acc = 0.0f;
    }
    d->st[0] = (float)idx; d->st[1] = pos; d->st[2] = (float)dir; d->st[3] = lr; d->st[4] = pc; d->st[5] = acc;
    d->at = (uint8_t)idx;
}

/* the step a STEP input points at */
static int32_t seq_index(float v, int32_t len)
{
    int32_t i = (int32_t)(v * (float)SEQ_STEPS);
    i = i < 0 ? 0 : i > SEQ_STEPS - 1 ? SEQ_STEPS - 1 : i;
    return i % len;
}

/* ---- PULSES (Impulse): on/off and ratchets per step, the gate a share of each (ratchet) step */
static const char *const PSEQ_IN[2] = {"STEP", "PHASE"};
static const uint8_t PSEQ_KIND[2] = {K_MOD, K_MOD};
static const char *const PSEQ_OUT[2] = {"TRIG", "GATE"};
static const uint8_t PSEQ_OK[2] = {K_PULSE, K_PULSE};
static const par_t PSEQ_PAR[2] = {{"LENGTH", F_INT, 1, 16, 8, 0, 0}, {"GATE", F_PCT, 1, 100, 50, 0, 0}};
static const sect_t PSEQ_SECT[1] = {{"STEPS", 4, {IT_S | 0, IT_S | 1, 1, 0}}};

static void pseq_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float lg = d->st[0], li = d->st[1], tc = d->st[2], g = (float)d->p[1] * 0.01f;
    uint32_t i;
    int32_t idx = (int32_t)li;
    for (i = 0; i < n; i++) {
        int32_t r;
        float ph = in[1][i], x, gate;
        idx = seq_index(in[0][i], d->p[0]);
        r = d->step[1][idx] < 1 ? 1 : d->step[1][idx];
        x = ph * (float)r;
        x -= (float)(int32_t)x;
        gate = eng_play && d->step[0][idx] && (in[1] == zbuf || x < g) ? 1.0f : 0.0f;
        if (gate > 0.5f && (lg <= 0.5f || (float)idx != li))
            tc = MS_SAMPLES(2);                         /* a trigger at each gate's start, and at each new step */
        lg = gate;
        li = (float)idx;
        out[0][i] = tc > 0.0f ? 1.0f : 0.0f;
        out[1][i] = gate;
        if (tc > 0.0f)
            tc -= 1.0f;
    }
    d->st[0] = lg; d->st[1] = li; d->st[2] = tc;
    d->at = (uint8_t)idx;
}

/* ---- VOLTAGE (Spannung): a value per step, stepped or smooth. The whole sequence can be moved (OFFSET, in
 * semitones), scaled (RANGE) and quantized (QUANT: OFF, SEMI = to semitones, SCALE = to the notes of SCALE, from C).
 * 1 semitone = 1/60 of the output, as OSC's FREQ input counts it (+-1 = +-5 octaves at 100 %) */
static const char *const SMOOTHS[2] = {"STEP", "SMOOTH"};
static const char *const QUANTS[3] = {"OFF", "SEMI", "SCALE"};
static const char *const SCALES[5] = {"MAJOR", "MINOR", "PENTA", "WHOLE", "CHROM"};
static const uint16_t SCALE_MASK[5] = {0xAB5u, 0x5ADu, 0x295u, 0x555u, 0xFFFu};   /* bit n = semitone n above C */
static const char *const VSEQ_IN[3] = {"STEP", "SMOOTH", "OFFSET"};
static const uint8_t VSEQ_KIND[3] = {K_MOD, K_MOD, K_MOD};
static const char *const VSEQ_OUT[1] = {"OUT"};
static const uint8_t VSEQ_OK[1] = {K_MOD};
static const par_t VSEQ_PAR[7] = {
    {"LENGTH", F_INT, 1, 16, 8, 0, 0}, {"SHAPE", F_ENUM, 0, 1, 0, SMOOTHS, 0}, {"GLIDE", F_MS, 1, 4000, 40, 0, 0},
    {"OFFSET", F_ST, -24, 24, 0, 0, 0}, {"RANGE", F_PCT, 0, 200, 100, 0, 0}, {"QUANT", F_ENUM, 0, 2, 0, QUANTS, 0},
    {"SCALE", F_ENUM, 0, 4, 0, SCALES, 0}};
static const sect_t VSEQ_SECT[2] = {{"STEPS", 4, {IT_S | 0, 0, 1, 2}}, {"SEQUENCE", 4, {3, 4, 5, 6}}};

static int32_t snap_scale(int32_t st, uint32_t mask)  /* the nearest note of the scale (ties go down) */
{
    int32_t k;
    for (k = 0; k <= 6; k++) {
        int32_t lo = st - k, hi = st + k;
        if (mask >> (uint32_t)(((lo % 12) + 12) % 12) & 1u)
            return lo;
        if (mask >> (uint32_t)(((hi % 12) + 12) % 12) & 1u)
            return hi;
    }
    return st;
}
static int32_t round_div(int32_t a, int32_t b) { return a >= 0 ? (a + b / 2) / b : -((-a + b / 2) / b); }

/* a step's value in semitones, as it plays (integers: the pages use it too) */
static int32_t vseq_semis(const bdev_t *d, int32_t v)
{
    int32_t st = round_div(v * d->p[4] * 60, 10000) + d->p[3];
    if (d->p[5] == 2)
        st = snap_scale(st, SCALE_MASK[d->p[6]]);
    return st;
}

static void vseq_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float o = d->st[0], c = bd_clamp(4.0f / MS_SAMPLES(d->p[2]), 0.0f, 1.0f);
    float rng = (float)d->p[4] * 0.01f, off = (float)d->p[3] * (1.0f / 60.0f);
    int q = d->p[5];
    uint32_t i, mask = SCALE_MASK[d->p[6]];
    int32_t idx = 0;
    for (i = 0; i < n; i++) {
        float t;
        int smooth = d->p[1] == 1;
        idx = seq_index(in[0][i], d->p[0]);
        t = (float)d->step[0][idx] * 0.01f * rng + off + (in[2] != zbuf ? in[2][i] * 0.4f : 0.0f);  /* OFFSET in: +-24 st */
        if (q) {
            float x = t * 60.0f;
            int32_t st = (int32_t)(x + (x >= 0.0f ? 0.5f : -0.5f));
            if (q == 2)
                st = snap_scale(st, mask);
            t = (float)st * (1.0f / 60.0f);
        }
        if (in[1][i] > 0.5f)
            smooth = !smooth;                           /* SMOOTH input high: the other shape */
        o = smooth ? o + (t - o) * c : t;
        out[0][i] = o;
    }
    d->st[0] = o;
    d->at = (uint8_t)idx;
}
