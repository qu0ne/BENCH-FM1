/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the M-VAVE FM-1. Copyright (C) 2026 Stephen (BENCH).
 * bench_dev_v05.c: the devices added in v0.5 (included by bench_engine.c, before the type table).
 * TIEFTON (0.1..1100 Hz), PULSE GENERATOR, IMPULSFORMER (a pulse -> an envelope), S&H, ENVELOPE FOLLOWER,
 * FILTER (bandpass, octave, low, high) and KEYS (the 27 keys as gate, trigger, pitch and three zones). */

#define MS_SAMPLES(ms) ((float)(ms) * (FS_F / 1000.0f))

/* ---- TIEFTON: the low-frequency generator */
static const char *const LFO_WAVES[5] = {"SIN", "TRI", "SAW", "RAMP", "RECT"};
static const char *const POLS[2] = {"BI", "UNI"};
static const char *const TIEF_IN[2] = {"FREQ", "RESET"};
static const uint8_t TIEF_KIND[2] = {K_MOD, K_PULSE};
static const char *const TIEF_OUT[5] = {"OUT", "SIN", "TRI", "SAW", "RECT"};
/* v0.12: SYNC: FREE (FREQ), or one cycle per note length on BENCH's clock (the master TIME, or MIDI clock coming in) */
static const char *const LFO_SYNCS[12] = {"FREE", "4 BARS", "2 BARS", "1 BAR", "1/2", "1/4", "1/8", "1/16", "1/32",
                                         "1/4 T", "1/8 T", "1/16 T"};
static const float LFO_BEATS[12] = {0.0f, 16.0f, 8.0f, 4.0f, 2.0f, 1.0f, 0.5f, 0.25f, 0.125f, 2.0f / 3.0f, 1.0f / 3.0f,
                                    1.0f / 6.0f};
static const par_t TIEF_PAR[5] = {
    {"FREQ", F_HZ, 1, 11000, 20, 0, 0}, {"WAVE", F_ENUM, 0, 4, 0, LFO_WAVES, 0},
    {"LEVEL", F_PCT, 0, 100, 100, 0, 0}, {"POLAR", F_ENUM, 0, 1, 0, POLS, 0},
    {"SYNC", F_ENUM, 0, 11, 0, LFO_SYNCS, PF_NOMOD}};
static const uint8_t TIEF_OK[5] = {K_MOD, K_MOD, K_MOD, K_MOD, K_MOD};
static const sect_t TIEF_SECT[2] = {{"MAIN", 4, {0, 1, 3, 2}}, {"SYNC", 1, {4}}};

static void tief_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float base = (float)d->p[0] * 0.1f, lvl = (float)d->p[2] * 0.01f, ph = d->st[0], lr = d->st[1];
    int fexp = in[0] != zbuf, uni = d->p[3] == 1;
    uint32_t i, w = (uint32_t)d->p[1];
    if (d->p[4] > 0 && d->p[4] < 12) {                  /* v0.12 SYNC: the clock sets the speed, FREQ IN still bends it */
        base = FS_F / (clk_beat_smp * LFO_BEATS[d->p[4]]);
        if ((float)clk_starts != d->st[2]) {            /* PLAY / Start: from the top of the cycle */
            d->st[2] = (float)clk_starts;
            ph = 0.0f;
        }
    }
    for (i = 0; i < n; i++) {
        float f = fexp ? base * bd_exp2(in[0][i] * 5.0f) : base, v[5], s = uni ? 0.5f : 1.0f, o = uni ? 0.5f : 0.0f;
        uint32_t k;
        if (in[1][i] > 0.5f && lr <= 0.5f)
            ph = 0.0f;
        lr = in[1][i];
        ph += bd_clamp(f * (1.0f / FS_F), -0.45f, 0.45f);
        ph -= (float)(int32_t)ph;
        if (ph < 0.0f)
            ph += 1.0f;
        v[1] = bd_sin_turn(ph);
        v[2] = ph < 0.5f ? 4.0f * ph - 1.0f : 3.0f - 4.0f * ph;
        v[3] = 2.0f * ph - 1.0f;
        v[4] = ph < 0.5f ? 1.0f : -1.0f;
        v[0] = w == 0u ? v[1] : w == 1u ? v[2] : w == 2u ? v[3] : w == 3u ? -v[3] : v[4];
        for (k = 0; k < 5u; k++)
            out[k][i] = (v[k] * s + o) * lvl;
    }
    d->st[0] = ph;
    d->st[1] = lr;
}

/* ---- PULSE GENERATOR: rate, width, delay */
static const char *const PMODES[2] = {"FREE", "TRIG"};
static const char *const PULSE_IN[2] = {"RATE", "TRIG"};
static const uint8_t PULSE_KIND[2] = {K_MOD, K_PULSE};
static const char *const PULSE_OUT[2] = {"OUT", "INV"};
static const par_t PULSE_PAR[4] = {
    {"RATE", F_HZ, 1, 1000, 20, 0, 0}, {"WIDTH", F_PCT, 1, 99, 20, 0, 0},
    {"DELAY", F_MS, 0, 2000, 0, 0, 0}, {"MODE", F_ENUM, 0, 1, 0, PMODES, 0}};
static const uint8_t PULSE_OK[2] = {K_PULSE, K_PULSE};
static const sect_t PULSE_SECT[1] = {{"MAIN", 4, {0, 1, 2, 3}}};

static void pulse_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float base = (float)d->p[0] * 0.1f, w = (float)d->p[1] * 0.01f, ph = d->st[0], dc = d->st[1], lt = d->st[2];
    float run = d->st[3], dly = MS_SAMPLES(d->p[2]);
    int fexp = in[0] != zbuf, trigmode = d->p[3] == 1;
    uint32_t i;
    for (i = 0; i < n; i++) {
        float f = fexp ? base * bd_exp2(in[0][i] * 5.0f) : base, o;
        if (in[1][i] > 0.5f && lt <= 0.5f)
            dc = dly > 0.0f ? dly : 0.5f;           /* a trigger: restart after the delay */
        lt = in[1][i];
        if (dc > 0.0f) {
            dc -= 1.0f;
            if (dc <= 0.0f) {
                ph = 0.0f;
                run = 1.0f;
            }
        }
        o = (!trigmode || run > 0.0f) && ph < w ? 1.0f : 0.0f;
        ph += bd_clamp(f * (1.0f / FS_F), 0.0f, 0.45f);
        if (ph >= 1.0f) {
            ph -= 1.0f;
            if (trigmode)
                run = 0.0f;                         /* TRIG: one pulse per trigger */
        }
        out[0][i] = o;
        out[1][i] = 1.0f - o;
    }
    d->st[0] = ph; d->st[1] = dc; d->st[2] = lt; d->st[3] = run;
}

/* ---- IMPULSFORMER: a pulse becomes an envelope. AD: attack, decay (the pulse's length doesn't matter). ADSR: attack,
 * decay to SUSTAIN while the pulse (a gate) is high, RELEASE when it falls. LOOP: attack, decay, again */
static const char *const EMODES[4] = {"AD", "ADSR", "LOOP", "AR"};   /* AR (v0.9): up, held while the gate is high, down */
static const char *const SHAPES[2] = {"LIN", "EXP"};
static const char *const IMP_IN[2] = {"TRIG", "TIME"};
static const uint8_t IMP_KIND[2] = {K_PULSE, K_MOD};
static const char *const IMP_OUT[3] = {"OUT", "INV", "END"};
static const par_t IMP_PAR[7] = {
    {"ATTACK", F_MS, 1, 10000, 5, 0, 0}, {"DECAY", F_MS, 1, 10000, 300, 0, 0}, {"SUSTAIN", F_PCT, 0, 100, 50, 0, 0},
    {"RELEASE", F_MS, 1, 10000, 300, 0, 0}, {"SHAPE", F_ENUM, 0, 1, 1, SHAPES, 0}, {"MODE", F_ENUM, 0, 3, 0, EMODES, 0},
    {"LEVEL", F_PCT, 0, 100, 100, 0, 0}};
static const uint8_t IMP_OK[3] = {K_MOD, K_MOD, K_PULSE};
static const sect_t IMP_SECT[2] = {{"TIME", 4, {0, 1, 2, 3}}, {"SHAPE", 3, {5, 4, 6}}};

static void imp_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float e = d->st[0], stage = d->st[1], lt = d->st[2], endc = d->st[3];
    float sc = in[1] != zbuf ? bd_exp2(-in[1][0] * 5.0f) : 1.0f;   /* TIME: +-1 = 32x shorter / longer (per block) */
    float at = MS_SAMPLES(d->p[0]) * sc + 1.0f, dt = MS_SAMPLES(d->p[1]) * sc + 1.0f, rt = MS_SAMPLES(d->p[3]) * sc + 1.0f;
    float sus = (float)d->p[2] * 0.01f, lvl = (float)d->p[6] * 0.01f;
    int ex = d->p[4] == 1, mode = d->p[5];
    float ra = 1.0f / at, rd = 1.0f / dt, rr = 1.0f / rt;
    float ca = bd_clamp(4.0f / at, 0.0f, 1.0f), cd = bd_clamp(4.0f / dt, 0.0f, 1.0f), cr = bd_clamp(4.0f / rt, 0.0f, 1.0f);
    uint32_t i;
    if (mode == 3)
        sus = 1.0f;                                 /* AR: no decay, held at the top while the gate is high */
    else if (mode != 1)
        sus = 0.0f;
    if (mode == 2 && stage == 0.0f)
        stage = 1.0f;                               /* LOOP runs on its own */
    for (i = 0; i < n; i++) {
        float t = in[0][i];
        if (t > 0.5f && lt <= 0.5f)
            stage = 1.0f;                           /* (re)trigger from where it is */
        if ((mode == 1 || mode == 3) && t <= 0.5f && lt > 0.5f && stage != 0.0f)
            stage = 3.0f;                           /* ADSR: the gate fell: release */
        lt = t;
        if (stage == 1.0f) {                        /* attack */
            if (ex)
                e += (1.25f - e) * ca;
            else
                e += ra;
            if (e >= 1.0f) {
                e = 1.0f;
                stage = 2.0f;
            }
        } else if (stage == 2.0f) {                 /* decay (to the sustain level, ADSR; to 0 otherwise) */
            if (ex)
                e -= (e - sus) * cd + 0.00001f;
            else
                e -= rd * (1.0f - sus);
            if (e <= sus) {
                e = sus;
                if (mode == 1 || mode == 3) {
                    if (t <= 0.5f)
                        stage = 3.0f;               /* (a short pulse: straight on to the release) */
                    else
                        stage = 4.0f;               /* sustain while the gate is high */
                } else {
                    e = 0.0f;
                    stage = mode == 2 ? 1.0f : 0.0f;
                    endc = MS_SAMPLES(2);
                }
            }
        } else if (stage == 3.0f) {                 /* release */
            if (ex)
                e -= e * cr + 0.00001f;
            else
                e -= rr;
            if (e <= 0.0f) {
                e = 0.0f;
                stage = 0.0f;
                endc = MS_SAMPLES(2);
            }
        } else if (stage == 4.0f) {                 /* sustain (follows the knob) */
            e = sus;
        }
        out[0][i] = e * lvl;
        out[1][i] = (1.0f - e) * lvl;
        out[2][i] = endc > 0.0f ? 1.0f : 0.0f;
        if (endc > 0.0f)
            endc -= 1.0f;
    }
    d->st[0] = e; d->st[1] = stage; d->st[2] = lt; d->st[3] = endc;
}

/* ---- S&H: samples SIGNAL (or its own noise) at each CLOCK */
static const char *const SH_IN[2] = {"SIGNAL", "CLOCK"};
static const uint8_t SH_KIND[2] = {K_MOD, K_PULSE};
static const char *const SH_OUT[1] = {"OUT"};
static const par_t SH_PAR[2] = {{"GLIDE", F_MS, 0, 2000, 0, 0, 0}, {"LEVEL", F_PCT, 0, 100, 100, 0, 0}};
static const uint8_t SH_OK[1] = {K_MOD};
static const sect_t SH_SECT[1] = {{"MAIN", 2, {0, 1}}};

static void sh_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float h = d->st[0], o = d->st[1], lc = d->st[2], lvl = (float)d->p[1] * 0.01f;
    float c = d->p[0] ? bd_clamp(4.0f / MS_SAMPLES(d->p[0]), 0.0f, 1.0f) : 1.0f;
    int own = in[0] == zbuf;
    uint32_t i;
    for (i = 0; i < n; i++) {
        float nz = bd_noise(&d->rnd);
        if (in[1][i] > 0.5f && lc <= 0.5f)
            h = own ? nz : in[0][i];
        lc = in[1][i];
        o += (h - o) * c;
        out[0][i] = o * lvl;
    }
    d->st[0] = h; d->st[1] = o; d->st[2] = lc;
}

/* ---- ENVELOPE FOLLOWER: a signal's loudness as a voltage, and a gate above a threshold */
static const char *const FOLL_IN[1] = {"SIGNAL"};
static const uint8_t FOLL_KIND[1] = {K_AUDIO};
static const char *const FOLL_OUT[2] = {"OUT", "GATE"};
static const par_t FOLL_PAR[4] = {
    {"ATTACK", F_MS, 1, 1000, 5, 0, 0}, {"RELEASE", F_MS, 1, 5000, 150, 0, 0},
    {"GAIN", F_PCT, 0, 100, 50, 0, 0}, {"THRESH", F_PCT, 1, 99, 20, 0, 0}};
static const uint8_t FOLL_OK[2] = {K_MOD, K_PULSE};
static const sect_t FOLL_SECT[1] = {{"MAIN", 4, {0, 1, 2, 3}}};

static void foll_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float e = d->st[0], gate = d->st[1];
    float ca = bd_clamp(4.0f / MS_SAMPLES(d->p[0]), 0.0f, 1.0f), cr = bd_clamp(4.0f / MS_SAMPLES(d->p[1]), 0.0f, 1.0f);
    float g = bd_exp2((float)d->p[2] * 0.06f), th = (float)d->p[3] * 0.01f;     /* GAIN: 0..100 % = x1..x64 */
    uint32_t i;
    for (i = 0; i < n; i++) {
        float x = in[0][i] * g;
        x = x < 0.0f ? -x : x;
        e += (x - e) * (x > e ? ca : cr);
        if (e > th)
            gate = 1.0f;
        else if (e < th * 0.8f)
            gate = 0.0f;
        out[0][i] = bd_clamp(e, 0.0f, 1.0f);
        out[1][i] = gate;
    }
    d->st[0] = e; d->st[1] = gate;
}

/* ---- FILTER: a state-variable filter (bandpass, octave band, low, high) */
static const char *const FMODES[4] = {"BAND", "OCTAV", "LOW", "HIGH"};
static const char *const FILT_IN[3] = {"SIGNAL", "FREQ", "Q"};
static const uint8_t FILT_KIND[3] = {K_AUDIO, K_MOD, K_MOD};
static const char *const FILT_OUT[4] = {"OUT", "LOW", "BAND", "HIGH"};
static const par_t FILT_PAR[4] = {
    {"FREQ", F_HZ, 200, 200000, 10000, 0, 0}, {"RES", F_TEN, 5, 300, 20, 0, 0},
    {"MODE", F_ENUM, 0, 3, 0, FMODES, 0}, {"LEVEL", F_DB, -60, 0, 0, 0, 0}};
static const uint8_t FILT_OK[4] = {K_AUDIO, K_AUDIO, K_AUDIO, K_AUDIO};
static const sect_t FILT_SECT[1] = {{"MAIN", 4, {0, 1, 2, 3}}};

static void filt_coef(float f, float q, float *g, float *k)
{
    float t;
    f = bd_clamp(f, 10.0f, FS_F * 0.45f);
    t = f * (0.5f / FS_F);                          /* tan(pi f / fs) = sin / cos of that turn */
    *g = bd_sin_turn(t) / bd_sin_turn(t + 0.25f);
    *k = 1.0f / bd_clamp(q, 0.3f, 40.0f);
}

static void filt_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float ic1 = d->st[0], ic2 = d->st[1], f0 = (float)d->p[0] * 0.1f, q0 = (float)d->p[1] * 0.1f;
    float lvl = bd_db(d->p[3]), g, k;
    int mode = d->p[2], ff = in[1] != zbuf, fq = in[2] != zbuf;
    uint32_t i;
    if (mode == 1) {                                /* OCTAV: the octave band nearest the frequency, Q of an octave */
        int32_t o = (int32_t)(bd_log2(f0 * 0.001f) + 64.5f) - 64;
        f0 = 1000.0f * bd_exp2((float)o);
        q0 = 1.414f;
    }
    filt_coef(f0, q0, &g, &k);
    for (i = 0; i < n; i++) {
        float x = in[0][i], a1, a2, a3, v1, v2, v3, lo, bp, hp;
        if (ff || fq)
            filt_coef(ff ? f0 * bd_exp2(in[1][i] * 5.0f) : f0, fq ? q0 * bd_exp2(in[2][i] * 3.0f) : q0, &g, &k);
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
        v3 = x - ic2;
        v1 = a1 * ic1 + a2 * v3;
        v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        lo = v2;
        bp = v1 * k;                                /* unity gain at the centre */
        hp = x - k * v1 - v2;
        out[1][i] = lo * lvl;
        out[2][i] = bp * lvl;
        out[3][i] = hp * lvl;
        out[0][i] = (mode == 2 ? lo : mode == 3 ? hp : bp) * lvl;
    }
    if (!(ic1 == ic1) || !(ic2 == ic2) || ic1 > 1e6f || ic1 < -1e6f)
        ic1 = ic2 = 0.0f;                           /* (never stay stuck) */
    d->st[0] = ic1;
    d->st[1] = ic2;
}

/* ---- KEYS: the FM-1's 27 keys as voltages and pulses (the main loop writes keys_*) */
static volatile uint32_t keys_held, keys_trig;
static volatile int32_t keys_last = 12;
static volatile int32_t keys_oct;                   /* v0.10: OCT- / OCT+ move the keyboard, -3 .. +3 octaves */
static const char *const KEYS_OUT[6] = {"GATE", "TRIG", "PITCH", "LOW", "MID", "HIGH"};
static const par_t KEYS_PAR[2] = {{"GLIDE", F_MS, 0, 2000, 0, 0, 0}, {"RANGE", F_ENUM, 0, 1, 0, POLS, 0}};
static const uint8_t KEYS_OK[6] = {K_PULSE, K_PULSE, K_MOD, K_PULSE, K_PULSE, K_PULSE};
static const sect_t KEYS_SECT[1] = {{"MAIN", 2, {0, 1}}};

static void keys_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    const mch_t *m = &mch[set_midich ? (uint32_t)set_midich - 1u : 16u];   /* v0.12: a MIDI keyboard plays KEYS too */
    uint32_t held = keys_held, tc = keys_trig, i, mz = m->gate ? 1u << (m->note < 48u ? 0u : m->note > 74u ? 26u : m->note - 48u) : 0u;
    float p = d->st[0], target = (float)(keys_last - 12 + keys_oct * 12) * (1.0f / 60.0f), tr = d->st[1];
    float c = d->p[0] ? bd_clamp(4.0f / MS_SAMPLES(d->p[0]), 0.0f, 1.0f) : 1.0f;
    float g = held || m->gate ? 1.0f : 0.0f;
    float zl = (held | mz) & 0x1FFu ? 1.0f : 0.0f, zm = (held | mz) & (0x1FFu << 9) ? 1.0f : 0.0f;
    float zh = (held | mz) & (0x1FFu << 18) ? 1.0f : 0.0f;
    int midi = keys_from_midi && (m->gate || !held) && m->trig;
    (void)in;
    if (midi)                                       /* C4 (60) = the middle key; the bend: 2 semitones */
        target = ((float)m->note - 60.0f + (float)m->bend * (2.0f / 8192.0f)) * (1.0f / 60.0f);
    if (d->p[1] == 1)
        target = midi ? bd_clamp(((float)m->note - 48.0f) * (1.0f / 26.0f), 0.0f, 1.0f)
                      : (float)keys_last * (1.0f / 26.0f);   /* UNI: 0..1 across the keys */
    if (d->st[2] == 0.0f) {                         /* (the first block: no trigger for presses before it) */
        d->rnd = tc;
        d->st[3] = (float)m->trig;
        d->st[2] = 1.0f;
    }
    if (tc != d->rnd) {
        d->rnd = tc;
        tr = MS_SAMPLES(2);
    }
    if ((float)m->trig != d->st[3]) {
        d->st[3] = (float)m->trig;
        tr = MS_SAMPLES(2);
    }
    for (i = 0; i < n; i++) {
        p += (target - p) * c;
        out[0][i] = g;
        out[1][i] = tr > 0.0f ? 1.0f : 0.0f;
        out[2][i] = p;
        out[3][i] = zl;
        out[4][i] = zm;
        out[5][i] = zh;
        if (tr > 0.0f)
            tr -= 1.0f;
    }
    d->st[0] = p;
    d->st[1] = tr;
}
