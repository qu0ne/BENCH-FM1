/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the M-VAVE FM-1. Copyright (C) 2026 Stephen (BENCH).
 * bench_dev_v09.c: ROTARY (Drehlautsprecher), a rotating speaker. Included by bench_engine.c. One per patch (its delay
 * line lives in the pool).
 * The sound is split at about 800 Hz: the treble goes to a horn, the bass to a drum, each turning at its own speed. The
 * horn's doppler (a short delay swinging back and forth) and its loudness turning towards and away from two microphones
 * (L and R, a quarter turn apart) make the swirl; the drum only swells. SLOW / FAST: the rotors speed up and slow down
 * over RAMP (the drum is heavier: three times slower than the horn). BRAKE stops them. A pulse into SPEED flips SLOW and
 * FAST; BRAKE held high stops them while it is high. */
#define ROT_N 512u
static float rot_buf[ROT_N] BENCH_POOL;
static uint32_t rot_w;
static const char *const ROT_IN[4] = {"L", "R", "SPEED", "BRAKE"};
static const uint8_t ROT_KIND[4] = {K_AUDIO, K_AUDIO, K_PULSE, K_PULSE};
static const char *const ROT_OUT[2] = {"L", "R"};
static const uint8_t ROT_OK[2] = {K_AUDIO, K_AUDIO};
static const char *const ROT_SPEEDS[3] = {"SLOW", "FAST", "BRAKE"};
static const par_t ROT_PAR[6] = {
    {"SPEED", F_ENUM, 0, 2, 0, ROT_SPEEDS, PF_NOMOD}, {"RAMP", F_MS, 100, 8000, 1200, 0, 0},
    {"HORN", F_PCT, 0, 100, 60, 0, 0}, {"DRIVE", F_PCT, 0, 100, 20, 0, 0}, {"DEPTH", F_PCT, 0, 100, 70, 0, 0},
    {"LEVEL", F_DB, -60, 6, 0, 0, 0}};
static const sect_t ROT_SECT[2] = {{"SPEED", 4, {0, 1, 2, 3}}, {"TONE", 2, {4, 5}}};

static float rot_read(float back)
{
    float pos = (float)rot_w - back, fr;
    uint32_t ip;
    while (pos < 0.0f)
        pos += (float)ROT_N;
    ip = (uint32_t)pos;
    fr = pos - (float)ip;
    return rot_buf[ip % ROT_N] + (rot_buf[(ip + 1u) % ROT_N] - rot_buf[ip % ROT_N]) * fr;
}

static void rot_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float hr = d->st[0], dr = d->st[1], hp = d->st[2], dp = d->st[3], lo = d->st[4], lsp = d->st[5], flip = d->st[6];
    float drv = (float)d->p[3] * 0.01f, dep = (float)d->p[4] * 0.01f, lvl = bd_db(d->p[5]);
    float gh = (float)d->p[2] * 0.02f, gd = 2.0f - gh, ramp = MS_SAMPLES(d->p[1]) + 1.0f;
    float ht, dt, ch, cd;
    int fast = (d->p[0] == 1) != (flip > 0.5f), brake = d->p[0] == 2 || in[3][0] > 0.5f;
    uint32_t i;
    if (in[2] != zbuf) {
        for (i = 0; i < n; i++) {                       /* a pulse into SPEED: SLOW <-> FAST */
            if (in[2][i] > 0.5f && lsp <= 0.5f)
                flip = flip > 0.5f ? 0.0f : 1.0f;
            lsp = in[2][i];
        }
        fast = (d->p[0] == 1) != (flip > 0.5f);
    }
    ht = brake ? 0.0f : fast ? 6.7f : 0.83f;            /* turns a second */
    dt = brake ? 0.0f : fast ? 5.9f : 0.7f;
    ch = bd_clamp((float)n / (ramp * 0.5f), 0.0f, 1.0f);
    cd = bd_clamp((float)n / (ramp * 1.5f), 0.0f, 1.0f);
    hr += (ht - hr) * ch;                               /* the horn speeds up quicker than the drum */
    dr += (dt - dr) * cd;
    for (i = 0; i < n; i++) {
        float x = (in[0][i] + (in[1] != zbuf ? in[1][i] : in[0][i])) * 0.5f, hi, sl, sr, ml, mr, hl, hrr, dl, drr;
        x = bd_soft(x * (1.0f + 3.0f * drv)) * (1.0f + drv * 0.5f);
        lo += (x - lo) * 0.107f;                        /* the crossover, about 800 Hz */
        hi = x - lo;
        rot_buf[rot_w] = hi;
        rot_w = rot_w + 1u >= ROT_N ? 0u : rot_w + 1u;
        hp += hr / FS_F;
        if (hp >= 1.0f)
            hp -= 1.0f;
        dp += dr / FS_F;
        if (dp >= 1.0f)
            dp -= 1.0f;
        sl = bd_sin_turn(hp);
        sr = bd_sin_turn(hp + 0.25f >= 1.0f ? hp - 0.75f : hp + 0.25f);
        hl = rot_read(60.0f + 40.0f * dep * sl) * (1.0f - 0.45f * dep * (0.5f - 0.5f * sl));
        hrr = rot_read(60.0f + 40.0f * dep * sr) * (1.0f - 0.45f * dep * (0.5f - 0.5f * sr));
        ml = bd_sin_turn(dp);
        mr = bd_sin_turn(dp + 0.25f >= 1.0f ? dp - 0.75f : dp + 0.25f);
        dl = lo * (1.0f - 0.3f * dep * (0.5f - 0.5f * ml));
        drr = lo * (1.0f - 0.3f * dep * (0.5f - 0.5f * mr));
        out[0][i] = (hl * gh + dl * gd) * 0.5f * lvl;
        out[1][i] = (hrr * gh + drr * gd) * 0.5f * lvl;
    }
    d->st[0] = hr; d->st[1] = dr; d->st[2] = hp; d->st[3] = dp; d->st[4] = lo; d->st[5] = lsp; d->st[6] = flip;
}
