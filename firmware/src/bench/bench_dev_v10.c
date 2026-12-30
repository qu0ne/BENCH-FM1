/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the M-VAVE FM-1. Copyright (C) 2026 Stephen (BENCH).
 * bench_dev_v10.c: XFADE (Überblender) and SWITCH (Schrittschalter). Included by bench_engine.c.
 *
 * XFADE: a VCA that crossfades. A and B in, BLEND 0 % = all A, 100 % = all B (its own input and its knob input both move
 * it). CURVE LINEAR, or EQUAL POWER (no dip in the middle). OUT = the blend, INV = the opposite blend (B where OUT has A).
 *
 * SWITCH: a sequential switch with up to 8 positions. Each pulse into CLOCK moves it to the next one (FWD, BWD, PING,
 * RAND), RESET goes back to 1. 8 > 1: the input at the position goes to OUT. 1 > 8: IN 1 goes to the output at the
 * position (OUT 1 .. OUT 8). Anything passes: sound, modulation, pulses. GLIDE fades between positions (no click).
 * POS: the position as a voltage (0 .. 1). */
static const char *const XF_IN[3] = {"A", "B", "BLEND"};
static const uint8_t XF_KIND[3] = {K_AUDIO, K_AUDIO, K_MOD};
static const char *const XF_OUT[2] = {"OUT", "INV"};
static const uint8_t XF_OK[2] = {K_AUDIO, K_AUDIO};
static const char *const XF_CURVES[2] = {"LINEAR", "EQ PWR"};
static const par_t XF_PAR[3] = {{"BLEND", F_PCT, 0, 100, 50, 0, 0}, {"CURVE", F_ENUM, 0, 1, 1, XF_CURVES, PF_NOMOD},
                                {"LEVEL", F_DB, -60, 6, 0, 0, 0}};
static const sect_t XF_SECT[1] = {{"BLEND", 3, {0, 1, 2}}};

static void xf_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float b0 = (float)d->p[0] * 0.01f, lvl = bd_db(d->p[2]), sm = d->st[0];
    uint32_t i;
    for (i = 0; i < n; i++) {
        float b = bd_clamp(b0 + (in[2] != zbuf ? in[2][i] : 0.0f), 0.0f, 1.0f), ga, gb;
        sm += (b - sm) * 0.01f;                         /* (a 2 ms glide: no zipper noise) */
        if (d->p[1] == 1) {
            ga = bd_sin_turn(0.25f + sm * 0.25f);       /* cos, sin of a quarter turn: equal power */
            gb = bd_sin_turn(sm * 0.25f);
        } else {
            ga = 1.0f - sm;
            gb = sm;
        }
        out[0][i] = (in[0][i] * ga + in[1][i] * gb) * lvl;
        out[1][i] = (in[0][i] * gb + in[1][i] * ga) * lvl;
    }
    d->st[0] = sm;
    d->at = (uint8_t)(sm * 100.0f);
}

#define SW_N 8u
static const char *const SW_IN[10] = {"IN 1", "IN 2", "IN 3", "IN 4", "IN 5", "IN 6", "IN 7", "IN 8", "CLOCK", "RESET"};
static const uint8_t SW_KIND[10] = {K_MOD, K_MOD, K_MOD, K_MOD, K_MOD, K_MOD, K_MOD, K_MOD, K_PULSE, K_PULSE};
static const char *const SW_OUT[10] = {"OUT", "OUT 1", "OUT 2", "OUT 3", "OUT 4", "OUT 5", "OUT 6", "OUT 7", "OUT 8", "POS"};
static const uint8_t SW_OK[10] = {K_AUDIO, K_AUDIO, K_AUDIO, K_AUDIO, K_AUDIO, K_AUDIO, K_AUDIO, K_AUDIO, K_AUDIO, K_MOD};
static const char *const SW_MODES[2] = {"8 > 1", "1 > 8"};
static const par_t SW_PAR[5] = {{"MODE", F_ENUM, 0, 1, 0, SW_MODES, PF_NOMOD}, {"STEPS", F_INT, 2, 8, 4, 0, 0},
                                {"DIR", F_ENUM, 0, 3, 0, DIRS, 0}, {"GLIDE", F_MS, 0, 50, 2, 0, 0},
                                {"LEVEL", F_DB, -60, 6, 0, 0, 0}};
static const sect_t SW_SECT[2] = {{"SWITCH", 4, {0, 1, 2, 3}}, {"LEVEL", 1, {4}}};

static void sw_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    int32_t pos = (int32_t)d->st[0], prev = (int32_t)d->st[1], dir = d->st[3] < 0.0f ? -1 : 1, len = d->p[1];
    float fade = d->st[2], lc = d->st[4], lr = d->st[5], lvl = bd_db(d->p[4]);
    float fs = d->p[3] ? 1.0f / MS_SAMPLES(d->p[3]) : 1.0f;
    uint32_t i, k;
    if (len < 2)
        len = 2;
    if (pos >= len)
        pos = 0;
    if (prev >= len)
        prev = 0;
    for (i = 0; i < n; i++) {
        float a, b;
        if (in[9][i] > 0.5f && lr <= 0.5f) {            /* RESET: position 1 */
            prev = pos;
            pos = 0;
            dir = 1;
            fade = 0.0f;
        } else if (in[8][i] > 0.5f && lc <= 0.5f) {     /* CLOCK: the next position */
            prev = pos;
            time_next(d, &pos, &dir, len);
            fade = 0.0f;
        }
        lc = in[8][i];
        lr = in[9][i];
        if (fade < 1.0f)
            fade = fade + fs > 1.0f ? 1.0f : fade + fs;
        if (d->p[0] == 0) {                             /* 8 > 1 */
            a = in[pos][i];
            b = in[prev][i];
            out[0][i] = (a * fade + b * (1.0f - fade)) * lvl;
            for (k = 1; k <= SW_N; k++)
                out[k][i] = 0.0f;
        } else {                                        /* 1 > 8: IN 1 to the output at the position */
            float x = in[0][i] * lvl;
            for (k = 1; k <= SW_N; k++)
                out[k][i] = 0.0f;
            out[1 + pos][i] += x * fade;
            out[1 + prev][i] += x * (1.0f - fade);
            out[0][i] = x;
        }
        out[9][i] = (float)pos / (float)(len - 1);
    }
    d->st[0] = (float)pos; d->st[1] = (float)prev; d->st[2] = fade; d->st[3] = (float)dir; d->st[4] = lc; d->st[5] = lr;
    d->at = (uint8_t)pos;
}
