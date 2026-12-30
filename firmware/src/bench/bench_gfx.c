/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the M-VAVE FM-1. Copyright (C) 2026 Stephen (BENCH).
 * bench_gfx.c: BENCH's drawing layer. Everything is drawn into one 240x240 frame in RAM (the pool), then only the
 * rows that changed since the last frame go to the LCD (g_flush). The same file runs on the host (tools/bench_preview.c),
 * which writes the frame to an image: what the preview shows is what the FM-1 shows.
 * Pixels are RGB565 stored big-endian, the LCD's byte order, so a run of rows goes out as one DMA with no copy. */
#ifndef BENCH_POOL
#define BENCH_POOL
#endif

#define GW 240
#define GH 240
#define RGB(r, g, b) ((uint16_t)((((r) & 0xF8u) << 8) | (((g) & 0xFCu) << 3) | ((b) >> 3)))

/* the v0.2 palette */
/* v0.10: the colours are a theme (SETTINGS, THEME): DARK or LIGHT, and four colours each the user sets by R G B: the
 * selection (signal red), AUDIO, MOD and PULSE. theme_apply() fills g_pal; the C_ names read it */
enum { CI_INK, CI_CREAM, CI_WHITE, CI_GREY, CI_MID, CI_RULE, CI_SIGNAL, CI_SELBG, CI_SHADE, CI_PHOS, CI_PGRID, CI_PAXIS,
       CI_AUDIO, CI_MODK, CI_PULSEK, CI_N };
static uint16_t g_pal[CI_N] = {
    RGB(0x0B, 0x0B, 0x0A), RGB(0xE8, 0xE4, 0xD8), RGB(0xFF, 0xFF, 0xFF), RGB(0x8F, 0x8A, 0x7C), RGB(0x4A, 0x47, 0x40),
    RGB(0x2A, 0x29, 0x25), RGB(0xE0, 0x30, 0x1E), RGB(0x1C, 0x08, 0x06), RGB(0x3A, 0x38, 0x30), RGB(0x7C, 0xFF, 0x9A),
    RGB(0x24, 0x33, 0x1F), RGB(0x2F, 0x4A, 0x33), RGB(0xE8, 0xE4, 0xD8), RGB(0x7C, 0xFF, 0x9A), RGB(0xE0, 0x30, 0x1E)};
#define C_INK    g_pal[CI_INK]                  /* the ground */
#define C_CREAM  g_pal[CI_CREAM]                /* lines and text */
#define C_WHITE  g_pal[CI_WHITE]                /* values */
#define C_GREY   g_pal[CI_GREY]                 /* labels, idle outlines */
#define C_MID    g_pal[CI_MID]                  /* section outlines */
#define C_RULE   g_pal[CI_RULE]                 /* rules and strip dividers */
#define C_SIGNAL g_pal[CI_SIGNAL]               /* the selection (signal red by default) */
#define C_SELBG  g_pal[CI_SELBG]                /* behind a selected box */
#define C_SHADE  g_pal[CI_SHADE]                /* a filled step */
#define C_PHOS   g_pal[CI_PHOS]                 /* the scope's phosphor */
#define C_PGRID  g_pal[CI_PGRID]                /* the scope's graticule */
#define C_PAXIS  g_pal[CI_PAXIS]
#define C_KAUDIO g_pal[CI_AUDIO]                /* the kinds' colours: cables, tags */
#define C_KMOD   g_pal[CI_MODK]
#define C_KPULSE g_pal[CI_PULSEK]

/* the theme: mode 0 DARK, 1 LIGHT; each mode keeps its own four colours (R G B, 0..255): SELECT, AUDIO, MOD, PULSE */
static uint8_t th_mode;
static uint8_t th_rgb[2][4][3] = {{{0xE0, 0x30, 0x1E}, {0xE8, 0xE4, 0xD8}, {0x7C, 0xFF, 0x9A}, {0xE0, 0x30, 0x1E}},
                                  {{0xD0, 0x2A, 0x18}, {0x5A, 0x52, 0x45}, {0x1F, 0x8A, 0x3E}, {0xD0, 0x2A, 0x18}}};
static const uint8_t TH_DEF[2][4][3] = {{{0xE0, 0x30, 0x1E}, {0xE8, 0xE4, 0xD8}, {0x7C, 0xFF, 0x9A}, {0xE0, 0x30, 0x1E}},
                                        {{0xD0, 0x2A, 0x18}, {0x5A, 0x52, 0x45}, {0x1F, 0x8A, 0x3E}, {0xD0, 0x2A, 0x18}}};
static uint16_t th_col(uint32_t m, uint32_t k) { return RGB(th_rgb[m][k][0], th_rgb[m][k][1], th_rgb[m][k][2]); }
static void theme_apply(void)
{
    static const uint8_t BASE[2][12][3] = {
        {{0x0B, 0x0B, 0x0A}, {0xE8, 0xE4, 0xD8}, {0xFF, 0xFF, 0xFF}, {0x8F, 0x8A, 0x7C}, {0x4A, 0x47, 0x40}, {0x2A, 0x29, 0x25},
         {0, 0, 0}, {0x1C, 0x08, 0x06}, {0x3A, 0x38, 0x30}, {0x7C, 0xFF, 0x9A}, {0x24, 0x33, 0x1F}, {0x2F, 0x4A, 0x33}},
        {{0xEF, 0xEB, 0xE0}, {0x14, 0x14, 0x13}, {0x00, 0x00, 0x00}, {0x5E, 0x5A, 0x50}, {0xA8, 0xA2, 0x94}, {0xC9, 0xC3, 0xB3},
         {0, 0, 0}, {0xFB, 0xE4, 0xDE}, {0xD5, 0xCF, 0xBF}, {0x1F, 0x8A, 0x3E}, {0xD6, 0xDF, 0xD0}, {0xB4, 0xC8, 0xB2}}};
    uint32_t m = th_mode & 1u, k;
    for (k = 0; k < 12u; k++)
        g_pal[k] = RGB(BASE[m][k][0], BASE[m][k][1], BASE[m][k][2]);
    g_pal[CI_SIGNAL] = th_col(m, 0);
    g_pal[CI_AUDIO] = th_col(m, 1);
    g_pal[CI_MODK] = th_col(m, 2);
    g_pal[CI_PULSEK] = th_col(m, 3);
    if (m == 1u) {                                      /* LIGHT: the selected box's tint follows the accent */
        uint32_t r = th_rgb[1][0][0], g = th_rgb[1][0][1], b = th_rgb[1][0][2];
        g_pal[CI_SELBG] = RGB(0xFF - (0xFF - r) / 6u, 0xFF - (0xFF - g) / 6u, 0xFF - (0xFF - b) / 6u);
    } else {
        g_pal[CI_SELBG] = RGB(th_rgb[0][0][0] / 8u, th_rgb[0][0][1] / 8u, th_rgb[0][0][2] / 8u);
    }
}

static uint16_t gfb[GW * GH] BENCH_POOL __attribute__((aligned(4)));
static uint32_t g_rowsum[GH];               /* each row's checksum as last sent: g_flush sends only rows that differ */
static uint8_t g_force = 1;                 /* the next flush sends every row (after something else drew on the LCD) */

static uint16_t g_be(uint16_t c) { return (uint16_t)((c >> 8) | (c << 8)); }

static void g_clear(uint16_t c)
{
    uint32_t i, v = g_be(c);
    uint32_t *p = (uint32_t *)gfb, w = v | v << 16;
    for (i = 0; i < GW * GH / 2u; i++)
        p[i] = w;
}

static void g_fill(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c)
{
    int32_t i, j;
    uint16_t v = g_be(c);
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > GW) w = GW - x;
    if (y + h > GH) h = GH - y;
    if (w <= 0 || h <= 0)
        return;
    for (j = 0; j < h; j++) {
        uint16_t *p = &gfb[(y + j) * GW + x];
        for (i = 0; i < w; i++)
            p[i] = v;
    }
}

static void g_px(int32_t x, int32_t y, uint16_t c)
{
    if ((uint32_t)x < GW && (uint32_t)y < GH)
        gfb[y * GW + x] = g_be(c);
}

static void g_hline(int32_t x, int32_t y, int32_t w, uint16_t c) { g_fill(x, y, w, 1, c); }
static void g_vline(int32_t x, int32_t y, int32_t h, uint16_t c) { g_fill(x, y, 1, h, c); }

static void g_box(int32_t x, int32_t y, int32_t w, int32_t h, int32_t t, uint16_t c)   /* an outline t pixels thick */
{
    g_fill(x, y, w, t, c);
    g_fill(x, y + h - t, w, t, c);
    g_fill(x, y, t, h, c);
    g_fill(x + w - t, y, t, h, c);
}

static void g_dotted_h(int32_t x, int32_t y, int32_t w, int32_t every, uint16_t c)
{
    int32_t i;
    for (i = 0; i < w; i += every)
        g_px(x + i, y, c);
}
static void g_dotted_v(int32_t x, int32_t y, int32_t h, int32_t every, uint16_t c)
{
    int32_t i;
    for (i = 0; i < h; i += every)
        g_px(x, y + i, c);
}

/* circles (v0.9, the splash): an outline (midpoint) and a filled disc, integers only */
static void g_ring(int32_t cx, int32_t cy, int32_t r, uint16_t c)
{
    int32_t x = r, y = 0, e = 1 - r;
    while (x >= y) {
        g_px(cx + x, cy + y, c); g_px(cx - x, cy + y, c); g_px(cx + x, cy - y, c); g_px(cx - x, cy - y, c);
        g_px(cx + y, cy + x, c); g_px(cx - y, cy + x, c); g_px(cx + y, cy - x, c); g_px(cx - y, cy - x, c);
        y++;
        if (e < 0)
            e += 2 * y + 1;
        else {
            x--;
            e += 2 * (y - x) + 1;
        }
    }
}
static void g_disc(int32_t cx, int32_t cy, int32_t r, uint16_t c)
{
    int32_t y;
    for (y = -r; y <= r; y++) {
        int32_t w = 0;
        while ((w + 1) * (w + 1) + y * y <= r * r + r)
            w++;
        g_fill(cx - w, cy + y, 2 * w + 1, 1, c);
    }
}
static void g_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint16_t c)   /* Bresenham */
{
    int32_t dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int32_t dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int32_t err = dx + dy, e2;
    for (;;) {
        g_px(x0, y0, c);
        if (x0 == x1 && y0 == y1)
            return;
        e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* ---- text: UTF-8 in, the glyphs bench_fonts.h has (ASCII, · × Ä Ö Ü ß °, → ← ▸ ◂ ■ □) */
static uint32_t g_utf8(const char **ps)
{
    const uint8_t *s = (const uint8_t *)*ps;
    uint32_t c = *s++;
    if (c >= 0xE0u && (s[0] & 0xC0u) == 0x80u && (s[1] & 0xC0u) == 0x80u) {
        c = (c & 0x0Fu) << 12 | (uint32_t)(s[0] & 0x3Fu) << 6 | (s[1] & 0x3Fu);
        s += 2;
    } else if (c >= 0xC0u && (s[0] & 0xC0u) == 0x80u) {
        c = (c & 0x1Fu) << 6 | (s[0] & 0x3Fu);
        s += 1;
    }
    *ps = (const char *)s;
    return c;
}

static const bf_glyph_t *g_glyph(const bf_font_t *f, uint32_t cp)
{
    uint32_t i;
    if (f == &BF_SS8 && ((cp >= 'a' && cp <= 'z') || cp == 0xE4u || cp == 0xF6u || cp == 0xFCu))
        cp -= 32u;                                   /* Silkscreen: capitals only, as on the mock-ups (ä -> Ä) */
    if (cp >= 32u && cp < 127u)
        return &f->g[cp - 32u];                      /* (the table starts with ASCII 32..126 in order) */
    for (i = 95u; i < f->n; i++)
        if (f->g[i].cp == cp)
            return &f->g[i];
    return &f->g['?' - 32];
}

static int32_t g_text_w(const bf_font_t *f, const char *s)
{
    int32_t w = 0;
    while (*s)
        w += g_glyph(f, g_utf8(&s))->adv;
    return w;
}

/* draws s with the top of its capitals at y (so labels and values of different fonts line up by their capitals);
 * scale 1..4 doubles pixels for the splash. Returns the width drawn */
static int32_t g_text_s(const bf_font_t *f, int32_t x, int32_t y, const char *s, uint16_t c, int32_t scale)
{
    int32_t x0 = x, top = y - (int32_t)f->cap_top * scale;
    while (*s) {
        const bf_glyph_t *g = g_glyph(f, g_utf8(&s));
        const uint16_t *r = &f->rows[g->off];
        uint32_t row, col;
        for (row = 0; row < f->h; row++) {
            uint16_t bits = r[row];
            for (col = 0; bits; col++, bits = (uint16_t)(bits << 1))
                if (bits & 0x8000u) {
                    if (scale == 1)
                        g_px(x + (int32_t)col, top + (int32_t)row, c);
                    else
                        g_fill(x + (int32_t)col * scale, top + (int32_t)row * scale, scale, scale, c);
                }
        }
        x += g->adv * scale;
    }
    return x - x0;
}
static int32_t g_text(const bf_font_t *f, int32_t x, int32_t y, const char *s, uint16_t c) { return g_text_s(f, x, y, s, c, 1); }
static void g_text_r(const bf_font_t *f, int32_t right, int32_t y, const char *s, uint16_t c) { g_text(f, right - g_text_w(f, s), y, s, c); }
static void g_text_c(const bf_font_t *f, int32_t mid, int32_t y, const char *s, uint16_t c) { g_text(f, mid - g_text_w(f, s) / 2, y, s, c); }

/* ---- small number formatting (no libc printf) */
static char *g_put(char *d, const char *s)
{
    while (*s)
        *d++ = *s++;
    *d = 0;
    return d;
}
static char *g_int(char *d, int32_t v)
{
    char t[12];
    uint32_t n = 0, u = v < 0 ? (uint32_t)-v : (uint32_t)v;
    if (v < 0)
        *d++ = '-';
    do {
        t[n++] = (char)('0' + u % 10u);
        u /= 10u;
    } while (u);
    while (n)
        *d++ = t[--n];
    *d = 0;
    return d;
}
static char *g_fix1(char *d, int32_t tenths)          /* 4401 -> "440.1" */
{
    if (tenths < 0) {
        *d++ = '-';
        tenths = -tenths;
    }
    d = g_int(d, tenths / 10);
    *d++ = '.';
    *d++ = (char)('0' + tenths % 10);
    *d = 0;
    return d;
}

/* ---- the v0.2 page furniture */
#define G_BAR_H 16                                  /* the red top bar */
#define G_STRIP_Y 212                               /* the K1..K4 strip */

static void g_topbar(const char *left, const char *right)
{
    g_fill(0, 0, GW, G_BAR_H, C_SIGNAL);
    g_text(&BF_SS8, 5, 5, left, C_INK);
    g_text_r(&BF_SS8, GW - 5, 5, right, C_INK);
}

static void g_section(int32_t x, int32_t y, int32_t w, int32_t h, const char *label, int sel)
{
    if (sel)
        g_fill(x + 1, y + 1, w - 2, h - 2, C_SELBG);
    g_box(x, y, w, h, 1, sel ? C_SIGNAL : C_MID);
    if (label)
        g_text(&BF_SS8, x + 4, y + 4, label, sel ? C_SIGNAL : C_GREY);
}

static const bf_font_t *g_valfont = &BF_VT20;   /* the knob values: B (VT323 20) or A (VT323 15), GLO > SETTINGS */

static void g_strip(const char *const lab[4], const char *const val[4], int hot)   /* hot: the knob in red, -1 none */
{
    int32_t k, x;
    g_hline(0, G_STRIP_Y, GW, C_RULE);
    for (k = 0; k < 4; k++) {
        x = k * 60;
        if (k)
            g_vline(x, G_STRIP_Y, GH - G_STRIP_Y, C_RULE);
        g_text(&BF_SS8, x + 4, G_STRIP_Y + 5, lab[k], C_GREY);
        {                                       /* a value too wide for its knob is cut */
            char b[24];
            uint32_t n = 0;
            while (val[k][n] && n < sizeof b - 1u) {
                b[n] = val[k][n];
                n++;
            }
            b[n] = 0;
            while (n && g_text_w(g_valfont, b) > 55) {
                do
                    n--;
                while (n && (b[n] & 0xC0) == 0x80);
                b[n] = 0;
            }
            g_text(g_valfont, x + 4, G_STRIP_Y + (g_valfont == &BF_VT20 ? 14 : 16), b, k == hot ? C_SIGNAL : C_WHITE);
        }
    }
}

#ifndef BENCH_HOST
/* the rows that changed go out; a run of changed rows is one window and one DMA per 16 rows (7.5 KB) */
static void g_flush(void)
{
    uint32_t y = 0, y0, i, s;
    while (y < GH) {
        const uint32_t *p = (const uint32_t *)&gfb[y * GW];
        for (s = 0, i = 0; i < GW / 2u; i++)
            s = (s << 5 | s >> 27) ^ p[i];
        if (!g_force && s == g_rowsum[y]) {
            y++;
            continue;
        }
        g_rowsum[y] = s;
        y0 = y++;
        while (y < GH && y - y0 < 16u) {         /* extend the run while rows keep differing */
            p = (const uint32_t *)&gfb[y * GW];
            for (s = 0, i = 0; i < GW / 2u; i++)
                s = (s << 5 | s >> 27) ^ p[i];
            if (!g_force && s == g_rowsum[y])
                break;
            g_rowsum[y] = s;
            y++;
        }
        lcd_blit(0, y0, GW, y - y0, &gfb[y0 * GW]);
    }
    g_force = 0;
}
/* before the next frame is drawn: the last DMA may still be reading the frame */
static void g_begin(void) { lcd_sync(); }
#endif
