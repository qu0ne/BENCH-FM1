/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the M-VAVE FM-1. Copyright (C) 2026 Stephen (BENCH).
 * bench_dev_v08.c: XY SEQ (a cartesian sequencer in the spirit of Make Noise's René), MATRIX (in the spirit of Tiptop
 * Audio's Z8000), FILTERBANK, REVERB and QUANTIZER (included by bench_engine.c, before the type table).
 * Both sequencers move only on the clocks patched into them, so they rest while PLAY is off. */

/* the scales (bit n = semitone n above the root) */
static const char *const QSCALES[8] = {"MAJOR", "MINOR", "PENTA", "WHOLE", "CHROM", "DORIAN", "PHRYG", "BLUES"};
static const uint16_t QSCALE_MASK[8] = {0xAB5u, 0x5ADu, 0x295u, 0x555u, 0xFFFu, 0x6ADu, 0x5ABu, 0x4E9u};
static const char *const NOTES12[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static const char *const QMODES[3] = {"OFF", "SEMI", "SCALE"};

static float pulse_hi(const float *x, uint32_t i) { return x[i] > 0.5f ? 1.0f : 0.0f; }
static int logic_op(int op, int a, int b) { return op == 1 ? (a && b) : op == 2 ? (a || b) : op == 3 ? (a != b) : a; }

/* ---- XY SEQ (Kartesisch): 16 locations on a 4 x 4 grid. A clock on X moves along the columns, one on Y along the rows;
 * the two counters together name the location (René's idea: the path is no longer a line). Per location: a note, ACCESS
 * (may it be visited), an X gate and a Y gate. X CV / Y CV add to the counters. The MOD inputs reset an axis, switch glide
 * on, or take part in the logic (CLOCK x MOD moves the axis, GATE x MOD and GATE x the other clock shape the gates).
 * SNAKE: X walks one of 8 stored paths through the 16 locations instead, Y picks the path.
 * Held keys on the XY page (bdev.touch) are the only locations it may visit; with no clock patched a key jumps there.
 * steps: [0][loc] the note (semitones from C3), [1][0] ACCESS, [1][1] X GATES, [1][2] Y GATES (bit = location),
 * [1][3] the last key the page saw (0..15). Location 0 is bottom left, 15 top right. */
static const char *const XY_IN[6] = {"X CLK", "Y CLK", "X MOD", "Y MOD", "X CV", "Y CV"};
static const uint8_t XY_KIND[6] = {K_PULSE, K_PULSE, K_PULSE, K_PULSE, K_MOD, K_MOD};
static const char *const XY_OUT[6] = {"QCV", "CV", "GATE X", "GATE Y", "MOVE", "LOC"};
static const uint8_t XY_OK[6] = {K_MOD, K_MOD, K_PULSE, K_PULSE, K_PULSE, K_MOD};
static const char *const XY_COUNTS[3] = {"FWD", "BWD", "PEND"};
static const char *const XY_LOGIC[4] = {"OFF", "AND", "OR", "XOR"};
static const char *const XY_MODFN[3] = {"RESET", "GLIDE", "LOGIC"};
static const char *const XY_MISS[2] = {"SEEK", "SLEEP"};
static const char *const XY_SNAKE[9] = {"OFF", "PATH 1", "PATH 2", "PATH 3", "PATH 4", "PATH 5", "PATH 6", "PATH 7", "PATH 8"};
#define XY_NPAR 18
#define XY_NSECT 6
enum { XP_XCNT, XP_YCNT, XP_XCLK, XP_YCLK, XP_XGATE, XP_YGATE, XP_XOPP, XP_YOPP, XP_XFN, XP_YFN, XP_MISS, XP_SNAKE,
       XP_XOFS, XP_YOFS, XP_GLIDE, XP_QUANT, XP_SCALE, XP_TRANS };
static const par_t XY_PAR[XY_NPAR] = {
    {"X COUNT", F_ENUM, 0, 2, 0, XY_COUNTS, PF_NOMOD}, {"Y COUNT", F_ENUM, 0, 2, 0, XY_COUNTS, PF_NOMOD},
    {"X CLK×MOD", F_ENUM, 0, 3, 0, XY_LOGIC, PF_NOMOD}, {"Y CLK×MOD", F_ENUM, 0, 3, 0, XY_LOGIC, PF_NOMOD},
    {"X GATE×MOD", F_ENUM, 0, 3, 0, XY_LOGIC, PF_NOMOD}, {"Y GATE×MOD", F_ENUM, 0, 3, 0, XY_LOGIC, PF_NOMOD},
    {"X GATE×Y CLK", F_ENUM, 0, 3, 0, XY_LOGIC, PF_NOMOD}, {"Y GATE×X CLK", F_ENUM, 0, 3, 0, XY_LOGIC, PF_NOMOD},
    {"X MOD IS", F_ENUM, 0, 2, 0, XY_MODFN, PF_NOMOD}, {"Y MOD IS", F_ENUM, 0, 2, 1, XY_MODFN, PF_NOMOD},
    {"MISSING", F_ENUM, 0, 1, 0, XY_MISS, PF_NOMOD}, {"SNAKE", F_ENUM, 0, 8, 0, XY_SNAKE, 0},
    {"X OFFSET", F_INT, 0, 3, 0, 0, 0}, {"Y OFFSET", F_INT, 0, 3, 0, 0, 0}, {"GLIDE", F_MS, 1, 2000, 60, 0, 0},
    {"QUANT", F_ENUM, 0, 2, 2, QMODES, PF_NOMOD}, {"SCALE", F_ENUM, 0, 7, 1, QSCALES, PF_NOMOD},
    {"TRANSPOSE", F_ST, -24, 24, 0, 0, 0}};
static const sect_t XY_SECT[XY_NSECT] = {{"GRID", 4, {IT_S, IT_S, IT_S, IT_S}}, {"ACCESS", 0, {0}}, {"GATES", 0, {0}},
                                         {"X FUN", 4, {XP_XCNT, XP_XOFS, XP_SNAKE, XP_GLIDE}},
                                         {"Y FUN", 4, {XP_YCNT, XP_YOFS, XP_SNAKE, XP_GLIDE}},
                                         {"QUANT", 3, {XP_QUANT, XP_SCALE, XP_TRANS}}};
static const uint8_t XY_PATHS[8][16] = {
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},     /* rows */
    {0, 1, 2, 3, 7, 6, 5, 4, 8, 9, 10, 11, 15, 14, 13, 12},     /* rows, there and back */
    {0, 4, 8, 12, 1, 5, 9, 13, 2, 6, 10, 14, 3, 7, 11, 15},     /* columns */
    {0, 4, 8, 12, 13, 9, 5, 1, 2, 6, 10, 14, 15, 11, 7, 3},     /* columns, there and back */
    {0, 1, 2, 3, 7, 11, 15, 14, 13, 12, 8, 4, 5, 6, 10, 9},     /* a spiral in */
    {0, 1, 4, 8, 5, 2, 3, 6, 9, 12, 13, 10, 7, 11, 14, 15},     /* the diagonals */
    {0, 6, 15, 9, 2, 12, 7, 1, 11, 4, 14, 8, 3, 13, 5, 10},     /* a knight's walk */
    {5, 6, 10, 9, 0, 3, 15, 12, 1, 2, 7, 11, 14, 13, 8, 4}};    /* the middle, then the corners, then the edges */

static int32_t xy_count(int32_t c, float *dir, int mode)
{
    if (mode == 1)
        return (c + 3) & 3;
    if (mode == 2) {
        if (c + (int32_t)*dir > 3 || c + (int32_t)*dir < 0)
            *dir = -*dir;
        return c + (int32_t)*dir;
    }
    return (c + 1) & 3;
}
static int32_t snap_root(int32_t st, uint32_t mask)      /* the nearest note of a scale on C (ties go down) */
{
    int32_t k;
    for (k = 0; k <= 6; k++) {
        if (mask >> (uint32_t)((((st - k) % 12) + 12) % 12) & 1u)
            return st - k;
        if (mask >> (uint32_t)((((st + k) % 12) + 12) % 12) & 1u)
            return st + k;
    }
    return st;
}

static void xy_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float cx = d->st[0], cy = d->st[1], dx = d->st[2] ? d->st[2] : 1.0f, dy = d->st[3] ? d->st[3] : 1.0f;
    float lxc = d->st[4], lyc = d->st[5], lxm = d->st[6], lym = d->st[7], cv = d->st[8], mv = d->st[9];
    float si = d->st[11], gxk = d->st[12], gyk = d->st[13], yoff = d->st[14], qv = d->st[15];
    int32_t loc = (int32_t)d->st[10], snake = d->p[XP_SNAKE];
    uint32_t i, acc = d->touch ? d->touch : (uint16_t)d->step[1][0], xg = (uint16_t)d->step[1][1], yg = (uint16_t)d->step[1][2];
    int noclk = in[0] == zbuf && in[1] == zbuf, awake_x = d->vis[5], awake_y = d->vis[6];
    float gl = bd_clamp(4.0f / MS_SAMPLES(d->p[XP_GLIDE]), 0.0f, 1.0f);
    int32_t xo = d->p[XP_XOFS] + (in[4] != zbuf ? (int32_t)(in[4][0] * 4.0f + (in[4][0] < 0.0f ? -0.5f : 0.5f)) : 0);
    int32_t yo = d->p[XP_YOFS] + (in[5] != zbuf ? (int32_t)(in[5][0] * 4.0f + (in[5][0] < 0.0f ? -0.5f : 0.5f)) : 0);
    uint32_t mask = QSCALE_MASK[d->p[XP_SCALE]];
    if (noclk && d->touch && d->step[1][3] >= 0 && d->step[1][3] < 16) {   /* no clock: the last key picks */
        if (loc != d->step[1][3])
            mv = MS_SAMPLES(2);
        loc = d->step[1][3];
    }
    for (i = 0; i < n; i++) {
        int xc = pulse_hi(in[0], i) > 0.5f, yc = pulse_hi(in[1], i) > 0.5f;
        int xm = pulse_hi(in[2], i) > 0.5f, ym = pulse_hi(in[3], i) > 0.5f;
        int ex = logic_op(d->p[XP_XCLK], xc, xm), ey = logic_op(d->p[XP_YCLK], yc, ym), moved = 0, gx, gy;
        int32_t want = loc;
        if (d->p[XP_XFN] == 0 && xm && lxm <= 0.5f) {   /* MOD = RESET: back to the first column (snake: its start) */
            cx = 0.0f;
            si = 0.0f;
        }
        if (d->p[XP_YFN] == 0 && ym && lym <= 0.5f) {
            cy = 0.0f;
            yoff = 0.0f;
        }
        if (snake) {
            if (ex && lxc <= 0.5f) {
                int32_t s = (int32_t)si;
                s = d->p[XP_XCNT] == 1 ? (s + 15) & 15 : (s + 1) & 15;
                si = (float)s;
                moved = 1;
            }
            if (ey && lyc <= 0.5f) {
                yoff = (float)(((int32_t)yoff + 1) & 7);
                moved = 1;
            }
            if (moved)
                want = XY_PATHS[(snake - 1 + (int32_t)yoff) & 7][((int32_t)si + xo + yo * 4) & 15];
        } else {
            if (ex && lxc <= 0.5f) {
                cx = (float)xy_count((int32_t)cx, &dx, d->p[XP_XCNT]);
                moved = 1;
            }
            if (ey && lyc <= 0.5f) {
                cy = (float)xy_count((int32_t)cy, &dy, d->p[XP_YCNT]);
                moved = 2;
            }
            if (moved)
                want = ((((int32_t)cy + yo) & 3) << 2) | (((int32_t)cx + xo) & 3);
        }
        if (moved) {
            if (acc >> (uint32_t)want & 1u) {
                if (snake) {
                    gxk = (want & 3) != (loc & 3) ? MS_SAMPLES(2) : gxk;    /* snake: a skinny gate per axis moved */
                    gyk = (want >> 2) != (loc >> 2) ? MS_SAMPLES(2) : gyk;
                }
                loc = want;
                awake_x = awake_y = 1;
                mv = MS_SAMPLES(2);
            } else if (acc && d->p[XP_MISS] == 0) {         /* SEEK: on at once to the next location it may visit */
                int32_t k;
                for (k = 1; k < 16; k++)
                    if (acc >> (uint32_t)((want + k) & 15) & 1u) {
                        loc = (want + k) & 15;
                        break;
                    }
                awake_x = awake_y = 1;
                mv = MS_SAMPLES(2);
            } else {                                        /* SLEEP: it counts on, but stays (and stays quiet) */
                awake_x = awake_y = 0;
            }
        }
        lxc = (float)ex;
        lyc = (float)ey;
        lxm = (float)xm;
        lym = (float)ym;
        /* the gates: the clock's own length, through GATE x MOD and GATE x the other clock; the location's gate last */
        gx = logic_op(d->p[XP_XOPP], logic_op(d->p[XP_XGATE], xc, xm), yc);
        gy = logic_op(d->p[XP_YOPP], logic_op(d->p[XP_YGATE], yc, ym), xc);
        if (snake) {
            gx = gxk > 0.0f;
            gy = gyk > 0.0f;
        }
        out[2][i] = gx && awake_x && (xg >> (uint32_t)loc & 1u) ? 1.0f : 0.0f;
        out[3][i] = gy && awake_y && (yg >> (uint32_t)loc & 1u) ? 1.0f : 0.0f;
        {
            int32_t st = d->step[0][loc] + d->p[XP_TRANS], qs = st;
            int glide = (d->p[XP_XFN] == 1 && xm) || (d->p[XP_YFN] == 1 && ym);
            float t = (float)st * (1.0f / 60.0f), tq;
            if (d->p[XP_QUANT] == 2)
                qs = snap_root(st, mask);
            tq = (float)qs * (1.0f / 60.0f);
            cv = glide ? cv + (t - cv) * gl : t;
            qv = glide ? qv + (tq - qv) * gl : tq;
            out[0][i] = qv;
            out[1][i] = cv;
        }
        out[4][i] = mv > 0.0f ? 1.0f : 0.0f;
        out[5][i] = ((float)loc + 0.5f) * (1.0f / 16.0f);
        if (mv > 0.0f)
            mv -= 1.0f;
        if (gxk > 0.0f)
            gxk -= 1.0f;
        if (gyk > 0.0f)
            gyk -= 1.0f;
    }
    d->st[0] = cx; d->st[1] = cy; d->st[2] = dx; d->st[3] = dy; d->st[4] = lxc; d->st[5] = lyc; d->st[6] = lxm;
    d->st[7] = lym; d->st[8] = cv; d->st[9] = mv; d->st[10] = (float)loc; d->st[11] = si; d->st[12] = gxk;
    d->st[13] = gyk; d->st[14] = yoff; d->st[15] = qv;
    d->vis[0] = (uint8_t)loc;
    d->vis[1] = (uint8_t)cx;
    d->vis[2] = (uint8_t)cy;
    d->vis[3] = (uint8_t)(!awake_x && !awake_y);
    d->vis[4] = (uint8_t)((snake - 1 + (int32_t)yoff) & 7);
    d->vis[5] = (uint8_t)awake_x;
    d->vis[6] = (uint8_t)awake_y;
    d->at = (uint8_t)loc;
}

/* ---- MATRIX (Programmierer): one 4 x 4 grid of values read as ten sequencers, as the Z8000 does: four rows of 4 steps
 * (1-4) and the 16 steps through all rows, on ROW CLK; four columns of 4 steps (A-D) and the 16 steps through all
 * columns, on COL CLK. DIR high: backwards. RESET: all to their first step. Each value is -100..+100 % of RANGE. */
static const char *const MTX_IN[4] = {"ROW CLK", "COL CLK", "RESET", "DIR"};
static const uint8_t MTX_KIND[4] = {K_PULSE, K_PULSE, K_PULSE, K_PULSE};
static const char *const MTX_OUT[10] = {"ROW 1", "ROW 2", "ROW 3", "ROW 4", "COL A", "COL B", "COL C", "COL D", "ROWS 16",
                                        "COLS 16"};
static const uint8_t MTX_OK[10] = {K_MOD, K_MOD, K_MOD, K_MOD, K_MOD, K_MOD, K_MOD, K_MOD, K_MOD, K_MOD};
static const par_t MTX_PAR[5] = {
    {"RANGE", F_PCT, 0, 200, 100, 0, 0}, {"OFFSET", F_ST, -24, 24, 0, 0, 0}, {"QUANT", F_ENUM, 0, 2, 0, QMODES, PF_NOMOD},
    {"SCALE", F_ENUM, 0, 7, 0, QSCALES, PF_NOMOD}, {"SLEW", F_MS, 1, 2000, 1, 0, 0}};
static const sect_t MTX_SECT[2] = {{"GRID", 4, {IT_S, IT_S, IT_S, IT_S}}, {"RANGE", 4, {0, 1, 2, 3}}};

static float mtx_val(const bdev_t *d, int32_t cell)
{
    float t = (float)d->step[0][cell & 15] * 0.01f * (float)d->p[0] * 0.01f + (float)d->p[1] * (1.0f / 60.0f);
    if (d->p[2]) {
        float x = t * 60.0f;
        int32_t st = (int32_t)(x + (x >= 0.0f ? 0.5f : -0.5f));
        if (d->p[2] == 2)
            st = snap_root(st, QSCALE_MASK[d->p[3]]);
        t = (float)st * (1.0f / 60.0f);
    }
    return t;
}
static void mtx_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float hp = d->st[0], vp = d->st[1], lr = d->st[2], lc = d->st[3], lz = d->st[4];
    float sl = d->p[4] <= 1 ? 1.0f : bd_clamp(4.0f / MS_SAMPLES(d->p[4]), 0.0f, 1.0f);
    uint32_t i, k;
    for (i = 0; i < n; i++) {
        int back = in[3][i] > 0.5f;
        int32_t h = (int32_t)hp, v = (int32_t)vp;
        float tg[10];
        if (in[2][i] > 0.5f && lz <= 0.5f)
            h = v = 0;
        lz = in[2][i];
        if (in[0][i] > 0.5f && lr <= 0.5f)
            h = back ? (h + 15) & 15 : (h + 1) & 15;
        if (in[1][i] > 0.5f && lc <= 0.5f)
            v = back ? (v + 15) & 15 : (v + 1) & 15;
        lr = in[0][i];
        lc = in[1][i];
        hp = (float)h;
        vp = (float)v;
        for (k = 0; k < 4u; k++) {
            tg[k] = mtx_val(d, (int32_t)k * 4 + (h & 3));           /* row k, at the rows' column */
            tg[4 + k] = mtx_val(d, (v & 3) * 4 + (int32_t)k);       /* column k, at the columns' row */
        }
        tg[8] = mtx_val(d, h);                                      /* the 16 through the rows (top to bottom) */
        tg[9] = mtx_val(d, (v & 3) * 4 + (v >> 2));                 /* the 16 through the columns (left to right) */
        for (k = 0; k < 10u; k++) {
            d->st[6 + k] += (tg[k] - d->st[6 + k]) * sl;
            out[k][i] = d->st[6 + k];
        }
    }
    d->st[0] = hp; d->st[1] = vp; d->st[2] = lr; d->st[3] = lc; d->st[4] = lz;
    d->vis[0] = (uint8_t)hp;
    d->vis[1] = (uint8_t)vp;
    d->at = (uint8_t)hp;
}

/* ---- FILTERBANK (Terzfilter, in octaves): eight band-passes, 80 Hz .. 10 kHz, each with its level (modulate them: the
 * bands open and close). OUT is all of them; ODD and EVEN the alternate bands. */
static const char *const FB_IN[1] = {"SIGNAL"};
static const uint8_t FB_KIND[1] = {K_AUDIO};
static const char *const FB_OUT[3] = {"OUT", "ODD", "EVEN"};
static const uint8_t FB_OK[3] = {K_AUDIO, K_AUDIO, K_AUDIO};
static const par_t FB_PAR[10] = {
    {"80", F_PCT, 0, 100, 60, 0, 0}, {"160", F_PCT, 0, 100, 80, 0, 0}, {"320", F_PCT, 0, 100, 100, 0, 0},
    {"640", F_PCT, 0, 100, 70, 0, 0}, {"1K3", F_PCT, 0, 100, 90, 0, 0}, {"2K6", F_PCT, 0, 100, 50, 0, 0},
    {"5K1", F_PCT, 0, 100, 70, 0, 0}, {"10K", F_PCT, 0, 100, 40, 0, 0}, {"Q", F_TEN, 5, 300, 40, 0, 0},
    {"LEVEL", F_DB, -60, 12, 0, 0, 0}};
static const sect_t FB_SECT[3] = {{"LOW", 4, {0, 1, 2, 3}}, {"HIGH", 4, {4, 5, 6, 7}}, {"Q", 2, {8, 9}}};
static const float FB_G[8] = {0.00569677f, 0.01139391f, 0.02279078f, 0.04560525f, 0.09140060f, 0.18434120f,
                              0.38165156f, 0.89343967f};   /* tan(pi f / fs) */

static void fb_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float k = 10.0f / (float)(d->p[8] < 5 ? 5 : d->p[8]), lvl = bd_db(d->p[9]) * 0.7f, a1[8], a2[8], a3[8], gb[8];
    uint32_t b, i;
    for (b = 0; b < 8u; b++) {                      /* (TPT state-variable filters: stable up to the top band) */
        float g = FB_G[b];
        a1[b] = 1.0f / (1.0f + g * (g + k));
        a2[b] = g * a1[b];
        a3[b] = g * a2[b];
        gb[b] = (float)d->p[b] * 0.01f * k;         /* k: the band-pass at unity in its middle */
    }
    for (i = 0; i < n; i++) {
        float x = in[0][i], odd = 0.0f, even = 0.0f;
        for (b = 0; b < 8u; b++) {
            float *s = &d->st[2u * b], v3 = x - s[1], v1 = a1[b] * s[0] + a2[b] * v3, v2 = s[1] + a2[b] * s[0] + a3[b] * v3;
            s[0] = 2.0f * v1 - s[0];
            s[1] = 2.0f * v2 - s[1];
            if (b & 1u)
                even += v1 * gb[b];
            else
                odd += v1 * gb[b];
        }
        out[0][i] = (odd + even) * lvl;
        out[1][i] = odd * lvl;
        out[2][i] = even * lvl;
    }
}

/* ---- REVERB (Hallraum): four delay lines feeding each other (a feedback delay network) after diffusers. One per patch:
 * its lines live in the pool. Its feedback is soft-clipped, it can't run away. v0.9: TYPE
 *  CHAMBER  v0.8's small room (the lines up to half their length)
 *  PLATE    four diffusers, bright and dense, short lines
 *  SPRING   a chirping chain of allpasses, band-limited, a little drip (short, metallic)
 *  HALL     the lines at full length (twice the room), longer decay, darker */
#define REV_L0 3118u
#define REV_L1 3898u
#define REV_L2 4622u
#define REV_L3 5482u
#define REV_A0 225u
#define REV_A1 341u
#define REV_A2 142u
#define REV_A3 107u
#define REV_NL 8u
static int16_t rev_buf[REV_L0 + REV_L1 + REV_L2 + REV_L3 + REV_A0 + REV_A1 + REV_A2 + REV_A3] BENCH_POOL;
static const uint32_t REV_LEN[REV_NL] = {REV_L0, REV_L1, REV_L2, REV_L3, REV_A0, REV_A1, REV_A2, REV_A3};
static uint32_t rev_w[REV_NL];
static float rev_lp[4], rev_hp, rev_bl;
static const char *const REV_IN[1] = {"SIGNAL"};
static const uint8_t REV_KIND[1] = {K_AUDIO};
static const char *const REV_OUT[2] = {"L", "R"};
static const uint8_t REV_OK[2] = {K_AUDIO, K_AUDIO};
static const char *const REV_TYPES[4] = {"CHAMBER", "PLATE", "SPRING", "HALL"};
static const par_t REV_PAR[6] = {
    {"SIZE", F_PCT, 20, 100, 70, 0, 0}, {"DECAY", F_PCT, 0, 99, 60, 0, 0}, {"DAMP", F_PCT, 0, 100, 40, 0, 0},
    {"MIX", F_PCT, 0, 100, 35, 0, 0}, {"LEVEL", F_DB, -60, 6, 0, 0, 0}, {"TYPE", F_ENUM, 0, 3, 0, REV_TYPES, PF_NOMOD}};
static const sect_t REV_SECT[2] = {{"ROOM", 4, {5, 0, 1, 2}}, {"MIX", 2, {3, 4}}};

static int16_t *rev_line(uint32_t k)
{
    uint32_t o = 0, j;
    for (j = 0; j < k; j++)
        o += REV_LEN[j];
    return &rev_buf[o];
}
static float rev_ap(uint32_t k, float x, float g)    /* a Schroeder allpass */
{
    int16_t *b = rev_line(k);
    float y = (float)b[rev_w[k]] * (1.0f / 16384.0f), v = x + g * y;
    b[rev_w[k]] = (int16_t)(bd_clamp(v, -1.99f, 1.99f) * 16384.0f);
    rev_w[k] = rev_w[k] + 1u >= REV_LEN[k] ? 0u : rev_w[k] + 1u;
    return y - g * v;
}
static void rev_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    static const float SCALE[4] = {0.5f, 0.32f, 0.16f, 1.0f};   /* the lines' length per type (SIZE of their whole) */
    int type = d->p[5] & 3;
    float size = (float)d->p[0] * 0.01f * SCALE[type], g = (float)d->p[1] * 0.0098f, damp = 1.0f - (float)d->p[2] * 0.008f;
    float mix = (float)d->p[3] * 0.01f, lvl = bd_db(d->p[4]);
    int16_t *ln[4];
    uint32_t dl[4], i, k;
    if (type == 1)
        damp = 1.0f - (float)d->p[2] * 0.005f;          /* PLATE: brighter */
    else if (type == 3) {
        g = 0.55f + (float)d->p[1] * 0.0044f;           /* HALL: longer, darker */
        damp *= 0.8f;
    } else if (type == 2)
        g *= 0.9f;
    for (k = 0; k < 4u; k++) {
        ln[k] = rev_line(k);
        dl[k] = (uint32_t)((float)REV_LEN[k] * size);
        if (dl[k] < 64u)
            dl[k] = 64u;
        if (dl[k] > REV_LEN[k] - 1u)
            dl[k] = REV_LEN[k] - 1u;
    }
    for (i = 0; i < n; i++) {
        float x = in[0][i], a, y[4], h[4];
        if (type == 2) {                                /* SPRING: band-limited, then a chirping chain */
            rev_hp += (x - rev_hp) * 0.04f;
            rev_bl += ((x - rev_hp) - rev_bl) * 0.45f;
            a = rev_ap(7, rev_ap(6, rev_ap(5, rev_ap(4, rev_bl, 0.72f), 0.72f), 0.7f), 0.7f);
        } else if (type == 1) {                         /* PLATE: four diffusers */
            a = rev_ap(7, rev_ap(6, rev_ap(5, rev_ap(4, x * 0.5f, 0.65f), 0.65f), 0.6f), 0.6f);
        } else {
            a = rev_ap(5, rev_ap(4, x * 0.5f, 0.6f), 0.6f);
        }
        for (k = 0; k < 4u; k++) {
            uint32_t r = rev_w[k] + REV_LEN[k] - dl[k];
            r = r >= REV_LEN[k] ? r - REV_LEN[k] : r;
            y[k] = (float)ln[k][r] * (1.0f / 16384.0f);
            rev_lp[k] += (y[k] - rev_lp[k]) * damp;
        }
        h[0] = 0.5f * (rev_lp[0] + rev_lp[1] + rev_lp[2] + rev_lp[3]);   /* Hadamard: no energy added */
        h[1] = 0.5f * (rev_lp[0] - rev_lp[1] + rev_lp[2] - rev_lp[3]);
        h[2] = 0.5f * (rev_lp[0] + rev_lp[1] - rev_lp[2] - rev_lp[3]);
        h[3] = 0.5f * (rev_lp[0] - rev_lp[1] - rev_lp[2] + rev_lp[3]);
        for (k = 0; k < 4u; k++) {
            float w = bd_soft(a + h[k] * g);
            ln[k][rev_w[k]] = (int16_t)(w * 16384.0f);
            rev_w[k] = rev_w[k] + 1u >= REV_LEN[k] ? 0u : rev_w[k] + 1u;
        }
        out[0][i] = (x * (1.0f - mix) + (y[0] + y[2]) * mix) * lvl;
        out[1][i] = (x * (1.0f - mix) + (y[1] + y[3]) * mix) * lvl;
    }
}

/* ---- QUANTIZER (Tonleiter): a voltage to the nearest note of a scale (1/60 = a semitone, as OSC's FREQ counts it).
 * With TRIG patched it takes a new note only on a pulse. CHANGE: a pulse when the note changes */
static const char *const QNT_IN[3] = {"IN", "TRIG", "SHIFT"};
static const uint8_t QNT_KIND[3] = {K_MOD, K_PULSE, K_MOD};
static const char *const QNT_OUT[2] = {"OUT", "CHANGE"};
static const uint8_t QNT_OK[2] = {K_MOD, K_PULSE};
static const par_t QNT_PAR[4] = {
    {"SCALE", F_ENUM, 0, 7, 0, QSCALES, PF_NOMOD}, {"ROOT", F_ENUM, 0, 11, 0, NOTES12, PF_NOMOD},
    {"TRANSPOSE", F_ST, -24, 24, 0, 0, 0}, {"GLIDE", F_MS, 1, 2000, 1, 0, 0}};
static const sect_t QNT_SECT[1] = {{"SCALE", 4, {0, 1, 2, 3}}};

static void qnt_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    float o = d->st[0], held = d->st[1], lt = d->st[2], ch = d->st[3], last = d->st[4];
    float gl = d->p[3] <= 1 ? 1.0f : bd_clamp(4.0f / MS_SAMPLES(d->p[3]), 0.0f, 1.0f);
    int trig = in[1] != zbuf;
    uint32_t i, mask = QSCALE_MASK[d->p[0]];
    int32_t root = d->p[1];
    for (i = 0; i < n; i++) {
        float x;
        int32_t st;
        if (!trig || (in[1][i] > 0.5f && lt <= 0.5f))
            held = in[0][i] + (in[2] != zbuf ? in[2][i] * 0.4f : 0.0f);   /* SHIFT: +-1 = +-24 semitones */
        lt = in[1][i];
        x = held * 60.0f - (float)root;
        st = (int32_t)(x + (x >= 0.0f ? 0.5f : -0.5f));
        st = snap_root(st, mask) + root + d->p[2];
        x = (float)st * (1.0f / 60.0f);
        if (x != last) {
            ch = MS_SAMPLES(2);
            last = x;
        }
        o += (x - o) * gl;
        out[0][i] = o;
        out[1][i] = ch > 0.0f ? 1.0f : 0.0f;
        if (ch > 0.0f)
            ch -= 1.0f;
    }
    d->st[0] = o; d->st[1] = held; d->st[2] = lt; d->st[3] = ch; d->st[4] = last;
}

/* the devices' own buffers, cleared when one is added (dev_add_at) */
static void dev_state_clear(bdev_t *d, uint32_t i)
{
    uint32_t j;
    if (d->type == T_FSH) {
        float *z = &fsh_state[i].za[0];
        for (j = 0; j < sizeof(fsh_t) / sizeof(float); j++)
            z[j] = 0.0f;
    }
    if (d->type == T_ECHO)
        for (j = 0; j < ECHO_N; j++)
            echo_buf[j] = 0;
    if (d->type == T_REV) {
        for (j = 0; j < sizeof rev_buf / sizeof rev_buf[0]; j++)
            rev_buf[j] = 0;
        for (j = 0; j < REV_NL; j++)
            rev_w[j] = 0;
        for (j = 0; j < 4u; j++)
            rev_lp[j] = 0.0f;
        rev_hp = rev_bl = 0.0f;
    }
    if (d->type == T_ROT) {
        for (j = 0; j < ROT_N; j++)
            rot_buf[j] = 0.0f;
        rot_w = 0;
    }
}
