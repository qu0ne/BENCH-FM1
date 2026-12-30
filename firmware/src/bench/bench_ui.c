/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the M-VAVE FM-1. Copyright (C) 2026 Stephen (BENCH).
 * bench_ui.c: the pages (v0.11: REC records keys and knobs into a sequencer; v0.10: OCT keys, PRESET devices, GLO held: PATCH, SETTINGS, MANUAL). Click, then scroll: a button moves to the next thing, the knobs scroll and set.
 *  EDIT: the next section of a device (its knobs, OUT, IN), the next group on PATCH and SETTINGS.
 *  LFO / ENV / FX / SEQ: jump to a device of that family; again: the next one. ARP: ADD (ALGO the family, PRESET the
 *  device; the device selected when ADD opened is patched around first). HOME: HOME; again: the next view; held: undo.
 *  GLO: the GLO pop-up (HOME: a new patch, VOICE / COMPLEX / CHAOS / INIT, played by KEYS / SEQ / BOTH; a device: roll
 *  it, SENSE / DICE); SEL rolls, GLO closes. GLO held: PATCH, then SETTINGS. On SAVE: GLO rolls a name, FX sends over USB.
 *  SAVE: projects and patches, and WERK (the factory patches). SEL: confirm; held, a shift: the knobs in fine steps,
 *  + PLAY: every sequencer from the top; tapped on a step grid: that step on / off (PULSES), 0 (VOLTAGE), x1 (TIME).
 *  PLAY: run (from the top) / stop (stopped at power-up). OCT- / OCT+: previous / next device.
 * Integer maths only (floats live in the audio ISR). */

enum { PG_HOME, PG_DEV, PG_ADD, PG_PATCH, PG_SET, PG_SAVE, PG_MAN };
#include "bench_gen.h"
static void draw_rx(void);                              /* bench_sysex.c */
static void slot_mark(uint32_t slot);                   /* (v0.10: the resume, before save_patch) */
static void rx_load(void);
static struct {
    uint8_t page, back, hsel, hview, cur, sect;
    uint8_t row;                                        /* rows: OUT / IN, PATCH, SETTINGS, lists */
    uint8_t step;                                       /* a sequencer's selected step; XY / MATRIX: the grid row */
    uint8_t xyc;                                        /* XY ACCESS / GATES: the cursor (location), GATES: X or Y */
    uint8_t xyg;
    uint8_t afam, asel, asect;                          /* ADD */
    uint8_t pgroup;                                     /* PATCH: the group */
    int8_t hot;                                         /* the K knob turned last (0..3), -1 none */
    uint32_t hot_ms;
    uint8_t rm_arm;                                     /* 1 device (HOME), 2 cable, 3 load (SAVE): SEL does it */
    uint32_t rm_ms;
    uint8_t zoom, sgain;
    int16_t scope[SCOPE_N], scope_r[SCOPE_N];
    uint8_t scope_ok;
    const char *toast;                                  /* a short message above the strip */
    uint32_t toast_ms;
    uint8_t autop, font, lights, gmode, gdepth, gcab;   /* settings: AUTO-PATCH, value font, button lights, GLO */
    uint8_t sproj, spat, ssect, spos, sover;            /* SAVE: project, patch, section, the letter edited, replace? */
    uint8_t fine, sel_down, sel_used;                   /* SEL held: knobs move in their smallest steps (a shift) */
    uint8_t glop, gtype, gplay, grolled;                /* the GLO pop-up: 1 a new patch, 2 this device; its choices */
    uint8_t setg;                                       /* SETTINGS: 0 PANEL, 1 CLOCK + USB, 2 THEME, 3 REC */
    uint8_t thk;                                        /* THEME: the colour being set */
    uint8_t lastslot, pdirty;                           /* the slot the patch came from (64+: WERK, 0xFF none), changed */
    uint16_t slot_crc;
    uint8_t actx;                                       /* ADD: the device selected when ADD opened (0xFF none) */
    uint8_t usbq;                                       /* USB AUDIO: 0 STEREO, 1 4 OUTS */
    uint8_t lastgen;                                    /* the kind of the last new patch (0xFF: a roll) */
    uint8_t glop_home;                                  /* HOME went down on the pop-up */
    uint8_t rx;                                         /* a patch came over USB: the card asks (bench_sysex.c) */
    uint32_t rx_ms;
    uint8_t glo_down, glo_fired, home_down, home_fired;
    uint32_t glo_ms, home_ms;
    uint8_t card;                                       /* the randomize card is up */
    uint32_t card_ms;
    uint8_t card_dev;                                   /* what was rolled: a device, or 0xFF the whole patch */
    char card_l[3][32];
    uint8_t set_dirty;
    uint32_t cc_seen;                                   /* v0.12: MIDI controllers seen (CC LEARN) */
    uint8_t chaos;                                      /* v0.12: CHAOS's try (1 .. 6) while it listens, 0 none */
    uint8_t rec, rec_seq, rec_pos;                      /* v0.11 REC: armed, the sequencer it records into, step record's next step */
    uint8_t rec_down, rec_fired;
    uint32_t rec_ms;
    uint8_t qwatch, rerolls;                            /* the audibility watch after a roll */
    int16_t qmax;
    uint32_t qwatch_ms;
} ui = {.hot = -1, .zoom = 4, .sgain = 1, .autop = 1, .font = 1, .lights = 1, .gdepth = 60, .card_dev = 0xFF, .actx = 0xFF,
         .gplay = 1, .lastslot = 0xFF};

/* the picker: turning a cable knob opens the whole list; SEL takes the choice, HOME (or 4 s) keeps the old one */
#define PK_MAX 400
static struct {
    uint8_t on, kind, knob, newcab, chain;              /* kind 1: where a cable goes, 2: where it comes from;
                                                           chain: a new cable, its target picked next */
    int8_t cab, od, oi;                                 /* the cable, and its old end */
    uint16_t n, cur;
    int8_t ed[PK_MAX], ei[PK_MAX];                      /* entries: ei < 0 a device's heading; ed < 0 "NONE" */
    uint32_t ms;
} pk BENCH_POOL;

static void toast(const char *t)
{
    ui.toast = t;
    ui.toast_ms = fm1_ms;
}
static int32_t clampi(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }

/* ---- names */
static const char *const SHORT_DEV[T_COUNT] = {"SCOPE", "OSC", "NOI", "AMP", "MIX", "LFO", "PLS", "ENV", "S&H",
                                                "FOL", "FLT", "KEYS", "TIME", "PSEQ", "VOLT", "RING", "SHFT", "BRST",
                                                "GATE", "GEIG", "LOG", "CNT", "CMP", "ECHO", "OUT", "XY", "MTX", "FBNK",
                                                "REV", "QNT", "ROT", "XF", "SW", "MIDI"};
static const char *const SHORT_IN[T_COUNT][10] = {
    {"SCOPE"}, {"FRQ", "FM", "AM", "SYN"}, {"LVL", "COL"}, {"SIG", "GAIN"},
    {"IN1", "IN2", "IN3", "IN4", "LV1", "LV2", "LV3", "LV4"},
    {"FRQ", "RST"}, {"RATE", "TRIG"}, {"TRIG", "TIME"}, {"SIG", "CLK"}, {"SIG"}, {"SIG", "FRQ", "RES"}, {""},
    {"RATE", "RST"}, {"STEP", "PH"}, {"STEP", "SMO", "OFS"},
    {"X", "Y"}, {"SIG", "SHFT"}, {"SIG", "CLK"}, {"SIG", "THR"}, {"RATE"}, {"A", "B"}, {"CLK", "RST"}, {"A", "B"},
    {"SIG", "TIME"}, {"L", "R", "3", "4"}, {"XCLK", "YCLK", "XMOD", "YMOD", "XCV", "YCV"}, {"RCLK", "CCLK", "RST", "DIR"},
    {"SIG"}, {"SIG"}, {"IN", "TRIG", "SHFT"}, {"L", "R", "SPD", "BRK"}, {"A", "B", "BLND"},
    {"I1", "I2", "I3", "I4", "I5", "I6", "I7", "I8", "CLK", "RST"}, {""}};
static const char *const SHORT_OUT[T_COUNT][MAXOUT] = {
    {""}, {"OUT", "SIN", "RECT", "SAW", "TRI", "CLK"}, {""}, {""}, {"L", "R", "O1", "O2", "O3", "O4"},
    {"OUT", "SIN", "TRI", "SAW", "RECT"}, {"OUT", "INV"}, {"OUT", "INV", "END"}, {""}, {"OUT", "GATE"},
    {"OUT", "LOW", "BAND", "HIGH"}, {"GATE", "TRIG", "PITCH", "LOW", "MID", "HIGH"},
    {"PLS", "STEP", "PH", "LEN"}, {"TRIG", "GATE"}, {""},
    {""}, {"UP", "DOWN"}, {"OUT", "GATE"}, {"OUT", "GATE"}, {"CLK", "TRIG"}, {"AND", "OR", "XOR", "NOTA"},
    {"/N", "/2", "/4", "/8", "CNT"}, {"SUM", "DIFF", "PROD", "MIN", "MAX", "ABS"}, {"OUT", "WET", "L", "R"}, {""},
    {"QCV", "CV", "GX", "GY", "MOVE", "LOC"}, {"R1", "R2", "R3", "R4", "CA", "CB", "CC", "CD", "R16", "C16"},
    {"OUT", "ODD", "EVEN"}, {"L", "R"}, {"OUT", "CHG"}, {"L", "R"}, {"OUT", "INV"},
    {"OUT", "O1", "O2", "O3", "O4", "O5", "O6", "O7", "O8", "POS"},
    {"GATE", "TRIG", "PITCH", "VEL", "BEND", "CCA", "CCB", "CCC", "CCD"}};

static const char *in_short_nm(uint32_t type, uint32_t i, char *tmp)   /* "FRQ"; a knob's input: its name, cut */
{
    const type_t *t = &TYPES[type];
    uint32_t k;
    if (i < t->nin)
        return SHORT_IN[type][i];
    for (k = 0; k < 5u && t->par[i - t->nin].name[k]; k++)
        tmp[k] = t->par[i - t->nin].name[k];
    tmp[k] = 0;
    return tmp;
}

/* a cable of these kinds is unusual (still allowed): into a PULSE input from anything but a pulse, or into an AUDIO
 * input from a control voltage. The SCOPE takes anything. */
static int kind_odd(uint32_t src, uint32_t dst, uint32_t dst_type)
{
    if (dst_type == T_SCOPE)
        return 0;
    return (dst == K_PULSE && src != K_PULSE) || (dst == K_AUDIO && src != K_AUDIO);
}
static const char *KIND_TXT[3] = {"AUDIO", "MOD", "PULSE"};
static uint16_t kind_col(uint32_t k) { return k == K_AUDIO ? C_KAUDIO : k == K_MOD ? C_KMOD : C_KPULSE; }
static void kind_tag(int32_t right, int32_t y, uint32_t k)   /* a filled tag: AUDIO / MOD / PULSE */
{
    const char *t = KIND_TXT[k];
    int32_t w = g_text_w(&BF_SS8, t) + 4;
    g_fill(right - w, y - 2, w, 9, kind_col(k));
    g_text(&BF_SS8, right - w + 2, y, t, C_INK);
}

static char *dev_name(char *b, uint32_t di)             /* "OSC 1" */
{
    const bdev_t *d = &devs[di];
    if (d->type == T_SCOPE || d->type == T_OUT)
        return g_put(b, TYPES[d->type].name);
    b = g_put(b, TYPES[d->type].name);
    *b++ = ' ';
    return g_int(b, d->num);
}
static char *dev_short(char *b, uint32_t di)            /* "OSC1" */
{
    const bdev_t *d = &devs[di];
    b = g_put(b, SHORT_DEV[d->type]);
    return d->type == T_SCOPE || d->type == T_OUT ? b : g_int(b, d->num);
}
static char *in_short(char *b, int dd, int di)          /* "AMP1 SIG", "SCOPE", "OUT L" */
{
    char tmp[8];
    if (dd < 0)
        return g_put(b, "—");
    b = dev_short(b, (uint32_t)dd);
    if (devs[dd].type == T_SCOPE)
        return b;
    *b++ = ' ';
    return g_put(b, in_short_nm(devs[dd].type, (uint32_t)di, tmp));
}
static char *out_short(char *b, int sd, int so)         /* "OSC2 SIN", "AMP1" */
{
    if (sd < 0)
        return g_put(b, "—");
    b = dev_short(b, (uint32_t)sd);
    if (TYPES[devs[sd].type].nout > 1u) {
        *b++ = ' ';
        b = g_put(b, SHORT_OUT[devs[sd].type][so]);
    }
    return b;
}

/* ---- values */
static char *fmt_val(char *b, const par_t *p, int32_t v)
{
    switch (p->fmt) {
    case F_HZ:
        if (v < 10000)
            b = g_fix1(b, v);
        else
            b = g_int(b, v / 10);
        return g_put(b, " HZ");
    case F_CENT:
        if (v > 0)
            *b++ = '+';
        return g_put(g_int(b, v), " CT");
    case F_DB:
        if (v > 0)
            *b++ = '+';
        return v <= -60 ? g_put(b, "OFF") : g_put(g_int(b, v), " DB");
    case F_PCT:
        return g_put(g_int(b, v), "%");
    case F_ENUM:
        return g_put(b, p->names[v]);
    case F_MS:
        if (v < 1000)
            return g_put(g_int(b, v), " MS");
        return g_put(g_fix1(b, v / 100), " S");
    case F_TEN:
        return g_fix1(b, v);
    case F_INT:
        return g_int(b, v);
    case F_SHZ:
        if (v > 0)
            *b++ = '+';
        return g_put(g_fix1(b, v), " HZ");
    case F_ST:
        if (v > 0)
            *b++ = '+';
        return g_put(g_int(b, v), " ST");
    case F_CC:                                          /* v0.12: a MIDI controller */
        return v < 0 ? g_put(b, "LEARN") : g_int(g_put(b, "CC "), v);
    case F_NOTE: {
        int32_t n = v + 36;                             /* semitones from C3 */
        b = g_put(b, NOTES12[((n % 12) + 12) % 12]);
        return g_int(b, (n >= 0 ? n : n - 11) / 12);
    }
    default:                                            /* F_PAN */
        if (!v)
            return g_put(b, "C");
        *b++ = v < 0 ? 'L' : 'R';
        return g_int(b, v < 0 ? -v : v);
    }
}
static char *note_name(char *b, int32_t st)             /* semitones from C3: "C3", "D#2" */
{
    static const par_t NP = {"", F_NOTE, -48, 48, 0, 0, 0};
    return fmt_val(b, &NP, st);
}
static char *fmt_amt(char *b, uint32_t kind, int32_t v)
{
    if (kind == K_PULSE)
        return g_put(b, "—");
    if (kind == K_MOD && v > 0)
        *b++ = '+';
    return g_put(g_int(b, v), "%");
}

static int32_t step_par(const par_t *p, int32_t v, int32_t clicks)
{
    int32_t k = (clicks > 2 || clicks < -2) && p->fmt != F_ST && p->fmt != F_INT ? clicks * 5 : clicks;
    if (ui.fine && p->fmt != F_ENUM) {                  /* SEL held: the smallest step (0.1 Hz, 1 ms, 1 %) */
        v += clicks;
        return v < p->min ? p->min : v > p->max ? p->max : v;
    }
    if (p->fmt == F_HZ) {
        int64_t f = v;
        for (k = clicks; k > 0; k--)
            f = f * 105946 / 100000 + (f < 18 ? 1 : 0);
        for (k = clicks; k < 0; k++)
            f = f * 100000 / 105946;
        v = (int32_t)f;
    } else if (p->fmt == F_MS) {                       /* times: about 12 % a click, 1 ms at the bottom */
        for (k = clicks; k > 0; k--)
            v = v + (v >> 3) + 1;
        for (k = clicks; k < 0; k++)
            v = v - (v >> 3) - 1;
    } else if (p->fmt == F_ENUM) {
        int32_t n = p->max - p->min + 1;
        return p->min + ((v - p->min + clicks) % n + n) % n;
    } else if (p->fmt == F_PAN) {
        v += k * 5;
    } else if (p->fmt == F_SHZ) {                      /* shift: finer near zero */
        int32_t a = v < 0 ? -v : v;
        v += clicks * (a / 10 > 1 ? a / 10 : 1);
    } else {
        v += k;
    }
    return v < p->min ? p->min : v > p->max ? p->max : v;
}

/* ---- lists */
/* HOME's devices in signal order (sources first), then the OUTPUT; "+ ADD" after them while there is room */
static uint32_t vis_list(uint8_t *v)
{
    const route_t *rt = &routes[route_cur];
    uint32_t k, n = 0;
    for (k = 0; k < rt->n; k++)
        if (rt->order[k] >= 2u && devs[rt->order[k]].used)
            v[n++] = rt->order[k];
    for (k = 2; k < MAXDEV; k++)                        /* (anything the routing hasn't picked up yet) */
        if (devs[k].used) {
            uint32_t j, seen = 0;
            for (j = 0; j < n; j++)
                seen |= v[j] == k;
            if (!seen)
                v[n++] = (uint8_t)k;
        }
    v[n++] = (uint8_t)D_OUT;
    return n;
}

static uint32_t in_sources(uint32_t di, uint32_t in, int8_t *cc)   /* the cables into one input */
{
    uint32_t c, n = 0;
    for (c = 0; c < ncab; c++)
        if (cabs[c].dd == (int8_t)di && cabs[c].di == (int8_t)in && cabs[c].sd >= 0)
            cc[n++] = (int8_t)c;
    return n;
}
static uint32_t out_cabs(uint32_t di, uint32_t o, int8_t *cc)   /* the cables from one output */
{
    uint32_t c, n = 0;
    for (c = 0; c < ncab; c++)
        if (cabs[c].sd == (int8_t)di && cabs[c].so == (int8_t)o && cabs[c].dd >= 0)
            cc[n++] = (int8_t)c;
    return n;
}

/* a device page's OUT / IN section as rows: one row per cable, and a row for a port with none */
#define RMAX 96
typedef struct { uint8_t port; int8_t cab; } prow_t;
static uint32_t port_rows(uint32_t di, uint32_t side, prow_t *r)   /* side 1: OUT, 0: IN */
{
    const type_t *t = &TYPES[devs[di].type];
    uint32_t np = side ? t->nout : in_total(t), p, n = 0, k, m;
    int8_t cc[MAXCAB];
    for (p = 0; p < np && n < RMAX; p++) {
        if (!side && !in_shown(t, p))
            continue;
        m = side ? out_cabs(di, p, cc) : in_sources(di, p, cc);
        if (!m) {
            r[n].port = (uint8_t)p;
            r[n++].cab = -1;
        }
        for (k = 0; k < m && n < RMAX; k++) {
            r[n].port = (uint8_t)p;
            r[n++].cab = cc[k];
        }
    }
    return n;
}

/* ---- a device page's sections: its knob sections, then OUT (if it has outputs) and IN (if it has inputs) */
enum { SK_PAR, SK_OUT, SK_IN };
static uint32_t dev_nsect(const bdev_t *d, uint8_t *kind)
{
    const type_t *t = &TYPES[d->type];
    uint32_t s, n = 0, i, shown = 0;
    for (s = 0; s < t->nsect; s++)
        kind[n++] = SK_PAR;
    if (t->nout)
        kind[n++] = SK_OUT;
    for (i = 0; i < in_total(t); i++)
        shown += in_shown(t, i) ? 1u : 0u;
    if (shown)
        kind[n++] = SK_IN;
    return n;
}
/* a knob section as the page shows it: the ENVELOPE's TIME section has only the knobs its MODE uses (v0.9) */
static const sect_t *dev_sect(const bdev_t *d, uint32_t s, sect_t *tmp)
{
    const sect_t *sc = &TYPES[d->type].sect[s];
    if (d->type == T_IMP && s == 0u && d->p[5] != 1) {  /* AD, LOOP: ATTACK DECAY; AR: ATTACK RELEASE */
        *tmp = *sc;
        tmp->n = 2;
        tmp->item[1] = d->p[5] == 3 ? 3u : 1u;
        return tmp;
    }
    return sc;
}
static const char *sect_title(const bdev_t *d, uint32_t s, uint32_t k)
{
    if (k == SK_OUT)
        return "OUT ▸";
    if (k == SK_IN)
        return "IN ◂";
    return TYPES[d->type].sect[s].title;
}

/* ================================================================== drawing */
static void fit_text(char *b, int32_t maxw)             /* shorten to maxw pixels, ".." at the end */
{
    uint32_t n = 0;
    while (b[n])
        n++;
    if (g_text_w(&BF_SS8, b) <= maxw)
        return;
    while (n > 2u) {
        n--;
        while (n && (b[n] & 0xC0) == 0x80)              /* (not inside a UTF-8 letter) */
            n--;
        b[n] = 0;
        g_put(b + n, "..");
        if (g_text_w(&BF_SS8, b) <= maxw)
            return;
        b[n] = 0;
    }
}

static void g_tri(int32_t x, int32_t y, int up, uint16_t c)   /* a small arrow head, 7 wide */
{
    int32_t i;
    for (i = 0; i < 4; i++)
        g_hline(x + i, up ? y + i : y + 3 - i, 7 - 2 * i, c);
}
/* a list's scroll bar (right edge) and its arrows: there is more above / below */
static void g_scroll(int32_t x, int32_t y, int32_t h, uint32_t first, uint32_t vis, uint32_t total)
{
    int32_t bh, by;
    if (total <= vis)
        return;
    g_fill(x, y, 3, h, C_RULE);
    bh = h * (int32_t)vis / (int32_t)total;
    bh = bh < 6 ? 6 : bh;
    by = y + (h - bh) * (int32_t)first / (int32_t)(total - vis);
    g_fill(x, by, 3, bh, C_SIGNAL);
    if (first)
        g_tri(x - 8, y, 1, C_SIGNAL);
    if (first + vis < total)
        g_tri(x - 8, y + h - 5, 0, C_SIGNAL);
}
static uint32_t list_first(uint32_t row, uint32_t vis, uint32_t total)   /* keeps the selected row in view */
{
    uint32_t f = row >= vis / 2u ? row - vis / 2u : 0u;
    if (f + vis > total)
        f = total > vis ? total - vis : 0u;
    return f;
}

/* the section tabs under the top bar: the selected one filled; too many for the width: a window round it */
#define TAB_Y 19
#define BODY_Y 32
static void draw_tabs(const char *const *names, uint32_t n, uint32_t cur, const char *hint)
{
    int32_t w[12], x = 4, tot = 0, hw = hint ? g_text_w(&BF_SS8, hint) + 6 : 0;
    uint32_t i, first = 0;
    for (i = 0; i < n && i < 12u; i++) {
        w[i] = g_text_w(&BF_SS8, names[i]) + 6;
        tot += w[i] + 2;
    }
    while (first < cur && tot > 236 - hw) {
        tot -= w[first] + 2;
        first++;
    }
    for (i = first; i < n && i < 12u; i++) {
        if (x + w[i] > 236 - hw && i > cur)
            break;
        if (i == cur)
            g_fill(x, TAB_Y, w[i], 11, C_SIGNAL);
        else
            g_box(x, TAB_Y, w[i], 11, 1, C_RULE);
        g_text(&BF_SS8, x + 3, TAB_Y + 2, names[i], i == cur ? C_INK : C_GREY);
        x += w[i] + 2;
    }
    if (hint)
        g_text_r(&BF_SS8, 236, TAB_Y + 2, hint, C_GREY);
}

/* the scope: the trace keeps to its own window, below the label line */
static void draw_scope(int32_t x, int32_t y, int32_t w, int32_t h, const char *label, const char *right, const int16_t *sb,
                       uint16_t col)
{
    int32_t top = y + 14, bot = y + h - 2, i, mid = (top + bot) / 2, amp = (bot - top) / 2 - 1, px = 0, py = mid;
    for (i = 24; i < w; i += 24)
        g_dotted_v(x + i, top, bot - top, 3, C_PGRID);
    for (i = 1; i < 4; i++)
        g_dotted_h(x, top + (bot - top) * i / 4, w, 3, C_PGRID);
    g_hline(x, mid, w, C_PAXIS);
    if (ui.scope_ok)
        for (i = 0; i < w; i++) {
            int32_t v = sb[i * (int32_t)SCOPE_N / w] * (int32_t)ui.sgain;
            int32_t yy = mid - v * amp / 16384;
            yy = yy < top ? top : yy > bot ? bot : yy;
            if (i)
                g_line(x + px, py, x + i, yy, col);
            px = i;
            py = yy;
        }
    g_fill(x, y, w, 13, C_INK);
    g_text(&BF_SS8, x + 5, y + 4, label, col);
    g_text_r(&BF_SS8, x + w - 5, y + 4, right, col);
}

static void top_audio(char *b)
{
    char *p = g_put(b, eng_overload ? "OVERLOAD " : "AUDIO ");
    g_put(g_int(p, (int32_t)(eng_us_last * 100u / (HALF_FRAMES * 1000000u / FS))), "%");
}

/* ---- sequencers: step durations, as TIME plays them */
static int32_t time_ms(const bdev_t *tm, uint32_t i)    /* (v0.9: RATE x the step's ratio) */
{
    int32_t ms = tm->p[TP_RATE] * (int32_t)time_ratio(tm, i) / 400;
    return ms < 1 ? 1 : ms;
}
static char *ratio_txt(char *b, int32_t r)              /* quarters: 4 -> "X1", 6 -> "X1.5", 1 -> "X0.25" */
{
    b = g_int(g_put(b, "X"), r / 4);
    if (r % 4)
        b = g_put(b, r % 4 == 1 ? ".25" : r % 4 == 2 ? ".5" : ".75");
    return b;
}
static char *time_rate_txt(char *b, const bdev_t *d)    /* RATE in its UNIT: 125.0 MS, 8.00 HZ, 120.0 BPM */
{
    int32_t pr = d->p[TP_RATE] < 1 ? 1 : d->p[TP_RATE];
    if (d->p[2] == 1) {
        int32_t h = (10000000 + pr / 2) / pr;
        b = g_int(b, h / 100);
        *b++ = '.';
        *b++ = (char)('0' + h % 100 / 10);
        *b++ = (char)('0' + h % 10);
        return g_put(b, " HZ");
    }
    if (d->p[2] == 2)
        return g_put(g_fix1(b, (15000000 + pr / 2) / pr), " BPM");
    return g_put(g_fix1(b, (pr + 5) / 10), " MS");
}
static void time_rate_step(bdev_t *d, int32_t c, int fine)   /* RATE moves in the unit shown */
{
    int32_t pr = d->p[TP_RATE] < 1 ? 1 : d->p[TP_RATE], v;
    if (d->p[2] == 2) {                                 /* BPM: 1 a click (fine 0.1) */
        v = (15000000 + pr / 2) / pr + c * (fine ? 1 : 10);
        pr = v > 0 ? (15000000 + v / 2) / v : 400000;
    } else if (d->p[2] == 1) {                          /* HZ: 0.1 a click (fine 0.01) */
        v = (10000000 + pr / 2) / pr + c * (fine ? 1 : 10);
        pr = v > 0 ? (10000000 + v / 2) / v : 400000;
    } else {                                            /* MS: 1 ms a click (fine 0.1), more when long */
        int32_t st = fine ? 10 : pr > 50000 ? 1000 : 100;
        pr += c * st;
    }
    d->p[TP_RATE] = clampi(pr, 1000, 400000);
}
static int time_of(uint32_t di)                         /* the TIME that drives a PULSES / VOLTAGE (its STEP input) */
{
    uint32_t c;
    if (devs[di].type == T_TIME)
        return (int)di;
    for (c = 0; c < ncab; c++)
        if (cabs[c].dd == (int8_t)di && cabs[c].di == 0 && cabs[c].sd >= 0 && devs[(uint8_t)cabs[c].sd].type == T_TIME)
            return cabs[c].sd;
    return -1;
}

static void seq_item(const bdev_t *d, uint32_t k, char *lab, char *val)
{
    int32_t v = d->step[k & 1u][ui.step & 15u];        /* (k 2: TIME's EVEN, no step value) */
    if (d->type == T_TIME) {
        if (k == 2u) {                                  /* EVEN: every step back to x1 */
            uint32_t i, even = 1;
            for (i = 0; i < 16u; i++)
                even &= d->step[1][i] == 4;
            g_put(lab, "EVEN");
            g_put(val, even ? "ALL X1" : "TURN ▸");
        } else {
            g_put(lab, "RATIO");
            ratio_txt(val, (int32_t)time_ratio(d, ui.step));
        }
    } else if (d->type == T_PULSES) {
        g_put(lab, k ? "RATCHET" : "STEP");
        if (k)
            g_int(g_put(val, "X"), v < 1 ? 1 : v);
        else
            g_put(val, v ? "ON" : "OFF");
    } else {
        g_put(lab, "VALUE");
        if (d->p[5]) {                                  /* QUANT on: the semitone it plays */
            int32_t st = vseq_semis(d, v);
            if (st > 0)
                *val++ = '+';
            g_put(g_int(val, st), " ST");
            return;
        }
        if (v > 0)
            *val++ = '+';
        g_int(val, v);
    }
}

static void seq_change(bdev_t *d, uint32_t k, int32_t c)
{
    int16_t *v = &d->step[k & 1u][ui.step & 15u];      /* (k 2: TIME's EVEN) */
    int32_t x = *v, i;
    if (d->type == T_TIME) {
        if (k == 2u) {
            if (c > 0) {
                for (i = 0; i < 16; i++)
                    d->step[1][i] = 4;
                toast("EVERY STEP X1");
            }
            return;
        }
        v = &d->step[1][ui.step];
        x = clampi((int32_t)time_ratio(d, ui.step) + c, 1, 16);
    } else if (d->type == T_PULSES) {
        x = k ? x + c : c > 0;
        if (k)
            x = x < 1 ? 1 : x > 8 ? 8 : x;              /* ratchets: up to 8 */
    } else {
        x += c > 2 || c < -2 ? c * 5 : c;
        x = x < -100 ? -100 : x > 100 ? 100 : x;
    }
    *v = (int16_t)x;
}

static void draw_steps(const bdev_t *d, int32_t x, int32_t y, int32_t w, int32_t h, int sel)
{
    int tm = time_of((uint32_t)(d - devs));
    int32_t len = d->p[0], i, tot = 0, ms[16], cx = x, mid = y + h / 2, vmax = 20;
    for (i = 0; i < len; i++) {
        ms[i] = tm >= 0 ? time_ms(&devs[tm], (uint32_t)(i % devs[tm].p[0])) : 100;
        tot += ms[i];
    }
    if (d->type == T_VOLT) {                            /* the bars scale to the pattern's largest value */
        for (i = 0; i < len; i++)
            if ((d->step[0][i] < 0 ? -d->step[0][i] : d->step[0][i]) > vmax)
                vmax = d->step[0][i] < 0 ? -d->step[0][i] : d->step[0][i];
        g_hline(x, mid, w, C_RULE);
    }
    for (i = 0; i < len; i++) {
        int32_t sw = i == len - 1 ? x + w - cx : ms[i] * w / tot, bx = cx + 1, bw = sw - 2;
        int play = (int32_t)d->at == i && eng_play, s = sel && (int32_t)ui.step == i;
        if (bw < 1)
            bw = 1;
        if (d->type == T_TIME) {
            if (play)
                g_fill(bx, y, bw, h, C_SHADE);
            g_box(bx, y, bw, h, 1, C_CREAM);
        } else if (d->type == T_PULSES) {
            int32_t r = d->step[1][i] < 1 ? 1 : d->step[1][i], k, gw;
            g_box(bx, y, bw, h, 1, d->step[0][i] ? (play ? C_WHITE : C_GREY) : C_RULE);
            if (d->step[0][i])
                for (k = 0; k < r; k++) {
                    gw = (bw - 2) / r * d->p[1] / 100;
                    g_fill(bx + 1 + k * (bw - 2) / r, y + 3, gw < 1 ? 1 : gw, h - 6, play ? C_WHITE : C_CREAM);
                }
        } else {
            int32_t v = d->step[0][i] * (h / 2 - 1) / vmax;
            if (v >= 0)
                g_fill(bx, mid - v, bw, v + 1, play ? C_WHITE : C_SHADE);
            else
                g_fill(bx, mid, bw, -v + 1, play ? C_WHITE : C_SHADE);
            g_box(bx, v >= 0 ? mid - v : mid, bw, (v >= 0 ? v : -v) + 1, 1, C_GREY);
        }
        if (s)
            g_box(bx - 1, y - 2, bw + 2, h + 4, 1, C_SIGNAL);
        cx += sw;
    }
}

static int32_t in_amt_shown(const bdev_t *d, uint32_t in)  /* the first cable's amount, else the input's */
{
    uint32_t ci;
    for (ci = 0; ci < ncab; ci++)
        if (cabs[ci].dd == (int8_t)(d - devs) && cabs[ci].di == (int8_t)in && cabs[ci].sd >= 0)
            return cabs[ci].am;
    return d->amt[in];
}
static void item_text(const bdev_t *d, uint8_t it, char *lab, char *val)
{
    const type_t *t = &TYPES[d->type];
    if (it & IT_S) {
        seq_item(d, it & 0x3Fu, lab, val);
    } else if (it & IT_A) {
        g_put(lab, in_nm(t, it & 0x7Fu));
        fmt_amt(val, in_kd(t, it & 0x7Fu), in_amt_shown(d, it & 0x7Fu));
    } else if (d->type == T_TIME && it == TP_RATE) {
        g_put(lab, "RATE");
        time_rate_txt(val, d);
    } else if (d->type == T_MIX && it < 8u) {            /* a channel is named by what comes into it */
        int8_t src[MAXCAB];
        uint32_t ns = in_sources((uint32_t)(d - devs), it & 3u, src);
        char *q = it >= 4u ? g_put(lab, "PAN ") : lab;
        if (ns)
            g_put(out_short(q, cabs[src[0]].sd, cabs[src[0]].so), ns > 1u ? "+" : "");
        else
            g_int(g_put(q, "CH "), (int32_t)(it & 3u) + 1);
        fmt_val(val, &t->par[it], d->p[it]);
    } else {
        g_put(lab, t->par[it].name);
        fmt_val(val, &t->par[it], d->p[it]);
    }
}

/* the input a knob's value is modulated by: a small green dot beside its name */
static int knob_modded(const bdev_t *d, uint32_t k)
{
    int8_t cc[MAXCAB];
    return in_sources((uint32_t)(d - devs), TYPES[d->type].nin + k, cc) != 0u;
}

/* a knob section: up to four values, 2 x 2, each with a bar for where it sits in its range */
static void draw_par_items(const bdev_t *d, const sect_t *sc, int32_t y)
{
    const type_t *t = &TYPES[d->type];
    uint32_t i;
    for (i = 0; i < sc->n; i++) {
        char l[24], v[24];
        uint8_t it = sc->item[i];
        int32_t cx = 10 + (int32_t)(i & 1u) * 114, cy = y + (int32_t)(i >> 1) * 40;
        item_text(d, it, l, v);
        g_text(&BF_SS8, cx, cy, l, C_CREAM);
        if (!(it & (IT_A | IT_S)) && knob_modded(d, it))
            g_fill(cx + g_text_w(&BF_SS8, l) + 3, cy + 1, 4, 4, C_PHOS);
        g_text(&BF_VT20, cx, cy + 10, v, ui.hot == (int)i ? C_SIGNAL : C_WHITE);
        if (!(it & (IT_A | IT_S)) && t->par[it].fmt != F_ENUM) {
            const par_t *pp = &t->par[it];
            int32_t span = pp->max - pp->min, pos = span ? (d->p[it] - pp->min) * 100 / span : 0;
            g_fill(cx, cy + 31, 100, 2, C_RULE);
            g_fill(cx, cy + 31, pos, 2, ui.hot == (int)i ? C_SIGNAL : C_GREY);
        }
    }
}

/* ENVELOPE's TIME section: the shape it makes */
static void draw_env_shape(const bdev_t *d, int32_t x, int32_t y, int32_t w, int32_t h)
{
    int sr = d->p[5] == 1 || d->p[5] == 3;                /* ADSR, AR: held, then released */
    int32_t a = d->p[0], dc = d->p[5] == 3 ? 0 : d->p[1], r = d->p[3], sus = d->p[5] == 1 ? d->p[2] : d->p[5] == 3 ? 100 : 0;
    int32_t hold = sr ? 300 : 0, tot = a + dc + hold + (sr ? r : 0), x1, x2, x3, x4, ys;
    if (tot < 1)
        tot = 1;
    x1 = x + a * w / tot;
    x2 = x1 + dc * w / tot;
    x3 = x2 + hold * w / tot;
    x4 = sr ? x + w : x2;
    ys = y + h - sus * h / 100;
    g_hline(x, y + h, w, C_RULE);
    g_line(x, y + h, x1, y, C_SIGNAL);
    g_line(x1, y, x2, ys, C_SIGNAL);
    if (sr) {
        g_line(x2, ys, x3, ys, C_SIGNAL);
        g_line(x3, ys, x4, y + h, C_SIGNAL);
    }
}

/* ---- XY SEQ: the grid (location 0 bottom left) */
static void xy_cell(int32_t gx, int32_t gy, int32_t cw, uint32_t loc, int32_t *x, int32_t *y)
{
    *x = gx + (int32_t)(loc & 3u) * cw;
    *y = gy + (int32_t)(3u - (loc >> 2)) * cw;
}
static uint16_t xy_keys_held;                           /* the 16 lowest keys held (main loop) */
static void draw_xy_grid(const bdev_t *d, int32_t gx, int32_t gy, int32_t cw, uint32_t mode)   /* 0 notes, 1 access, */
{                                                                                                /* 2 gates, 3 keys */
    static const char *const KN[16] = {"F", "F#", "G", "G#", "A", "A#", "B", "C", "C#", "D", "D#", "E", "F+", "F#+", "G+",
                                       "G#+"};                   /* the FM-1's 16 lowest keys: F3 .. G#4 */
    uint32_t loc, acc = (uint16_t)d->step[1][0], xg = (uint16_t)d->step[1][1], yg = (uint16_t)d->step[1][2];
    uint32_t touch = d->touch;
    for (loc = 0; loc < 16u; loc++) {
        int32_t x, y, on = (int32_t)(acc >> loc & 1u), cur = d->vis[0] == loc, sel;
        char b[12];
        xy_cell(gx, gy, cw, loc, &x, &y);
        sel = (mode == 1u || mode == 2u) && ui.xyc == loc;
        if (touch)
            on = (int32_t)(touch >> loc & 1u);
        if (cur)
            g_fill(x + 2, y + 2, cw - 4, cw - 4, C_SIGNAL);
        else if (on)
            g_fill(x + 2, y + 2, cw - 4, cw - 4, C_SELBG);
        if (on || cur)
            g_box(x + 1, y + 1, cw - 2, cw - 2, 1, sel ? C_WHITE : cur ? C_SIGNAL : C_GREY);
        else {
            g_dotted_h(x + 2, y + 2, cw - 4, 3, C_MID);
            g_dotted_h(x + 2, y + cw - 3, cw - 4, 3, C_MID);
            g_dotted_v(x + 2, y + 2, cw - 4, 3, C_MID);
            g_dotted_v(x + cw - 3, y + 2, cw - 4, 3, C_MID);
        }
        if (sel)
            g_box(x, y, cw, cw, 1, C_WHITE);
        if (mode == 3u)
            g_text(&BF_SS8, x + 4, y + 4, KN[loc], cur ? C_INK : C_GREY);
        else {
            g_int(b, (int32_t)loc);
            g_text(&BF_SS8, x + 4, y + 4, b, cur ? C_INK : C_MID);
        }
        if (mode == 2u) {                               /* GATES: an X and a Y lamp */
            g_fill(x + cw / 2 - 10, y + cw / 2 - 2, 8, 8, xg >> loc & 1u ? C_SIGNAL : C_RULE);
            g_fill(x + cw / 2 + 2, y + cw / 2 - 2, 8, 8, yg >> loc & 1u ? C_PHOS : C_RULE);
            continue;
        }
        if (mode == 3u && (xy_keys_held >> loc & 1u))
            g_box(x + 3, y + 3, cw - 6, cw - 6, 2, C_PHOS);
        note_name(b, d->step[0][loc] + d->p[XP_TRANS]);
        if (on || cur)
            g_text_c(cw > 60 ? &BF_VT20 : &BF_VT15, x + cw / 2, y + cw / 2 - (cw > 60 ? 4 : 2), b, cur ? C_INK : C_WHITE);
        else
            g_text_c(&BF_SS8, x + cw / 2, y + cw / 2, "—", C_MID);
    }
}

static void draw_xy(const bdev_t *d, uint32_t s)
{
    int32_t gx = 4, gy = BODY_Y + 2, cw = 50;
    char b[32];
    if (s == 0u || s == 1u || s == 2u) {
        draw_xy_grid(d, gx, gy, cw, xy_keys_held && s == 0u ? 3u : s);
        if (s == 0u)                                    /* the row K1..K4 tune */
            g_box(gx - 1, gy + (3 - ui.step) * cw - 1, 4 * cw + 2, cw + 2, 1, C_SIGNAL);
        {   /* the side column */
            int32_t x = 208, y = gy;
            g_text(&BF_SS8, x, y, "LOC", C_GREY);
            g_int(b, d->vis[0]);
            g_text(&BF_VT20, x, y + 9, b, C_SIGNAL);
            g_text(&BF_SS8, x, y + 34, "X", C_GREY);
            g_int(b, d->vis[1]);
            g_text(&BF_VT20, x, y + 43, b, C_WHITE);
            g_text(&BF_SS8, x, y + 66, "Y", C_GREY);
            g_int(b, d->vis[2]);
            g_text(&BF_VT20, x, y + 75, b, C_WHITE);
            g_text(&BF_SS8, x, y + 100, d->p[XP_SNAKE] ? "SNAKE" : XY_MISS[d->p[XP_MISS]], C_GREY);
            if (d->vis[3])
                g_text(&BF_SS8, x, y + 112, "SLEEP", C_SIGNAL);
            if (s == 0u) {
                g_text(&BF_SS8, x, y + 140, xy_keys_held ? "TOUCH" : "KEYS", C_PHOS);
                g_text(&BF_SS8, x, y + 150, xy_keys_held ? "HELD" : "=GRID", C_PHOS);
                if (d->step[1][4])
                    g_text(&BF_SS8, x, y + 164, "LATCH", C_SIGNAL);
            } else {
                g_text(&BF_SS8, x, y + 140, "KEY OR", C_PHOS);
                g_text(&BF_SS8, x, y + 150, "K1 =", C_PHOS);
                g_text(&BF_SS8, x, y + 160, s == 1u ? "ON/OFF" : ui.xyg ? "Y GATE" : "X GATE", C_PHOS);
            }
        }
        return;
    }
    if (s == 3u || s == 4u) {                           /* X FUN / Y FUN: ALGO picks the row, K1 the choice */
        static const char *const ROWS[6] = {"COUNT", "CLOCK × MOD", "GATE × MOD", "GATE × CLK", "MOD IS", "MISSING"};
        uint32_t y0 = s == 4u, r;
        const uint8_t PI[6] = {(uint8_t)(XP_XCNT + y0), (uint8_t)(XP_XCLK + y0), (uint8_t)(XP_XGATE + y0),
                               (uint8_t)(XP_XOPP + y0), (uint8_t)(XP_XFN + y0), XP_MISS};
        g_section(4, BODY_Y, 232, 178, s == 3u ? "X AXIS · ALGO PICKS THE ROW, K1 THE CHOICE" : "Y AXIS · ALGO PICKS THE ROW, K1 THE CHOICE", 1);
        for (r = 0; r < 6u; r++) {
            const par_t *pp = &XY_PAR[PI[r]];
            int32_t y = BODY_Y + 16 + (int32_t)r * 26, c, nc = pp->max + 1, cwid = 150 / nc;
            g_text(&BF_SS8, 9, y + 5, r == 3u ? (s == 3u ? "GATE × Y CLK" : "GATE × X CLK") : ROWS[r], r == ui.row ? C_WHITE : C_GREY);
            for (c = 0; c < nc; c++) {
                int on = d->p[PI[r]] == c;
                int32_t bx = 82 + c * cwid;
                if (on)
                    g_fill(bx, y, cwid - 3, 18, C_SIGNAL);
                else
                    g_box(bx, y, cwid - 3, 18, 1, r == ui.row ? C_GREY : C_RULE);
                g_text_c(&BF_VT15, bx + (cwid - 3) / 2, y + 5, pp->names[c], on ? C_INK : C_CREAM);
            }
            if (r == ui.row)
                g_box(80, y - 2, 154, 22, 1, C_WHITE);
        }
        return;
    }
    g_section(4, BODY_Y, 232, 178, "QUANT", 1);           /* QUANT */
    draw_par_items(d, &XY_SECT[5], BODY_Y + 18);
}

/* ---- MATRIX: the grid (row 1 at the top), the rows' column red, the columns' row red, the 16s green */
static void draw_mtx(const bdev_t *d, uint32_t s)
{
    int32_t gx = 4, gy = BODY_Y + 2, cw = 50, r, c;
    uint32_t h = d->vis[0], v = d->vis[1];
    char b[16];
    if (s != 0u) {
        g_section(4, BODY_Y, 232, 178, "RANGE · WHAT THE VALUES MEAN", 1);
        draw_par_items(d, &MTX_SECT[1], BODY_Y + 18);
        return;
    }
    for (r = 0; r < 4; r++)
        for (c = 0; c < 4; c++) {
            int32_t x = gx + c * cw, y = gy + r * cw, cell = r * 4 + c;
            int red = c == (int32_t)(h & 3u) || r == (int32_t)(v & 3u);
            int grn = cell == (int32_t)h || (c == (int32_t)(v >> 2) && r == (int32_t)(v & 3u));
            uint16_t col = red && grn ? RGB(0xFF, 0xD2, 0x3A) : grn ? C_PHOS : red ? C_SIGNAL : C_RULE;
            int32_t val = d->step[0][cell];
            g_box(x + 1, y + 1, cw - 2, cw - 2, red || grn ? 2 : 1, col);
            if (r == (int32_t)ui.step)
                g_fill(x + 3, y + cw - 6, cw - 6, 2, C_WHITE);
            if (val > 0)
                *g_put(b, "+") = 0, g_int(b + 1, val);
            else
                g_int(b, val);
            g_text_c(&BF_VT20, x + cw / 2, y + cw / 2 - 6, b, C_WHITE);
        }
    {
        int32_t x = 208, y = gy;
        static const char *const L[7] = {"ROWS", "1-4 →", "COLS", "A-D ↓", "2×16", "", "10 OUT"};
        uint32_t i;
        for (i = 0; i < 7u; i++)
            g_text(&BF_SS8, x, y + (int32_t)i * 12, L[i], C_GREY);
        g_text(&BF_SS8, x, y + 100, "■ 4", C_SIGNAL);
        g_text(&BF_SS8, x, y + 112, "■ 16", C_PHOS);
        g_text(&BF_SS8, x, y + 124, "■ BOTH", RGB(0xFF, 0xD2, 0x3A));
        g_text(&BF_SS8, x, y + 150, "ALGO", C_GREY);
        g_text(&BF_SS8, x, y + 160, "= ROW", C_GREY);
    }
}

/* ---- OUT / IN sections: a row per cable */
#define PR_ROW 15
static void draw_ports(const bdev_t *d, uint32_t side)
{
    const type_t *t = &TYPES[d->type];
    prow_t rows[RMAX];
    uint32_t n = port_rows((uint32_t)(d - devs), side, rows), vis = 11, first, i;
    char b[48], r[16], tmp[8];
    int32_t y0 = BODY_Y + 14;
    if (ui.row >= n)
        ui.row = (uint8_t)(n ? n - 1u : 0u);
    first = list_first(ui.row, vis, n);
    g_section(4, BODY_Y, 232, 178, side ? "OUTPUTS → WHERE THEY GO" : "INPUTS ← WHAT COMES IN · AMOUNT", 1);
    for (i = 0; i < vis && first + i < n; i++) {
        uint32_t row = first + i, p = rows[row].port, k = side ? t->out_kind[p] : in_kd(t, p);
        int on = row == ui.row, c = rows[row].cab;
        int32_t y = y0 + (int32_t)i * PR_ROW;
        char *q = b;
        if (on)
            g_fill(6, y - 3, 225, PR_ROW - 1, C_SIGNAL);
        g_put(b, side ? t->out_name[p] : in_nm(t, p));
        fit_text(b, 62);
        g_text(&BF_SS8, 10, y, b, on ? C_INK : c >= 0 ? C_WHITE : C_GREY);
        q = g_put(b, side ? "→ " : "◂ ");
        if (c < 0)
            g_put(q, "—");
        else if (side)
            in_short(q, cabs[c].dd, cabs[c].di);
        else
            out_short(q, cabs[c].sd, cabs[c].so);
        fit_text(b, 92);
        g_text(&BF_SS8, 76, y, b, on ? C_INK : c >= 0 ? C_CREAM : C_MID);
        if (on)
            g_fill(162, y - 2, g_text_w(&BF_SS8, KIND_TXT[k]) + 4, 9, C_INK);
        kind_tag(166 + g_text_w(&BF_SS8, KIND_TXT[k]), y, k);
        if (!side) {
            fmt_amt(r, k, c >= 0 ? cabs[c].am : d->amt[p]);   /* v0.12: each cable its own amount */
            g_text_r(&BF_SS8, 226, y, r, on ? C_INK : c >= 0 ? C_WHITE : C_GREY);
        }
        (void)tmp;
    }
    g_scroll(232, y0 - 2, (int32_t)vis * PR_ROW, first, vis, n);
}

static void draw_dev(void)
{
    const bdev_t *d = &devs[ui.cur];
    const type_t *t = &TYPES[d->type];
    char top[48], rr[12], lab[4][24], val[4][24];
    const char *klab[4] = {lab[0], lab[1], lab[2], lab[3]}, *v[4] = {val[0], val[1], val[2], val[3]}, *tn[12];
    uint8_t kind[12];
    uint32_t ns = dev_nsect(d, kind), s, i, full = 0;
    if (ui.sect >= ns)
        ui.sect = 0;
    s = ui.sect;
    g_put(g_put(dev_name(top, ui.cur), " · "), t->de);
    g_put(g_int(g_put(g_int(rr, (int32_t)s + 1), "/"), (int32_t)ns), "");
    g_topbar(top, rr);
    for (i = 0; i < ns; i++)
        tn[i] = sect_title(d, i, kind[i]);
    draw_tabs(tn, ns, s, "EDIT ▸");
    for (i = 0; i < 4u; i++) {
        g_put(g_int(g_put(lab[i], "K"), (int32_t)i + 1), "");
        g_put(val[i], "—");
    }
    if (kind[s] == SK_OUT || kind[s] == SK_IN) {
        prow_t rows[RMAX];
        uint32_t n = port_rows(ui.cur, kind[s] == SK_OUT, rows);
        draw_ports(d, kind[s] == SK_OUT);
        g_put(lab[0], kind[s] == SK_OUT ? "K1 TARGET" : "K1 SOURCE");
        g_put(lab[1], "K2 AMOUNT");
        g_put(lab[2], "K3 ADD");
        g_put(lab[3], "K4 REMOVE");
        if (ui.row < n) {
            prow_t pr = rows[ui.row];
            int c = pr.cab;
            if (c >= 0) {
                if (kind[s] == SK_OUT)
                    in_short(val[0], cabs[c].dd, cabs[c].di);
                else
                    out_short(val[0], cabs[c].sd, cabs[c].so);
                fmt_amt(val[1], in_kd(&TYPES[devs[(uint8_t)cabs[c].dd].type], (uint32_t)cabs[c].di), cabs[c].am);
                g_put(val[3], ui.rm_arm == 2u ? "SEL=GO" : "TURN ▸");
            } else {
                g_put(val[0], "+ NEW");
                if (kind[s] == SK_IN)
                    fmt_amt(val[1], in_kd(t, pr.port), d->amt[pr.port]);
            }
            g_put(val[2], "+");
        }
        g_strip(klab, v, ui.rm_arm == 2u ? 3 : ui.hot);
        return;
    }
    if (d->type == T_XY) {
        full = s <= 2u;
        draw_xy(d, s);
        if (s == 0u)
            for (i = 0; i < 4u; i++) {
                uint32_t loc = (uint32_t)ui.step * 4u + i;
                g_put(g_int(g_put(lab[i], "K"), (int32_t)i + 1), i == 0 ? " COL 1" : i == 1 ? " COL 2" : i == 2 ? " COL 3" : " COL 4");
                note_name(val[i], d->step[0][loc] + d->p[XP_TRANS]);
            }
        else if (s == 1u || s == 2u) {
            g_put(lab[0], s == 1u ? "K1 ACCESS" : "K1 GATE");
            g_put(val[0], s == 1u ? ((uint16_t)d->step[1][0] >> ui.xyc & 1u ? "ON" : "OFF")
                                  : ((uint16_t)d->step[1][1 + ui.xyg] >> ui.xyc & 1u ? "ON" : "OFF"));
            if (s == 2u) {
                g_put(lab[1], "K2 X / Y");
                g_put(val[1], ui.xyg ? "Y" : "X");
            }
        } else if (s == 3u || s == 4u) {
            static const uint8_t K[4] = {0, XP_XOFS, XP_SNAKE, XP_GLIDE};
            for (i = 1; i < 4u; i++) {
                uint32_t pi = K[i] + (i == 1u && s == 4u ? 1u : 0u);
                g_put(g_put(lab[i], i == 1u ? "K2 " : i == 2u ? "K3 " : "K4 "), XY_PAR[pi].name);
                lab[i][11] = 0;
                fmt_val(val[i], &XY_PAR[pi], d->p[pi]);
            }
            g_put(lab[0], "K1 CHOICE");
            {
                const uint8_t PI[6] = {(uint8_t)(XP_XCNT + (s == 4u)), (uint8_t)(XP_XCLK + (s == 4u)), (uint8_t)(XP_XGATE + (s == 4u)),
                                       (uint8_t)(XP_XOPP + (s == 4u)), (uint8_t)(XP_XFN + (s == 4u)), XP_MISS};
                fmt_val(val[0], &XY_PAR[PI[ui.row < 6u ? ui.row : 0u]], d->p[PI[ui.row < 6u ? ui.row : 0u]]);
            }
        } else {
            for (i = 0; i < XY_SECT[5].n; i++) {
                char l[24];
                item_text(d, XY_SECT[5].item[i], l, val[i]);
                g_put(g_put(g_int(g_put(lab[i], "K"), (int32_t)i + 1), " "), l);
                lab[i][11] = 0;
            }
        }
    } else if (d->type == T_MTX) {
        full = s == 0u;
        draw_mtx(d, s);
        if (s == 0u)
            for (i = 0; i < 4u; i++) {
                int32_t vv = d->step[0][ui.step * 4u + i];
                g_put(g_put(g_int(g_put(lab[i], "K"), (int32_t)i + 1), " "), i == 0 ? "A" : i == 1 ? "B" : i == 2 ? "C" : "D");
                if (vv > 0)
                    *g_put(val[i], "+") = 0, g_int(val[i] + 1, vv);
                else
                    g_int(val[i], vv);
            }
        else
            for (i = 0; i < MTX_SECT[1].n; i++) {
                char l[24];
                item_text(d, MTX_SECT[1].item[i], l, val[i]);
                g_put(g_put(g_int(g_put(lab[i], "K"), (int32_t)i + 1), " "), l);
                lab[i][11] = 0;
            }
    } else {
        sect_t stmp;
        const sect_t *sc = dev_sect(d, s, &stmp);
        int32_t y = BODY_Y;
        g_section(4, y, 232, 178, sc->title, 1);
        if (is_seq(d->type) && s == 0u) {               /* the steps */
            char sb[16];
            g_put(g_int(g_put(sb, "STEP "), ui.step + 1), "");
            g_text_r(&BF_SS8, 230, y + 4, sb, C_CREAM);
            draw_steps(d, 10, y + 18, 220, 70, 1);
            draw_par_items(d, sc, y + 100);
        } else if (d->type == T_IMP && s == 0u) {
            draw_env_shape(d, 14, y + 16, 210, 60);
            draw_par_items(d, sc, y + 92);
        } else if (d->type == T_OUT) {
            int32_t m;
            for (m = 0; m < 2; m++) {
                int32_t lv = eng_meter[m] * 200 / 1000;
                g_text(&BF_SS8, 10, y + 18 + m * 14, m ? "R" : "L", C_GREY);
                g_fill(22, y + 18 + m * 14, 200, 8, C_RULE);
                g_fill(22, y + 18 + m * 14, lv, 8, C_PHOS);
                g_vline(22 + 178, y + 16 + m * 14, 12, C_SIGNAL);
            }
            g_text(&BF_SS8, 10, y + 48, "ALWAYS LIMITED AT -1 DB", C_GREY);
            draw_par_items(d, sc, y + 66);
        } else {
            draw_par_items(d, sc, y + 18);
        }
        for (i = 0; i < 4u && i < sc->n; i++) {
            char l[24];
            item_text(d, sc->item[i], l, val[i]);
            g_put(g_put(g_int(g_put(lab[i], "K"), (int32_t)i + 1), " "), l);
            lab[i][11] = 0;
        }
    }
    if (full && ui.hot < 0)                             /* the sequencers' grids: the whole screen, the strip only */
        return;                                         /* while a knob turns */
    if (full)
        g_fill(0, G_STRIP_Y, GW, GH - G_STRIP_Y, C_INK);
    g_strip(klab, v, ui.hot);
}

/* ---- HOME: three views (HOME again: the next) */
static void home_tile(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t di, int s, int linked)
{
    char b[24];
    int out = di == D_OUT, add = di == 0xFFu;
    g_fill(x, y, w, h, s ? C_SELBG : C_INK);
    g_box(x, y, w, h, 1, s ? C_SIGNAL : out ? C_PHOS : add ? C_MID : linked ? C_CREAM : C_GREY);
    if (add)
        g_put(b, "+ ADD");
    else {
        dev_name(b, di);
        if (g_text_w(&BF_SS8, b) > w - 4)
            dev_short(b, di);
    }
    g_text_c(&BF_SS8, x + w / 2, y + h / 2 - 3, b, s ? C_WHITE : out ? C_PHOS : add ? C_GREY : C_CREAM);
}
static int dev_linked(uint32_t a, uint32_t b)
{
    uint32_t c;
    for (c = 0; c < ncab; c++)
        if ((cabs[c].sd == (int8_t)a && cabs[c].dd == (int8_t)b) || (cabs[c].sd == (int8_t)b && cabs[c].dd == (int8_t)a))
            return 1;
    return 0;
}
static void draw_home(void)
{
    uint8_t vis[MAXDEV + 1];
    uint32_t n = vis_list(vis), tot = n + (dev_count() < MAXUSER ? 1u : 0u), i;
    char b[24], r[24], lab[32];
    const char *klab[4] = {"K1 TIME", "K2 GAIN", "K3 VIEW", "K4 REMOVE"};
    char val[4][16];
    const char *v[4] = {val[0], val[1], val[2], val[3]};
    int sel = ui.hsel < n ? vis[ui.hsel] : -1;
    if (tot > n)
        vis[n] = 0xFF;                                  /* "+ ADD" */
    if (ui.hsel >= tot)
        ui.hsel = (uint8_t)(tot - 1u);
    top_audio(r);
    if (ui.lastslot < 64u)                              /* v0.10: the patch's slot, * while it differs from it */
        g_put(g_put(g_put(lab, "BENCH · "), pat_name[ui.lastslot]), ui.pdirty ? " *" : "");
    else if (ui.lastslot >= 64u && ui.lastslot < 64u + WERK_N)
        g_put(g_put(g_put(lab, "WERK · "), WERK_NAME[ui.lastslot - 64u]), ui.pdirty ? " *" : "");
    else
        g_put(lab, ui.hview == 0 ? "BENCH · HOME" : ui.hview == 1 ? "BENCH · DEVICES" : "BENCH · SCOPE");
    g_topbar(lab, r);
    g_put(g_int(b, (int32_t)ui.zoom * 240 * 1000 / 44118), " MS");
    {
        int8_t src[4];
        char *p = g_put(lab, "SCOPE · ");
        if (in_sources(0, 0, src))
            out_short(p, cabs[src[0]].sd, cabs[src[0]].so);
        else
            g_put(p, "OUTPUT");
    }
    if (ui.hview == 2u) {                               /* the scope alone: L above, R below */
        draw_scope(0, 17, GW, 97, lab, b, ui.scope, C_PHOS);
        draw_scope(0, 114, GW, 97, "R", eng_play ? "PLAYING" : "STOPPED", ui.scope_r, C_CREAM);
    } else {
        int32_t cols = ui.hview ? 4 : 5, tw = ui.hview ? 56 : 44, th = ui.hview ? 23 : 21, sx = ui.hview ? 59 : 47;
        int32_t sy = th + 4, y0 = ui.hview ? 20 : 104, rows = ui.hview ? 7 : 4, first, row = (int32_t)ui.hsel / cols;
        if (!ui.hview) {
            draw_scope(0, 16, GW, 84, lab, b, ui.scope, C_PHOS);
            g_hline(0, 100, GW, C_RULE);
        }
        first = row >= rows ? row - rows + 1 : 0;
        for (i = 0; i < tot; i++) {
            int32_t rw = (int32_t)i / cols - first, cl = (int32_t)i % cols;
            if (rw < 0 || rw >= rows)
                continue;
            home_tile(3 + cl * sx, y0 + rw * sy, tw, th, vis[i], (int)i == ui.hsel,
                      sel >= 0 && vis[i] != 0xFF && dev_linked((uint32_t)sel, vis[i]));
        }
        g_scroll(236, y0, rows * sy - 4, (uint32_t)first, (uint32_t)rows, (tot + (uint32_t)cols - 1u) / (uint32_t)cols);
    }
    g_put(g_int(g_put(val[0], "X"), ui.zoom), "");
    g_put(g_int(g_put(val[1], "X"), ui.sgain), "");
    g_put(g_int(g_put(g_int(val[2], ui.hview + 1), " / "), 3), "");
    g_put(val[3], sel < 2 ? "—" : ui.rm_arm == 1u ? "SEL=GO" : "TURN ▸");
    g_strip(klab, v, ui.rm_arm == 1u ? 3 : ui.hot);
}

/* ---- PATCH (GLO held): the cables, grouped by the family of where they come from, like the buttons */
#define NGROUP 7u
static const char *const GROUP_NAME[NGROUP] = {"ALL", "SOURCES", "MOD", "PROCESS", "LOGIC", "SEQ", "OUT"};
static uint32_t dev_group(uint32_t di)
{
    switch (TYPES[devs[di].type].family) {
    case FAM_SRC: return 1;
    case FAM_MOD: return 2;
    case FAM_PROC: return 3;
    case FAM_LOGIC: return 4;
    case FAM_SEQ: return 5;
    default: return 6;
    }
}
static uint32_t patch_list(int8_t *cc)
{
    uint32_t c, n = 0;
    for (c = 0; c < ncab; c++)
        if (cabs[c].sd >= 0 && cabs[c].dd >= 0 && (!ui.pgroup || dev_group((uint8_t)cabs[c].sd) == ui.pgroup))
            cc[n++] = (int8_t)c;
    return n;
}
#define PT_ROW 14
#define PT_VIS 11u

static void draw_patch(void)                            /* row 0: + NEW CABLE; row r: cable r-1 */
{
    int8_t cc[MAXCAB];
    uint32_t n = patch_list(cc), rows = n + 1u, first, i;
    char r[24], b[48], val[4][16], *q;
    const char *klab[4] = {"K1 SOURCE", "K2 AMOUNT", "K3 TARGET", "K4 REMOVE"};
    const char *v[4] = {val[0], val[1], val[2], val[3]};
    if (ui.row >= rows)
        ui.row = (uint8_t)(rows - 1u);
    first = list_first(ui.row, PT_VIS, rows);
    g_put(g_int(r, (int32_t)ncab), ncab == 1u ? " CABLE" : " CABLES");
    g_topbar("PATCH", r);
    draw_tabs(GROUP_NAME, NGROUP, ui.pgroup, 0);
    for (i = 0; i < PT_VIS && first + i < rows; i++) {
        uint32_t row = first + i;
        int32_t y = BODY_Y + 5 + (int32_t)i * PT_ROW;
        int on = row == ui.row;
        const cab_t *c;
        uint32_t k;
        int odd;
        if (on)
            g_fill(4, y - 3, 228, PT_ROW - 1, C_SIGNAL);
        if (row == 0u) {
            if (!on)
                g_box(4, y - 3, 228, PT_ROW - 1, 1, C_MID);
            g_text(&BF_SS8, 9, y, "+ NEW CABLE · K1: SOURCE, THEN TARGET", on ? C_INK : C_GREY);
            continue;
        }
        c = &cabs[cc[row - 1u]];
        k = in_kd(&TYPES[devs[(uint8_t)c->dd].type], (uint8_t)c->di);
        odd = kind_odd(TYPES[devs[(uint8_t)c->sd].type].out_kind[(uint8_t)c->so], k, devs[(uint8_t)c->dd].type);
        q = out_short(g_put(b, odd ? "~" : ""), c->sd, c->so);
        q = g_put(q, " → ");
        in_short(q, c->dd, c->di);
        fit_text(b, 150);
        g_text(&BF_SS8, 9, y, b, on ? C_INK : odd ? C_GREY : C_CREAM);
        if (on)
            g_fill(160, y - 2, g_text_w(&BF_SS8, KIND_TXT[k]) + 4, 9, C_INK);
        kind_tag(164 + g_text_w(&BF_SS8, KIND_TXT[k]), y, k);
        fmt_amt(r, k, c->am);
        g_text_r(&BF_SS8, 228, y, r, on ? C_INK : C_WHITE);
    }
    g_scroll(232, BODY_Y + 2, (int32_t)PT_VIS * PT_ROW, first, PT_VIS, rows);
    if (ui.row && ui.row <= n) {
        const cab_t *c = &cabs[cc[ui.row - 1u]];
        uint32_t k = in_kd(&TYPES[devs[(uint8_t)c->dd].type], (uint8_t)c->di);
        out_short(val[0], c->sd, c->so);
        fmt_amt(val[1], k, c->am);
        in_short(val[2], c->dd, c->di);
        g_put(val[3], ui.rm_arm == 2u ? "SEL=GO" : "TURN ▸");
    } else {
        g_put(val[0], "NEW +");
        for (i = 1; i < 4u; i++)
            g_put(val[i], "—");
    }
    g_text(&BF_SS8, 6, G_STRIP_Y - 10, "EDIT ▸ NEXT GROUP · GLO ▸ SETTINGS", C_MID);
    g_strip(klab, v, ui.rm_arm == 2u ? 3 : ui.hot);
}

static const char *const AUTOP[3] = {"OFF", "ASK", "AUTO"};
static const char *const GMODES[2] = {"SENSE", "DICE"};
static const char *const CLKIN[4] = {"OFF", "TRS", "USB", "ANY"};
static const char *const SYNCN[5] = {"OFF", "1 PPQN", "2 PPQN", "4 PPQN", "24 PPQN"};
static const char *const HVIEWS[3] = {"SCOPE+DEV", "DEVICES", "SCOPE"};
/* THEME (v0.10): ALGO DARK / LIGHT, K1 the colour to set, K2 K3 K4 its red, green, blue; SEL: this mode's defaults */
static const char *const TH_NAME[4] = {"SELECT", "AUDIO", "MOD", "PULSE"};
static void draw_theme(void)
{
    const char *tabs[4] = {"PANEL", "CLOCK + USB", "THEME", "REC + MIDI"};
    const char *kl[4] = {"K1 COLOUR", "K2 RED", "K3 GREEN", "K4 BLUE"};
    char val[4][8];
    const char *v[4] = {TH_NAME[ui.thk & 3u], val[1], val[2], val[3]};
    uint32_t m = th_mode & 1u, k = ui.thk & 3u, i;
    static const uint16_t BARS[3] = {RGB(0xE0, 0x40, 0x40), RGB(0x40, 0xC0, 0x60), RGB(0x40, 0x70, 0xE0)};
    char hx[8];
    g_topbar("SETTINGS", "THEME");
    draw_tabs(tabs, 4, 2, "EDIT ▸ NEXT GROUP");
    for (i = 0; i < 2u; i++) {                          /* DARK / LIGHT (ALGO) */
        int s = i == m;
        if (s)
            g_fill(4 + (int32_t)i * 117, BODY_Y + 1, 115, 16, C_SIGNAL);
        else
            g_box(4 + (int32_t)i * 117, BODY_Y + 1, 115, 16, 1, C_RULE);
        g_text_c(&BF_VT15, 61 + (int32_t)i * 117, BODY_Y + 2, i ? "LIGHT" : "DARK", s ? C_INK : C_CREAM);
    }
    g_text(&BF_SS8, 6, BODY_Y + 22, "K1 COLOUR TO SET · ALGO: DARK / LIGHT", C_GREY);
    for (i = 0; i < 4u; i++) {                          /* the four colours */
        int32_t x = 4 + (int32_t)i * 58, y = BODY_Y + 32;
        g_box(x, y, 55, 30, 1, i == k ? C_SIGNAL : C_RULE);
        g_fill(x + 3, y + 3, 49, 12, th_col(m, i));
        g_text(&BF_SS8, x + 4, y + 19, TH_NAME[i], i == k ? C_CREAM : C_GREY);
    }
    for (i = 0; i < 3u; i++) {                          /* R G B */
        int32_t y = BODY_Y + 70 + (int32_t)i * 18, w = 170 * th_rgb[m][k][i] / 255;
        static const char *const RN[3] = {"R", "G", "B"};
        g_text(&BF_SS8, 6, y + 3, RN[i], C_CREAM);
        g_fill(18, y, 170, 12, C_RULE);
        g_fill(18, y, w, 12, BARS[i]);
        g_int(val[1 + i], th_rgb[m][k][i]);
        g_text_r(&BF_VT15, 234, y - 1, val[1 + i], C_WHITE);
    }
    hx[0] = '#';
    for (i = 0; i < 3u; i++) {
        static const char H[] = "0123456789ABCDEF";
        hx[1 + i * 2] = H[th_rgb[m][k][i] >> 4];
        hx[2 + i * 2] = H[th_rgb[m][k][i] & 15u];
    }
    hx[7] = 0;
    g_text_r(&BF_SS8, 234, BODY_Y + 125, hx, C_GREY);
    g_box(4, BODY_Y + 136, 232, 34, 1, C_RULE);         /* a preview: a tab, a value, a bar, the three kinds */
    g_fill(8, BODY_Y + 140, 30, 10, C_SIGNAL);
    g_text(&BF_SS8, 11, BODY_Y + 141, "TONE", C_INK);
    g_text(&BF_VT15, 8, BODY_Y + 152, "1.20K", C_WHITE);
    g_fill(50, BODY_Y + 158, 80, 3, C_RULE);
    g_fill(50, BODY_Y + 158, 44, 3, C_SIGNAL);
    kind_tag(232, BODY_Y + 142, K_PULSE);
    kind_tag(192, BODY_Y + 142, K_MOD);
    kind_tag(160, BODY_Y + 142, K_AUDIO);
    g_text_r(&BF_SS8, 232, BODY_Y + 158, "SEL = DEFAULTS", C_GREY);
    g_strip(kl, v, ui.hot);
}
static void theme_knobs(const int32_t *st, int32_t scroll)
{
    uint32_t m = th_mode & 1u, k, i;
    if (scroll) {
        th_mode = scroll > 0 ? 1 : 0;
        theme_apply();
        ui.set_dirty = 1;
    }
    if (st[2])
        ui.thk = (uint8_t)clampi((int32_t)ui.thk + st[2], 0, 3);
    k = ui.thk & 3u;
    for (i = 0; i < 3u; i++)
        if (st[3 + i]) {
            int32_t c = st[3 + i], step = c > 2 || c < -2 ? 16 : 4;
            th_rgb[m][k][i] = (uint8_t)clampi((int32_t)th_rgb[m][k][i] + c * step, 0, 255);
            theme_apply();
            ui.set_dirty = 1;
        }
}
static void theme_defaults(void)
{
    uint32_t m = th_mode & 1u, k, c;
    for (k = 0; k < 4u; k++)
        for (c = 0; c < 3u; c++)
            th_rgb[m][k][c] = TH_DEF[m][k][c];
    theme_apply();
    ui.set_dirty = 1;
    toast("THEME: DEFAULTS");
}

/* ---- REC (v0.11): records into a sequencer (PULSES or VOLTAGE; TIME takes knobs only). Stopped, each key fills the
 * next step (STEP ADVANCE steps on); playing, keys go into the step playing and knob moves on any device are kept
 * for the step playing (locks, bench_engine.c). REC MODE: KEYS, KNOBS or BOTH. Held: the knobs recorded on the
 * device shown are cleared. REC at power-on is still the chip's download mode (the boot ROM's, not BENCH's) */
static uint8_t set_recm = 2, set_recadv = 1;
static const char *const RECM[3] = {"KEYS", "KNOBS", "BOTH"};
static struct { uint8_t dev, par; int32_t v; uint32_t ms; } rec_last[4];   /* knobs turned lately: turning goes on from them */
static char rec_msg[40];
static int rec_target(uint32_t di) { return di >= 2u && di < MAXDEV && devs[di].used && is_seq(devs[di].type); }
static int rec_pick(void)
{
    static const uint8_t PREF[3] = {T_VOLT, T_PULSES, T_TIME};
    uint32_t k, i;
    if (ui.page == PG_DEV && rec_target(ui.cur))
        return ui.cur;
    if (rec_target(ui.rec_seq))
        return ui.rec_seq;
    for (k = 0; k < 3u; k++)
        for (i = 2; i < MAXDEV; i++)
            if (devs[i].used && devs[i].type == PREF[k])
                return (int)i;
    return -1;
}
static void rec_toggle(void)
{
    char b[16];
    int sq;
    uint32_t i;
    if (ui.rec) {
        ui.rec = 0;
        toast("REC OFF");
        return;
    }
    sq = rec_pick();
    if (sq < 0) {
        toast("REC: ADD A PULSES OR VOLTAGE FIRST");
        return;
    }
    ui.rec = 1;
    ui.rec_seq = (uint8_t)sq;
    ui.rec_pos = ui.page == PG_DEV && ui.cur == (uint32_t)sq ? ui.step : 0;
    for (i = 0; i < 4u; i++)
        rec_last[i].ms = 0;
    dev_name(b, (uint32_t)sq);
    g_put(g_put(g_put(g_put(rec_msg, "REC ▸ "), b), " · "), RECM[set_recm % 3u]);
    toast(rec_msg);
}
static void rec_hold(void)                              /* REC held: the knobs recorded on the device shown go */
{
    uint32_t n = ui.cur >= 2u && ui.cur < MAXDEV ? locks_drop(ui.cur) : 0u;
    g_put(g_put(g_int(rec_msg, (int32_t)n), " KNOB STEPS"), " CLEARED");
    toast(n ? rec_msg : "NO RECORDED KNOBS HERE");
}
/* a key while REC is armed: into the sequencer */
static void rec_key(int ev)
{
    bdev_t *d;
    uint32_t at;
    char b[12];
    if (!ui.rec || set_recm == 1u || !rec_target(ui.rec_seq))
        return;
    d = &devs[ui.rec_seq];
    if (d->type == T_TIME) {
        toast("KEYS RECORD INTO PULSES OR VOLTAGE");
        return;
    }
    at = eng_play ? d->at : ui.rec_pos;
    if (at >= (uint32_t)d->p[0])
        at = 0;
    if (d->type == T_VOLT) {
        int32_t semis = ev - 12 + keys_oct * 12 - d->p[3], rng = d->p[4] < 1 ? 1 : d->p[4];
        d->step[0][at] = (int16_t)clampi(round_div(semis * 10000, 60 * rng), -100, 100);
        if (d->p[5] == 0)
            d->p[5] = 1;                                /* QUANT OFF: SEMI, so the steps play the keys' notes */
    } else {
        d->step[0][at] = 1;
    }
    if (!eng_play) {
        ui.rec_pos = (uint8_t)((at + set_recadv) % (uint32_t)d->p[0]);
        if (ui.page == PG_DEV && ui.cur == ui.rec_seq)
            ui.step = ui.rec_pos;
    }
    g_put(g_int(g_put(rec_msg, "REC STEP "), (int32_t)at + 1), "");
    (void)b;
    toast(rec_msg);
}
/* a knob turned while REC records knobs (playing): the step playing keeps the value, the knob itself stays */
static int rec_knobs_live(uint32_t di)
{
    return ui.rec && eng_play && set_recm != 0u && rec_target(ui.rec_seq) && di != ui.rec_seq;
}
static void rec_knob(uint32_t di, uint32_t par, int32_t c)
{
    const bdev_t *d = &devs[di];
    const par_t *pp = &TYPES[d->type].par[par];
    uint32_t i, at = devs[ui.rec_seq].at, slot = 0;
    int32_t from = d->p[par], v;
    for (i = 0; i < 4u; i++)
        if (rec_last[i].ms && rec_last[i].dev == di && rec_last[i].par == par && fm1_ms - rec_last[i].ms < 1500u)
            break;
    if (i < 4u) {
        from = rec_last[i].v;
        slot = i;
    } else {
        uint32_t k;
        for (k = 0; k < nlocks; k++)
            if (locks[k].dev == di && locks[k].par == par && locks[k].seq == ui.rec_seq && locks[k].step == at)
                from = locks[k].val;
        for (k = 1; k < 4u; k++)
            if (rec_last[k].ms < rec_last[slot].ms)
                slot = k;
    }
    v = step_par(pp, from, c);
    if (lock_set(di, par, ui.rec_seq, at, v)) {
        toast("REC: KNOB MEMORY FULL (128)");
        return;
    }
    rec_last[slot].dev = (uint8_t)di;
    rec_last[slot].par = (uint8_t)par;
    rec_last[slot].v = v;
    rec_last[slot].ms = fm1_ms ? fm1_ms : 1u;
    g_put(g_int(g_put(rec_msg, "REC KNOB · STEP "), (int32_t)at + 1), "");
    toast(rec_msg);
}

static void draw_settings(void)                         /* four groups (EDIT): PANEL, CLOCK + USB, THEME, REC */
{
    static const char *const LAB[2][4] = {{"K1 BUTTON LIGHTS", "K2 AUTO-PATCH", "K3 VALUE FONT", "K4 HOME VIEW"},
                                          {"K1 CLOCK IN", "K2 CLOCK OUT (USB)", "K3 SYNC OUT (R)", "K4 USB AUDIO"}};
    static const char *const HINT[2][4] = {{"LABELS LIT, THE ONE HELD DARK", "AFTER ADD: OFF · ASK · AUTO",
                                            "A: VT323 15 · B: VT323 20", "WHAT HOME SHOWS FIRST"},
                                           {"MIDI CLOCK, START, STOP: TRS · USB", "24 PPQN + START / STOP",
                                            "R CARRIES THE PULSE, L THE MIX", "STEREO · 4 OUTS (OUTPUT 3 + 4)"}};
    static const char *const KL[2][4] = {{"K1 LIGHTS", "K2 AUTO", "K3 FONT", "K4 HOME"}, {"K1 CLK IN", "K2 CLK OUT", "K3 SYNC", "K4 USB"}};
    const char *v[2][4] = {{ui.lights ? "ON" : "OFF", AUTOP[ui.autop], ui.font ? "B" : "A", HVIEWS[ui.hview]},
                           {CLKIN[set_clkin & 3u], set_clkout ? "ON" : "OFF", SYNCN[set_sync < 5u ? set_sync : 0u],
                            ui.usbq ? "4 OUTS" : "STEREO"}};
    const char *tabs[4] = {"PANEL", "CLOCK + USB", "THEME", "REC + MIDI"};
    uint32_t i, g = ui.setg;
    if (g == 2u) {
        draw_theme();
        return;
    }
    if (g == 3u) {                                      /* REC (v0.11) + MIDI KEYS (v0.12) */
        static const char *const RL[3] = {"K1 REC MODE", "K2 STEP ADVANCE", "K3 MIDI KEYS CHANNEL"};
        static const char *const RH[3] = {"WHAT REC RECORDS: KEYS · KNOBS · BOTH", "STEPS ON PER KEY, STOPPED",
                                          "A MIDI KEYBOARD PLAYS KEYS ON IT"};
        const char *kl[4] = {"K1 MODE", "K2 STEPS", "K3 MIDI CH", "K4"};
        char adv[4];
        const char *rv[4] = {RECM[set_recm % 3u], adv, MIDI_CHS[set_midich % 17u], ""};
        g_int(adv, set_recadv);
        g_topbar("SETTINGS", "REC + MIDI");
        draw_tabs(tabs, 4, 3, "EDIT ▸ NEXT GROUP");
        for (i = 0; i < 3u; i++) {
            int32_t y = BODY_Y + 2 + (int32_t)i * 34;
            int h = ui.hot == (int)i;
            g_box(4, y, 232, 31, 1, h ? C_SIGNAL : C_RULE);
            g_text(&BF_SS8, 9, y + 5, RL[i], C_CREAM);
            g_text_r(&BF_VT20, 230, y + 2, rv[i], h ? C_SIGNAL : C_WHITE);
            g_text(&BF_SS8, 9, y + 19, RH[i], C_GREY);
        }
        g_text(&BF_SS8, 6, BODY_Y + 112, "REC: ARM / OFF ON A PULSES OR VOLTAGE", C_GREY);
        g_text(&BF_SS8, 6, BODY_Y + 124, "HOLD REC: CLEAR THE KNOBS RECORDED HERE", C_GREY);
        g_text(&BF_SS8, 6, BODY_Y + 136, "MIDI NOTES: USB OR THE TRS JACK", C_GREY);
        g_strip(kl, rv, ui.hot);
        return;
    }
    g_topbar("SETTINGS", "KEPT AFTER POWER-OFF");
    draw_tabs(tabs, 4, g, "EDIT ▸ NEXT GROUP");
    for (i = 0; i < 4u; i++) {
        int32_t y = BODY_Y + 2 + (int32_t)i * 34;
        int h = ui.hot == (int)i;
        g_box(4, y, 232, 31, 1, h ? C_SIGNAL : C_RULE);
        g_text(&BF_SS8, 9, y + 5, LAB[g][i], C_CREAM);
        g_text_r(&BF_VT20, 230, y + 2, v[g][i], h ? C_SIGNAL : C_WHITE);
        g_text(&BF_SS8, 9, y + 19, HINT[g][i], C_GREY);
    }
    g_text(&BF_SS8, 6, G_STRIP_Y - 22, g ? "SYNC OUT: TURN MASTER UP FOR ANALOG GEAR" : "GLO ▸ BACK · HOLD HOME: UNDO A ROLL", C_MID);
    if (g && ui.usbq != usb_quad_now())
        g_text(&BF_SS8, 6, G_STRIP_Y - 11, "USB AUDIO CHANGES AT THE NEXT POWER-ON", C_SIGNAL);
    g_strip(KL[g], v[g], ui.hot);
}

/* ---- SAVE: projects hold patches */
static const char LETTERS[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-";
#define WERK_P 8u                                       /* the 9th project: WERK, the factory patches (read-only) */
static char werk_tmp[NAME_N + 1];
static char *save_name(void)
{
    if (ui.sproj == WERK_P) {                           /* (read-only: a copy the knobs can't change for long) */
        g_put(werk_tmp, ui.ssect ? WERK_NAME[ui.spat] : "WERK");
        return werk_tmp;
    }
    return ui.ssect ? pat_name[ui.sproj * 8u + ui.spat] : proj_name[ui.sproj];
}
static int slot_has(uint32_t proj, uint32_t pat) { return proj == WERK_P || pat_saved(proj * 8u + pat); }
static void draw_save(void)
{
    char r[32], b[24], val[4][16];
    const char *tabs[2] = {"PROJECT", "PATCH"};
    int werk = ui.sproj == WERK_P;
    const char *klab[4] = {ui.ssect ? "K1 PATCH" : "K1 PROJECT", werk ? "K2" : "K2 LETTER #", werk ? "K3" : "K3 LETTER", "K4 LOAD"};
    const char *v[4] = {val[0], val[1], val[2], val[3]};
    uint32_t i;
    g_put(g_int(g_put(g_put(r, werk ? "WERK" : proj_name[ui.sproj]), " · "), ui.spat + 1), "");
    g_topbar("SAVE", r);
    draw_tabs(tabs, 2, ui.ssect, werk ? "SEL = LOAD" : "GLO NAME · FX USB");
    g_section(4, BODY_Y, 84, 166, "PROJECTS", ui.ssect == 0u);
    for (i = 0; i < 9u; i++) {
        int32_t y = BODY_Y + 13 + (int32_t)i * 17;
        int s = i == ui.sproj;
        if (s)
            g_fill(6, y - 2, 80, 16, C_SIGNAL);
        g_text(&BF_VT15, 9, y + 2, i == WERK_P ? "WERK" : proj_name[i][0] ? proj_name[i] : "—", s ? C_INK : i == WERK_P ? C_GREY : C_CREAM);
    }
    g_section(92, BODY_Y, 144, 166, werk ? "WERK · FACTORY" : "PATCHES", ui.ssect == 1u);
    for (i = 0; i < 8u; i++) {
        int32_t x = 96 + (int32_t)(i & 1u) * 70, y = BODY_Y + 14 + (int32_t)(i >> 1) * 37;
        uint32_t pid = ui.sproj * 8u + i;
        int s = i == ui.spat, has = slot_has(ui.sproj, i);
        g_fill(x, y, 66, 34, s ? C_SELBG : C_INK);
        g_box(x, y, 66, 34, 1, s ? C_SIGNAL : has ? C_GREY : C_MID);
        g_int(b, (int32_t)i + 1);
        g_text(&BF_SS8, x + 3, y + 3, b, C_GREY);
        g_put(b, werk ? WERK_NAME[i] : has ? pat_name[pid] : "EMPTY");
        fit_text(b, 62);
        g_text(&BF_VT15, x + 3, y + 15, b, s ? C_WHITE : has ? C_CREAM : C_MID);
    }
    if (werk) {                                         /* what the factory patch is */
        g_text(&BF_SS8, 6, BODY_Y + 168, WERK_INFO[ui.spat], C_CREAM);
    } else {   /* the name being edited, its letter marked */
        const char *nm = save_name();
        int32_t x = 6, y = BODY_Y + 168;
        g_text(&BF_SS8, x, y, ui.ssect ? "PATCH NAME" : "PROJECT NAME", C_GREY);
        for (i = 0; i < NAME_N; i++) {
            char ch[2] = {nm[i] ? nm[i] : ' ', 0};
            int32_t cx = 80 + (int32_t)i * 11;
            if (i == ui.spos)
                g_fill(cx - 1, y - 2, 10, 11, C_SIGNAL);
            g_text(&BF_SS8, cx, y, ch, i == ui.spos ? C_INK : C_WHITE);
            if (!nm[i])
                break;
        }
    }
    g_int(val[0], ui.ssect ? ui.spat + 1 : ui.sproj + 1);
    if (werk) {
        g_put(val[1], "—");
        g_put(val[2], "—");
    } else {
        const char *nm = save_name();
        uint32_t k = 0;
        g_int(val[1], ui.spos + 1);
        while (k < ui.spos && nm[k])
            k++;
        val[2][0] = nm[k] && nm[k] != ' ' ? nm[k] : '_';
        val[2][1] = 0;
    }
    g_put(val[3], !slot_has(ui.sproj, ui.spat) ? "—" : ui.rm_arm == 3u ? "SEL=GO" : "TURN ▸");
    if (!bs_ok && !werk)
        g_text(&BF_SS8, 96, BODY_Y + 158, "NO STORAGE ON THIS CHIP", C_SIGNAL);
    g_strip(klab, v, ui.rm_arm == 3u ? 3 : ui.hot);
}

/* ---- ADD: a family, a device (ARP: FAMILY <-> DEVICE) */
#define NFAM 6u
static const uint8_t FAM_TYPES[NFAM][11] = {{T_GEN, T_NOISE, T_KEYS, T_MIDI, T_GEI},
                                           {T_IMP, T_TIEF, T_PULSE, T_SH, T_FOLL},
                                           {T_FILT, T_AMP, T_XF, T_RING, T_FSH, T_TB, T_GATE, T_ECHO, T_FBANK, T_REV, T_ROT},
                                           {T_LOG, T_CNT, T_CMP, T_QUANT, T_SW},
                                           {T_TIME, T_PULSES, T_VOLT, T_XY, T_MTX},
                                           {T_MIX}};
static const uint8_t FAM_N[NFAM] = {5, 5, 11, 5, 5, 1};
static const char *const FAM_NAME[NFAM] = {"SOURCES", "MODULATORS", "PROCESSORS", "LOGIC", "SEQUENCERS", "OUTPUT"};
static const char *const FAM_DE[NFAM] = {"Quellen", "Steuerung", "Bearbeitung", "Logik", "Folgen", "Ausgang"};

static void draw_add(void)
{
    char b[64], r[24], *p;
    const char *klab[4] = {"K1 FAMILY", "K2 DEVICE", "K3", "K4"}, *tabs[2] = {"FAMILY", "DEVICE"};
    char val[4][16];
    const char *v[4] = {val[0], val[1], val[2], val[3]};
    uint32_t i, tsel = FAM_TYPES[ui.afam][ui.asel], first, nd = FAM_N[ui.afam];
    const type_t *t = &TYPES[tsel];
    g_put(g_put(g_int(r, (int32_t)dev_count()), " / 24"), " USED");
    if (ui.actx < MAXDEV && devs[ui.actx].used)
        dev_name(g_put(b, "ADD · AFTER "), ui.actx);
    else
        g_put(b, "ADD");
    g_topbar(b, r);
    draw_tabs(tabs, 2, ui.asect, "ALGO FAMILY · PRESET DEVICE");
    g_section(4, BODY_Y, 96, 128, "FAMILY", ui.asect == 0u);
    for (i = 0; i < NFAM; i++) {
        int32_t y = BODY_Y + 14 + (int32_t)i * 18;
        int s = i == ui.afam;
        if (s)
            g_fill(6, y - 2, 92, 16, ui.asect == 0u ? C_SIGNAL : C_SHADE);
        g_text(&BF_VT15, 10, y + 3, FAM_NAME[i], s && ui.asect == 0u ? C_INK : s ? C_WHITE : C_CREAM);
    }
    g_section(104, BODY_Y, 132, 128, FAM_NAME[ui.afam], ui.asect == 1u);
    first = list_first(ui.asel, 6, nd);
    for (i = 0; i < 6u && first + i < nd; i++) {
        uint32_t k = first + i, ty = FAM_TYPES[ui.afam][k];
        int32_t y = BODY_Y + 14 + (int32_t)i * 18;
        int s = k == ui.asel;
        if (s)
            g_fill(106, y - 2, 124, 16, ui.asect == 1u ? C_SIGNAL : C_SHADE);
        g_text(&BF_VT15, 110, y + 3, TYPES[ty].name, s && ui.asect == 1u ? C_INK : C_CREAM);
    }
    g_scroll(231, BODY_Y + 12, 108, first, 6, nd);
    g_section(4, BODY_Y + 132, 232, 46, 0, 0);
    p = g_put(b, t->name);
    g_put(g_put(p, " · "), t->de);
    g_text(&BF_SS8, 9, BODY_Y + 137, b, C_GREY);
    p = g_put(b, "IN: ");
    for (i = 0; i < t->nin && i < 4u; i++)
        p = g_put(g_put(p, i ? ", " : ""), t->in_name[i]);
    if (!t->nin)
        p = g_put(p, "—");
    g_put(p, " + KNOBS");
    fit_text(b, 222);
    g_text(&BF_SS8, 9, BODY_Y + 149, b, C_CREAM);
    p = g_put(b, "OUT: ");
    for (i = 0; i < t->nout; i++)
        p = g_put(g_put(p, i ? ", " : ""), t->out_name[i]);
    fit_text(b, 222);
    g_text(&BF_SS8, 9, BODY_Y + 161, b, C_CREAM);
    g_put(val[0], FAM_NAME[ui.afam]);
    val[0][7] = 0;
    g_put(val[1], t->name);
    val[1][8] = 0;
    g_put(val[2], "");
    g_put(val[3], "");
    g_strip(klab, v, ui.hot);
}

/* ---- auto-patch: what a new device would obviously connect to */
#define SUG_MAX 6
#define ALT_MAX 8u
static struct {
    uint8_t on, alt, nalt, dev, n;
    int8_t drop;                                        /* a cable the suggestion replaces (an insert), -1 none */
    int8_t xdrop[4];                                    /* more cables it replaces (a MIXER taking over a merge) */
    cab_t c[SUG_MAX];
} cn;

static int first_kind(const uint8_t *k, uint32_t n, uint32_t kind)
{
    uint32_t i;
    for (i = 0; k && i < n; i++)
        if (k[i] == kind)
            return (int)i;
    return -1;
}
static int find_type(uint32_t type, uint32_t skip)
{
    uint32_t i;
    for (i = 0; i < MAXDEV; i++)
        if (devs[i].used && devs[i].type == type && i != skip)
            return (int)i;
    return -1;
}
static int fed(uint32_t dd, uint32_t di)                 /* the input has a source */
{
    uint32_t c;
    for (c = 0; c < ncab; c++)
        if (cabs[c].dd == (int8_t)dd && cabs[c].di == (int8_t)di && cabs[c].sd >= 0)
            return 1;
    return 0;
}
static int mix_free(int mx)
{
    uint32_t i;
    for (i = 0; mx >= 0 && i < 4u; i++)
        if (!fed((uint32_t)mx, i))
            return (int)i;
    return -1;
}
static uint32_t sug_add(cab_t *o, uint32_t n, int sd, int so, int dd, int di)
{
    if (sd < 0 || dd < 0 || so < 0 || di < 0 || n >= SUG_MAX || cab_exists(sd, so, dd, di, -1))
        return n;
    o[n].sd = (int8_t)sd;
    o[n].so = (int8_t)so;
    o[n].dd = (int8_t)dd;
    o[n].di = (int8_t)di;
    return n + 1u;
}
static int audio_out(uint32_t d)
{
    const type_t *t = &TYPES[devs[d].type];
    if (devs[d].type == T_MIX || devs[d].type == T_SCOPE || devs[d].type == T_OUT)
        return -1;
    return first_kind(t->out_kind, t->nout, K_AUDIO);
}
static int stereo(uint32_t d) { return devs[d].type == T_REV || devs[d].type == T_MIX || devs[d].type == T_ROT; }

static int in_fed(int d, int in)                        /* a cable goes into this input */
{
    uint32_t c;
    for (c = 0; c < ncab; c++)
        if (cabs[c].sd >= 0 && cabs[c].dd == (int8_t)d && cabs[c].di == (int8_t)in)
            return 1;
    return 0;
}
static int8_t sug_xdrop[4];                             /* (suggest: the further cables it replaces) */
static uint32_t suggest_base(uint32_t nd, uint32_t alt, cab_t *o, int8_t *drop);

/* v0.9: the device that was selected when ADD opened (ui.actx) comes first. A MIXER takes over what that device fed
 * (with everything else that fed the same input); a processor goes after it; a modulator into it; a sound into it */
static uint32_t suggest_ctx(uint32_t nd, cab_t *o, int8_t *drop)
{
    uint32_t cx = ui.actx, type = devs[nd].type, n = 0, c, k = 0;
    const type_t *t = &TYPES[type];
    int ain = first_kind(t->in_kind, t->nin, K_AUDIO), aout = audio_out(nd), co, xc = -1;
    if (cx >= MAXDEV || cx < 2u || cx == nd || !devs[cx].used)
        return 0;
    co = devs[cx].type == T_MIX ? 0 : audio_out(cx);
    if (co >= 0)                                        /* where the selected device's sound goes now (any audio out) */
        for (c = 0; c < ncab && xc < 0; c++)
            if (cabs[c].sd == (int8_t)cx && cabs[c].dd > 0 &&
                TYPES[devs[cx].type].out_kind[(uint8_t)cabs[c].so] == K_AUDIO &&
                in_kd(&TYPES[devs[(uint8_t)cabs[c].dd].type], (uint32_t)cabs[c].di) == K_AUDIO) {
                xc = (int)c;
                co = cabs[c].so;
            }
    if (type == T_MIX && co >= 0) {
        if (xc >= 0) {                                  /* everything into that input goes through the mixer */
            int dd = cabs[xc].dd, di = cabs[xc].di;
            for (c = 0; c < ncab && n < 4u; c++)
                if (cabs[c].dd == (int8_t)dd && cabs[c].di == (int8_t)di && cabs[c].sd >= 0) {
                    n = sug_add(o, n, cabs[c].sd, cabs[c].so, (int)nd, (int)n);
                    if (c != (uint32_t)xc && k < 4u)
                        sug_xdrop[k++] = (int8_t)c;
                }
            *drop = (int8_t)xc;
            n = sug_add(o, n, (int)nd, 0, dd, di);
            if (dd == (int)D_OUT && di == 0)
                n = sug_add(o, n, (int)nd, 1, (int)D_OUT, 1);
            return n;
        }
        n = sug_add(o, 0, (int)cx, co, (int)nd, 0);
        n = sug_add(o, n, (int)nd, 0, (int)D_OUT, 0);
        return sug_add(o, n, (int)nd, 1, (int)D_OUT, 1);
    }
    if (ain >= 0 && aout >= 0 && co >= 0) {             /* a processor: after the selected device */
        n = sug_add(o, 0, (int)cx, co, (int)nd, ain);
        if (xc >= 0) {
            n = sug_add(o, n, (int)nd, aout, cabs[xc].dd, cabs[xc].di);
            if (stereo(nd) && cabs[xc].dd == (int8_t)D_OUT && cabs[xc].di == 0)
                n = sug_add(o, n, (int)nd, 1, (int)D_OUT, 1);
            *drop = (int8_t)xc;
        } else {
            n = sug_add(o, n, (int)nd, aout, (int)D_OUT, 0);
            if (stereo(nd))
                n = sug_add(o, n, (int)nd, 1, (int)D_OUT, 1);
        }
        return n;
    }
    if (aout >= 0 && ain < 0) {                         /* a sound: into the selected device's audio input */
        const type_t *ct = &TYPES[devs[cx].type];
        int ci = devs[cx].type == T_MIX ? mix_free((int)cx) : first_kind(ct->in_kind, ct->nin, K_AUDIO);
        return ci >= 0 ? sug_add(o, 0, (int)nd, aout, (int)cx, ci) : 0;
    }
    if (t->nout && aout < 0 && type != T_TIME && !is_seq(type)) {   /* a modulator / pulse maker: into the selected device */
        const type_t *ct = &TYPES[devs[cx].type];
        uint32_t ok = t->out_kind[0], i;
        int ci = first_kind(ct->in_kind, ct->nin, ok == K_PULSE ? K_PULSE : K_MOD);
        if (ci < 0 && ok != K_PULSE)                    /* no MOD input of its own: its first knob that takes one */
            for (i = ct->nin; i < in_total(ct) && ci < 0; i++)
                if (in_shown(ct, i))
                    ci = (int)i;
        return ci >= 0 ? sug_add(o, 0, (int)nd, 0, (int)cx, ci) : 0;
    }
    return 0;
}

/* the alt-th suggestion for new device nd (the selected device's first, when there is one) */
static uint32_t suggest(uint32_t nd, uint32_t alt, cab_t *o, int8_t *drop)
{
    uint32_t k, n;
    for (k = 0; k < 4u; k++)
        sug_xdrop[k] = -1;
    *drop = -1;
    n = suggest_ctx(nd, o, drop);
    if (n) {
        if (alt == 0u)
            return n;
        for (k = 0; k < 4u; k++)
            sug_xdrop[k] = -1;
        return suggest_base(nd, alt - 1u, o, drop);
    }
    return suggest_base(nd, alt, o, drop);
}

/* the alt-th suggestion for new device nd: up to 4 cables, and maybe one cable it replaces. 0 = no such alternative */
static uint32_t suggest_base(uint32_t nd, uint32_t alt, cab_t *o, int8_t *drop)
{
    uint32_t type = devs[nd].type, n = 0, k = 0, i, c;
    const type_t *t = &TYPES[type];
    int ain = first_kind(t->in_kind, t->nin, K_AUDIO), aout = audio_out(nd), mx = find_type(T_MIX, nd);
    *drop = -1;
    if (type == T_PULSES || type == T_VOLT) {           /* follow TIME, then into the obvious device */
        int tm = find_type(T_TIME, nd), tg = type == T_PULSES ? find_type(T_IMP, nd) : find_type(T_GEN, nd);
        if (alt)
            return 0;
        n = sug_add(o, n, tm, 1, (int)nd, 0);
        if (type == T_PULSES)
            n = sug_add(o, n, tm, 2, (int)nd, 1);
        return sug_add(o, n, (int)nd, type == T_PULSES ? 1 : 0, tg, 0);
    }
    if (type == T_XY) {                                 /* two clocks, the pitch, the envelope */
        int tm = find_type(T_TIME, nd), ps = find_type(T_PULSES, nd);
        if (alt)
            return 0;
        n = sug_add(o, n, tm, 0, (int)nd, 0);
        n = sug_add(o, n, ps, 0, (int)nd, 1);
        n = sug_add(o, n, (int)nd, 0, find_type(T_GEN, nd), 0);
        return sug_add(o, n, (int)nd, 2, find_type(T_IMP, nd), 0);
    }
    if (type == T_MTX) {
        int tm = find_type(T_TIME, nd);
        if (alt > 1u)
            return 0;
        n = sug_add(o, n, tm, 0, (int)nd, alt ? 1 : 0);
        return alt ? sug_add(o, n, (int)nd, 4, find_type(T_FILT, nd), 1) : sug_add(o, n, (int)nd, 0, find_type(T_GEN, nd), 0);
    }
    if (type == T_QUANT) {                              /* something to quantize, then the pitch */
        static const uint8_t SRC[4] = {T_VOLT, T_TIEF, T_SH, T_MTX};
        int s = -1;
        for (i = 0; i < 4u && s < 0; i++)
            s = find_type(SRC[i], nd);
        if (alt)
            return 0;
        n = sug_add(o, n, s, 0, (int)nd, 0);
        return sug_add(o, n, (int)nd, 0, find_type(T_GEN, nd), 0);
    }
    if (type == T_TIME) {                               /* v0.10: clock what has no clock (its STEP, PHASE, CLOCK inputs) */
        static const uint8_t TT[5] = {T_PULSES, T_VOLT, T_XY, T_MTX, T_SW};
        static const int8_t TI[5][2] = {{0, 1}, {0, -1}, {0, -1}, {0, -1}, {8, -1}};   /* the inputs clocked */
        static const int8_t TO[5][2] = {{1, 2}, {1, -1}, {0, -1}, {0, -1}, {0, -1}};   /* by STEP, PHASE, PULSE */
        if (alt)
            return 0;
        for (i = 0; i < MAXDEV && n < SUG_MAX; i++) {
            uint32_t j;
            if (!devs[i].used || i == nd)
                continue;
            for (j = 0; j < 5u; j++)
                if (devs[i].type == TT[j] && !in_fed((int)i, (int)TI[j][0])) {
                    n = sug_add(o, n, (int)nd, TO[j][0], (int)i, TI[j][0]);
                    if (TI[j][1] >= 0 && n < SUG_MAX && !in_fed((int)i, (int)TI[j][1]))
                        n = sug_add(o, n, (int)nd, TO[j][1], (int)i, TI[j][1]);
                }
        }
        return n;
    }
    if (type == T_KEYS)
        return 0;
    if (type == T_MIDI) {                               /* v0.12: like a keyboard: an envelope's trigger, an OSC's pitch */
        int e = find_type(T_IMP, nd), g = find_type(T_GEN, nd);
        if (alt)
            return 0;
        if (e >= 0)
            n = sug_add(o, n, (int)nd, 0, e, 0);
        if (g >= 0)
            n = sug_add(o, n, (int)nd, 2, g, 0);
        return n;
    }
    if (type == T_MIX) {                                /* the newest sound into channel 1, the mixer into the OUTPUT */
        for (i = MAXDEV; i-- > 0;)
            if (devs[i].used && i != nd && audio_out(i) >= 0 && k++ == alt) {
                n = sug_add(o, 0, (int)i, audio_out(i), (int)nd, 0);
                n = sug_add(o, n, (int)nd, 0, (int)D_OUT, 0);
                return sug_add(o, n, (int)nd, 1, (int)D_OUT, 1);
            }
        return 0;
    }
    if (ain >= 0 && aout >= 0) {                        /* a processor: into a cable that reaches the OUTPUT ... */
        for (c = 0; c < ncab; c++)
            if (cabs[c].sd >= 0 && cabs[c].dd >= 0 && cabs[c].sd != (int8_t)nd &&
                (cabs[c].dd == (int8_t)D_OUT || (devs[(uint8_t)cabs[c].dd].type == T_MIX && cabs[c].di < 4)) &&
                k++ == alt) {
                n = sug_add(o, 0, cabs[c].sd, cabs[c].so, (int)nd, ain);
                n = sug_add(o, n, (int)nd, aout, cabs[c].dd, cabs[c].di);
                if (stereo(nd) && cabs[c].dd == (int8_t)D_OUT)
                    n = sug_add(o, n, (int)nd, 1, (int)D_OUT, 1);
                *drop = (int8_t)c;
                return n;
            }
        for (i = MAXDEV; i-- > 0;)                      /* ... or after something that makes sound */
            if (devs[i].used && i != nd && audio_out(i) >= 0 && k++ == alt) {
                n = sug_add(o, 0, (int)i, audio_out(i), (int)nd, ain);
                n = sug_add(o, n, (int)nd, aout, (int)D_OUT, 0);
                return stereo(nd) ? sug_add(o, n, (int)nd, 1, (int)D_OUT, 1) : n;
            }
        return 0;
    }
    if (aout >= 0) {                                    /* a sound source: the OUTPUT, or a mixer's free channel */
        if (alt == 0u)
            return sug_add(o, 0, (int)nd, aout, (int)D_OUT, 0);
        return alt == 1u && mix_free(mx) >= 0 ? sug_add(o, 0, (int)nd, aout, mx, mix_free(mx)) : 0;
    }
    if (!t->nout)
        return 0;
    {   /* modulators and pulse makers: their first output into a fitting input elsewhere */
        static const uint8_t MODT[6][2] = {{T_FILT, 1}, {T_AMP, 1}, {T_GEN, 0}, {T_GEN, 1}, {T_FBANK, 3}, {T_REV, 0}};
        static const uint8_t PULT[5][2] = {{T_IMP, 0}, {T_SH, 1}, {T_CNT, 0}, {T_TB, 1}, {T_XY, 1}};
        uint32_t ok = t->out_kind[0], j, np = ok == K_PULSE ? 5u : 6u;
        const uint8_t (*pri)[2] = ok == K_PULSE ? PULT : MODT;
        int tg = -1, ti = -1;
        for (j = 0; j < np && tg < 0; j++)
            for (i = 0; i < MAXDEV && tg < 0; i++)
                if (devs[i].used && i != nd && devs[i].type == pri[j][0] && pri[j][1] < in_total(&TYPES[devs[i].type]) &&
                    !cab_exists((int)nd, 0, (int)i, pri[j][1], -1) && k++ == alt) {
                    tg = (int)i;
                    ti = pri[j][1];
                }
        for (i = 0; i < MAXDEV && tg < 0; i++) {        /* then any other input of that kind */
            int in;
            if (!devs[i].used || i == nd || devs[i].type == T_SCOPE || i == D_OUT)
                continue;
            in = first_kind(TYPES[devs[i].type].in_kind, TYPES[devs[i].type].nin, ok == K_PULSE ? K_PULSE : K_MOD);
            if (in >= 0 && k++ == alt) {
                tg = (int)i;
                ti = in;
            }
        }
        if (tg < 0)
            return 0;
        n = sug_add(o, 0, (int)nd, 0, tg, ti);
        if ((type == T_LOG || type == T_CNT || type == T_SH) && !fed(nd, type == T_SH ? 1u : 0u)) {
            int src = find_type(T_PULSES, nd), so = 0;  /* a clock for it: the sequencer's triggers, else TIME's */
            if (src < 0)
                src = find_type(T_TIME, nd);
            n = sug_add(o, n, src, so, (int)nd, type == T_SH ? 1 : 0);
        }
        if (type == T_CMP && !fed(nd, 0))               /* the computer: something to compute with */
            n = sug_add(o, n, find_type(T_TIEF, nd), 0, (int)nd, 0);
        if (type == T_IMP && !fed(nd, 0)) {             /* the envelope: and what fires it */
            int src = find_type(T_PULSES, nd), so = 1;
            if (src < 0) {
                src = find_type(T_PULSE, nd);
                so = 0;
            }
            if (src < 0) {
                src = find_type(T_KEYS, nd);
                so = 0;
            }
            n = sug_add(o, n, src, so, (int)nd, 0);
        }
        return n;
    }
}

static void cn_load(void)
{
    uint32_t k;
    cn.n = (uint8_t)suggest(cn.dev, cn.alt, cn.c, &cn.drop);
    for (k = 0; k < 4u; k++)
        cn.xdrop[k] = sug_xdrop[k];
}
static void cn_apply(void)
{
    uint32_t i;
    if (cn.drop >= 0)
        cabs[(uint8_t)cn.drop].sd = -1;
    for (i = 0; i < 4u; i++)
        if (cn.xdrop[i] >= 0)
            cabs[(uint8_t)cn.xdrop[i]].sd = -1;
    for (i = 0; i < cn.n; i++)
        if (!cab_exists(cn.c[i].sd, cn.c[i].so, cn.c[i].dd, cn.c[i].di, -1))
            cab_add(cn.c[i].sd, cn.c[i].so, cn.c[i].dd, cn.c[i].di);
    cn.on = 0;
    cab_cleanup();
    route_build();
}
static void cn_start(uint32_t nd)                       /* after ADD: by the AUTO-PATCH setting */
{
    uint32_t a;
    cn.dev = (uint8_t)nd;
    cn.alt = 0;
    for (a = 0; a < ALT_MAX; a++) {                     /* count the alternatives */
        cab_t tmp[SUG_MAX];
        int8_t dr;
        if (!suggest(nd, a, tmp, &dr))
            break;
    }
    cn.nalt = (uint8_t)a;
    if (!cn.nalt || !ui.autop)
        return;
    cn_load();
    if (ui.autop == 2u) {
        cn_apply();
        toast("AUTO-PATCHED");
    } else {
        cn.on = 1;
    }
}

static void draw_connect(void)                          /* every suggestion, in a list; SEL connects the one marked */
{
    char h[40], b[48], *q;
    uint32_t a, i, first = cn.alt > 1u ? cn.alt - 1u : 0u;
    int32_t x = 8, y = 22, w = 224, hh = 186, ry;
    g_fill(x, y, w, hh, C_INK);
    g_box(x, y, w, hh, 1, C_SIGNAL);
    q = g_put(h, "CONNECT? · ");
    g_put(dev_name(q, cn.dev), " ADDED");
    g_text(&BF_SS8, x + 6, y + 6, h, C_SIGNAL);
    g_put(g_int(g_put(g_int(b, cn.alt + 1), " / "), cn.nalt), "");
    g_text_r(&BF_SS8, x + w - 6, y + 6, b, C_GREY);
    ry = y + 18;
    for (a = first; a < cn.nalt && ry < y + hh - 74; a++) {
        cab_t c[SUG_MAX];
        int8_t dr;
        uint32_t m = suggest(cn.dev, a, c, &dr);
        int s = a == cn.alt;
        int32_t bh = 6 + (int32_t)m * 14;
        if (s)
            g_fill(x + 3, ry, w - 6, bh, C_SIGNAL);
        else
            g_box(x + 3, ry, w - 6, bh, 1, C_RULE);
        g_int(b, (int32_t)a + 1);
        g_text(&BF_SS8, x + 6, ry + 4, b, s ? C_INK : C_GREY);
        for (i = 0; i < m; i++) {
            q = out_short(b, c[i].sd, c[i].so);
            q = g_put(q, " → ");
            in_short(q, c[i].dd, c[i].di);
            g_text(&BF_VT15, x + 16, ry + 5 + (int32_t)i * 14, b, s ? C_INK : C_WHITE);
        }
        ry += bh + 3;
    }
    if (a < cn.nalt)
    {
        g_tri(x + w / 2 - 22, y + hh - 37, 0, C_SIGNAL);
        g_text(&BF_SS8, x + w / 2 - 12, y + hh - 38, "MORE", C_SIGNAL);
    }
    if (cn.drop >= 0) {
        q = g_put(b, "INSTEAD OF ");
        q = out_short(q, cabs[(uint8_t)cn.drop].sd, cabs[(uint8_t)cn.drop].so);
        q = g_put(q, " → ");
        in_short(q, cabs[(uint8_t)cn.drop].dd, cabs[(uint8_t)cn.drop].di);
        fit_text(b, w - 12);
        g_text(&BF_SS8, x + 6, y + hh - 24, b, C_GREY);
    }
    g_text(&BF_SS8, x + 6, y + hh - 11, "SEL = CONNECT", C_CREAM);
    g_text_c(&BF_SS8, x + w / 2 + 10, y + hh - 11, "ALGO SCROLLS", C_GREY);
    g_text_r(&BF_SS8, x + w - 6, y + hh - 11, "HOME = SKIP", C_GREY);
}

/* ---- the picker */
static int pk_taken(uint32_t e)                         /* the same cable already exists: not selectable */
{
    const cab_t *c = &cabs[pk.cab];
    if (pk.ed[e] < 0)
        return 0;
    if (pk.kind == 1u)
        return cab_exists(c->sd, c->so, pk.ed[e], pk.ei[e], pk.cab);
    return cab_exists(pk.ed[e], pk.ei[e], c->dd, c->di, pk.cab);
}
static int pk_ok(uint32_t e) { return e < pk.n && pk.ei[e] >= 0 && !pk_taken(e); }

static void pk_open(int c, uint32_t kind, uint32_t knob, int isnew)
{
    uint32_t i, j, n = 0, cur = 0;
    int od = kind == 1u ? cabs[c].dd : cabs[c].sd, oi = kind == 1u ? cabs[c].di : cabs[c].so;
    uint8_t order[MAXDEV + 1];
    uint32_t no = vis_list(order), oi2;
    pk.ed[n] = -1;
    pk.ei[n++] = 0;                                     /* NONE: take the cable away */
    if (kind == 1u) {                                   /* (targets: the SCOPE too, first) */
        pk.ed[n] = 0;
        pk.ei[n++] = -1;
        if (od == 0)
            cur = n;
        pk.ed[n] = 0;
        pk.ei[n++] = 0;
    }
    for (oi2 = 0; oi2 < no && n < PK_MAX - 1u; oi2++) { /* in HOME's order */
        uint32_t np;
        const type_t *t;
        i = order[oi2];
        if (!devs[i].used)
            continue;
        t = &TYPES[devs[i].type];
        np = kind == 1u ? in_total(t) : t->nout;
        if (!np)
            continue;
        pk.ed[n] = (int8_t)i;
        pk.ei[n++] = -1;                                /* the device's heading */
        for (j = 0; j < np && n < PK_MAX; j++) {
            if (kind == 1u && !in_shown(t, j))
                continue;
            if ((int)i == od && (int)j == oi)
                cur = n;
            pk.ed[n] = (int8_t)i;
            pk.ei[n++] = (int8_t)j;
        }
    }
    pk.n = (uint16_t)n;
    pk.on = 1;
    pk.kind = (uint8_t)kind;
    pk.knob = (uint8_t)knob;
    pk.cab = (int8_t)c;
    pk.newcab = (uint8_t)isnew;
    pk.od = (int8_t)od;
    pk.oi = (int8_t)oi;
    if (!cur)                                           /* a new cable: the first free entry */
        for (cur = 1; cur < n && !pk_ok(cur); cur++)
            ;
    pk.cur = (uint16_t)(cur < n ? cur : 0);
    pk.ms = fm1_ms;
}

static void pk_move(int32_t clicks)
{
    int32_t c = pk.cur, dir = clicks > 0 ? 1 : -1, k = clicks > 0 ? clicks : -clicks;
    while (k--) {
        int32_t t = c + dir;
        while (t > 0 && t < (int32_t)pk.n && !pk_ok((uint32_t)t))
            t += dir;
        if (t == 0 || (t > 0 && t < (int32_t)pk.n))
            c = t;
    }
    pk.cur = (uint16_t)c;
    pk.ms = fm1_ms;
}

static void pk_close(int take)
{
    cab_t *c = &cabs[pk.cab];
    if (take && pk.chain && pk.kind == 2u && pk.ed[pk.cur] >= 0) {   /* source picked: now the target */
        c->sd = pk.ed[pk.cur];
        c->so = pk.ei[pk.cur];
        pk.chain = 0;
        pk_open(pk.cab, 1, pk.knob, 1);
        return;
    }
    pk.chain = 0;
    if (take) {
        if (pk.kind == 1u) {
            c->dd = pk.ed[pk.cur];
            c->di = pk.ed[pk.cur] < 0 ? 0 : pk.ei[pk.cur];
            if (c->dd >= 0)
                c->am = (int8_t)devs[(uint8_t)c->dd].amt[(uint8_t)c->di];   /* a new input: its amount */
        } else {
            c->sd = pk.ed[pk.cur];
            c->so = pk.ed[pk.cur] < 0 ? 0 : pk.ei[pk.cur];
        }
    } else if (pk.newcab) {
        c->sd = -1;                                     /* the cable the picker made: gone again */
    }
    pk.on = 0;
    cab_cleanup();
    route_build();
}

static void draw_picker(void)
{
    const cab_t *c = &cabs[pk.cab];
    char h[40], cnt[16], b[40], *p;
    uint32_t i, sel_i = 0, sel_n = 0, first, rows = 10;
    int32_t x = 14, y = 22, w = 212, rh = 15;
    for (i = 0; i < pk.n; i++)
        if (pk_ok(i)) {
            sel_n++;
            if (i <= pk.cur)
                sel_i = sel_n;
        }
    if (pk.kind == 1u) {
        p = g_put(h, SHORT_OUT[devs[c->sd].type][c->so][0] ? SHORT_OUT[devs[c->sd].type][c->so] : "OUT");
        g_put(p, " → TARGET");
    } else if (c->dd < 0) {
        g_put(h, "NEW CABLE · SOURCE");
    } else {
        p = g_put(h, "SOURCE → ");
        g_put(p, in_nm(&TYPES[devs[c->dd].type], (uint8_t)c->di));
    }
    if (pk.cur == 0u)
        g_put(cnt, "NONE");
    else
        g_put(g_int(g_put(g_int(cnt, (int32_t)sel_i), " OF "), (int32_t)sel_n), "");
    first = pk.cur > 4u ? pk.cur - 4u : 0u;
    if (first + rows > pk.n)
        first = pk.n > rows ? pk.n - rows : 0u;
    g_fill(x, y, w, 186, C_INK);
    g_box(x, y, w, 186, 1, C_SIGNAL);
    g_text(&BF_SS8, x + 6, y + 6, h, C_SIGNAL);
    g_text_r(&BF_SS8, x + w - 6, y + 6, cnt, C_GREY);
    g_hline(x + 1, y + 16, w - 2, C_RULE);
    for (i = 0; i < rows && first + i < pk.n; i++) {
        uint32_t e = first + i;
        int32_t ry = y + 19 + (int32_t)i * rh;
        int cur = e == pk.cur, now = pk.ed[e] == pk.od && pk.ei[e] == pk.oi && pk.ed[e] >= 0;
        if (cur)
            g_fill(x + 2, ry, w - 8, rh - 1, C_SIGNAL);
        if (pk.ed[e] < 0) {
            g_text(&BF_VT15, x + 16, ry + 4, "— NONE (REMOVE)", cur ? C_INK : C_GREY);
        } else if (pk.ei[e] < 0) {
            p = dev_name(b, (uint32_t)pk.ed[e]);
            g_put(g_put(p, " · "), TYPES[devs[pk.ed[e]].type].de);
            g_text(&BF_SS8, x + 6, ry + 5, b, C_GREY);
        } else {
            const type_t *t = &TYPES[devs[pk.ed[e]].type];
            int taken = pk_taken(e);
            uint32_t ek = pk.kind == 1u ? in_kd(t, (uint32_t)pk.ei[e]) : t->out_kind[pk.ei[e]];
            int odd = pk.kind == 1u ? kind_odd(TYPES[devs[c->sd].type].out_kind[c->so], ek, devs[pk.ed[e]].type)
                                    : c->dd < 0 ? 0 : kind_odd(ek, in_kd(&TYPES[devs[c->dd].type], (uint8_t)c->di), devs[c->dd].type);
            const char *name = pk.kind == 1u ? in_nm(t, (uint32_t)pk.ei[e]) : t->out_name[pk.ei[e]];
            const char *tag = now ? "● NOW" : taken ? "LINKED" : KIND_TXT[ek];
            char nm[32];
            g_put(g_put(g_put(nm, odd ? "~ " : ""), pk.kind == 1u && (uint32_t)pk.ei[e] >= t->nin ? "KNOB " : ""), name);
            g_text(&BF_VT15, x + 16, ry + 4, nm, cur ? C_INK : taken ? C_MID : odd ? C_GREY : C_CREAM);
            g_text_r(&BF_SS8, x + w - 10, ry + 5, tag, cur ? C_INK : now ? C_SIGNAL : odd ? C_MID : kind_col(ek));
        }
    }
    g_scroll(x + w - 5, y + 19, (int32_t)rows * rh, first, rows, pk.n);
    g_hline(x + 1, y + 170, w - 2, C_RULE);
    g_text(&BF_SS8, x + 6, y + 176, "SEL = TAKE", C_CREAM);
    g_text_r(&BF_SS8, x + w - 6, y + 176, "~ = UNUSUAL · HOME = KEEP", C_GREY);
}

static uint8_t ovl_seen;                                /* v0.12.1: OVERLOAD seen (ui_tick); its box from ovl_ms */
static uint32_t ovl_ms;

/* ---- the randomize card */
static void draw_card(void)
{
    int32_t x = 6, y = 118, w = 228, h = 90, i;
    char t[40], val[4][16];
    const char *klab[4] = {"K1 MODE", "K2 DEPTH", ui.card_dev == 0xFFu ? "K3 ADD DEV" : "K3 CABLES", "K4 UNDO"};
    const char *v[4] = {val[0], val[1], val[2], val[3]};
    g_fill(x, y, w, h, C_INK);
    g_box(x, y, w, h, 1, C_SIGNAL);
    if (ui.card_dev == 0xFFu)
        g_put(g_put(t, GMODES[ui.gmode]), " · THE WHOLE PATCH");
    else
        dev_name(g_put(g_put(t, GMODES[ui.gmode]), " · "), ui.card_dev);
    g_text(&BF_SS8, x + 6, y + 6, t, C_SIGNAL);
    g_text_r(&BF_SS8, x + w - 6, y + 6, undo_len ? "1 UNDO" : "", C_GREY);
    for (i = 0; i < 3; i++)
        g_text(&BF_VT15, x + 6, y + 20 + i * 15, ui.card_l[i], C_WHITE);
    g_text(&BF_SS8, x + 6, y + h - 11, "GLO = ROLL AGAIN", C_CREAM);
    g_text_r(&BF_SS8, x + w - 6, y + h - 11, "HOLD HOME = UNDO", C_GREY);
    g_put(val[0], GMODES[ui.gmode]);
    g_put(g_int(val[1], ui.gdepth), "%");
    g_put(val[2], ui.card_dev == 0xFFu ? (ui.gcab ? "YES" : "NO") : (ui.gcab ? "ROLL" : "KEEP"));
    g_put(val[3], undo_len ? "TURN ▸" : "—");
    g_fill(0, G_STRIP_Y, GW, GH - G_STRIP_Y, C_INK);
    g_strip(klab, v, ui.hot);
}

#include "bench_manual.c"

/* ---- the GLO pop-up: a new patch of a kind (HOME), or this device (a device's page). SEL rolls, GLO closes */
static void draw_glo(void)
{
    int32_t x = 6, y = 20, w = 228, h = 190, i;
    char t[40], val[4][16];
    const char *klab[4], *v[4] = {val[0], val[1], val[2], val[3]};
    g_fill(x, y, w, h, C_INK);
    g_box(x, y, w, h, 1, C_SIGNAL);
    for (i = 0; i < 4; i++)
        val[i][0] = 0;
    if (ui.glop == 2u) {
        dev_name(g_put(t, "GLO · "), ui.cur);
        g_text(&BF_SS8, x + 6, y + 6, t, C_SIGNAL);
        g_text(&BF_SS8, x + 6, y + 20, "K1 ROLL IT", C_GREY);
        for (i = 0; i < 2; i++) {
            int s = (int)ui.gmode == i;
            int32_t ry = y + 32 + i * 18;
            if (s)
                g_fill(x + 4, ry - 2, w - 8, 17, C_SIGNAL);
            g_text(&BF_VT15, x + 9, ry + 2, GMODES[i], s ? C_INK : C_CREAM);
            g_text_r(&BF_SS8, x + w - 8, ry + 3, i ? "ANYTHING, ODD CABLES TOO" : "MUSICAL RANGES", s ? C_INK : C_GREY);
        }
        g_put(g_int(g_put(t, "K2 DEPTH "), ui.gdepth), "%");
        g_text(&BF_SS8, x + 6, y + 74, t, C_CREAM);
        g_text(&BF_SS8, x + 6, y + 86, ui.gcab ? "K3 CABLES: ROLL ITS MODULATION" : "K3 CABLES: KEEP", C_CREAM);
        klab[0] = "K1 MODE"; klab[1] = "K2 DEPTH"; klab[2] = "K3 CABLES"; klab[3] = "K4";
        g_put(val[0], GMODES[ui.gmode]);
        g_put(g_int(val[1], ui.gdepth), "%");
        g_put(val[2], ui.gcab ? "ROLL" : "KEEP");
        g_put(val[3], "—");
    } else {
        g_text(&BF_SS8, x + 6, y + 6, "GLO · NEW PATCH", C_SIGNAL);
        g_text(&BF_SS8, x + 6, y + 19, "K1 TYPE", C_GREY);
        for (i = 0; i < (int32_t)GT_N; i++) {
            int s = (int)ui.gtype == i;
            int32_t ry = y + 30 + i * 17;
            if (s)
                g_fill(x + 4, ry - 2, w - 8, 16, C_SIGNAL);
            g_text(&BF_VT15, x + 9, ry + 2, GT_NAME[i], s ? C_INK : C_CREAM);
            g_text_r(&BF_SS8, x + w - 8, ry + 3, GT_INFO[i], s ? C_INK : C_GREY);
        }
        g_text(&BF_SS8, x + 6, y + 102, "K2 PLAY IT WITH", C_GREY);
        for (i = 0; i < (int32_t)GP_N; i++) {
            int s = (int)ui.gplay == i, off = ui.gtype >= GT_CHAOS;
            int32_t bx = x + 4 + i * 74;
            if (s && !off)
                g_fill(bx, y + 113, 70, 18, C_SIGNAL);
            else
                g_box(bx, y + 113, 70, 18, 1, C_RULE);
            g_text_c(&BF_VT15, bx + 35, y + 117, GP_NAME[i], off ? C_MID : s ? C_INK : C_CREAM);
        }
        klab[0] = "K1 TYPE"; klab[1] = "K2 PLAY"; klab[2] = "K3"; klab[3] = "K4";
        g_put(val[0], ui.gtype == GT_COMPLEX ? "CMPLX" : GT_NAME[ui.gtype]);
        g_put(val[1], ui.gtype >= GT_CHAOS ? "—" : GP_NAME[ui.gplay]);
        g_put(val[2], "—");
        g_put(val[3], "—");
    }
    g_text_r(&BF_SS8, x + w - 6, y + 6, undo_len ? "1 UNDO: HOLD HOME" : "", C_GREY);
    if (ui.grolled) {
        g_text(&BF_VT15, x + 6, y + 137, ui.card_l[0], C_WHITE);
        g_text(&BF_VT15, x + 6, y + 152, ui.card_l[1], C_WHITE);
    }
    g_text(&BF_SS8, x + 6, y + h - 11, ui.grolled ? "SEL = AGAIN" : "SEL = ROLL", C_CREAM);
    g_text_r(&BF_SS8, x + w - 6, y + h - 11, "GLO = CLOSE", C_GREY);
    g_fill(0, G_STRIP_Y, GW, GH - G_STRIP_Y, C_INK);
    g_strip(klab, v, ui.hot);
}

static void ui_draw(void)
{
    g_clear(C_INK);
    if (ui.page == PG_HOME)
        draw_home();
    else if (ui.page == PG_DEV)
        draw_dev();
    else if (ui.page == PG_PATCH)
        draw_patch();
    else if (ui.page == PG_SET)
        draw_settings();
    else if (ui.page == PG_MAN)
        draw_manual();
    else if (ui.page == PG_SAVE)
        draw_save();
    else
        draw_add();
    if (ui.rec) {                                       /* v0.11: REC armed (blinks while it records, playing) */
        int on = !eng_play || (fm1_ms / 400u) & 1u;
        g_fill(GW - 44, 1, 43, G_BAR_H - 2, on ? C_INK : C_SIGNAL);
        g_text(&BF_SS8, GW - 40, 5, "■ REC", on ? C_SIGNAL : C_INK);
    }
    if (pk.on)
        draw_picker();
    if (cn.on)
        draw_connect();
    if (ui.glop)
        draw_glo();
    else if (ui.card)
        draw_card();
    if (ui.rx)
        draw_rx();
    if (eng_overload && ovl_ms && fm1_ms - ovl_ms < 5000u) {   /* v0.12.1: the sound muted: why, and the way out */
        int32_t x = 6, y = 118, w = 228, h = 66;
        g_fill(x, y, w, h, C_INK);
        g_box(x, y, w, h, 1, C_SIGNAL);
        g_text(&BF_SS8, x + 6, y + 6, "OVERLOAD · THE SOUND IS OFF", C_SIGNAL);
        g_text(&BF_VT15, x + 6, y + 20, "THE PATCH IS TOO HEAVY.", C_WHITE);
        g_text(&BF_VT15, x + 6, y + 35, "REMOVE A DEVICE, OR LOAD", C_WHITE);
        g_text(&BF_VT15, x + 6, y + 50, "ANOTHER PATCH.", C_WHITE);
    }
    if (ui.toast && fm1_ms - ui.toast_ms < 1800u) {
        int32_t w = g_text_w(&BF_SS8, ui.toast) + 12;
        g_fill(GW / 2 - w / 2, G_STRIP_Y - 15, w, 13, C_SIGNAL);
        g_text_c(&BF_SS8, GW / 2, G_STRIP_Y - 11, ui.toast, C_INK);
    }
}

/* ================================================================== the randomizer (GLO) */
/* SENSE: values in ranges that work, cables only where the auto-patch would put them. DICE: anything, odd cables too.
 * Both keep the patch audible (never_silent) and everything goes through the OUTPUT's limiter. One undo: HOLD HOME */
static uint32_t rz = 0x1234567u;
static uint32_t rr(uint32_t n)
{
    rz ^= rz << 13;
    rz ^= rz >> 17;
    rz ^= rz << 5;
    return n ? rz % n : 0u;
}
static int32_t rrange(int32_t lo, int32_t hi) { return hi <= lo ? lo : lo + (int32_t)rr((uint32_t)(hi - lo + 1)); }
static int32_t rlog(int32_t lo, int32_t hi)             /* log-uniform: times, frequencies */
{
    int32_t v = lo < 1 ? 1 : lo, steps = 0, k;
    while (v < hi && steps < 200) {
        v = v + (v >> 3) + 1;
        steps++;
    }
    v = lo < 1 ? 1 : lo;
    for (k = rrange(0, steps); k > 0; k--)
        v = v + (v >> 3) + 1;
    return v > hi ? hi : v;
}
static int name_is(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return !*a && !*b;
}

static int32_t roll_value(const bdev_t *d, uint32_t k, int dice)
{
    const par_t *pp = &TYPES[d->type].par[k];
    int32_t lo = pp->min, hi = pp->max, v = d->p[k];
    if (d->type == T_TIME && k == TP_RATE)              /* SENSE: 80 .. 160 BPM in 16ths; DICE: 15 ms .. 1 s */
        return dice ? rlog(1500, 50000) : rrange(9375, 18750);
    if (dice) {
        if (pp->fmt == F_HZ || pp->fmt == F_MS)
            return rlog(lo, hi);
        if (pp->fmt == F_DB && name_is(pp->name, "LEVEL"))
            return rrange(-24, hi > 0 ? 0 : hi);        /* (a level never off: the patch stays audible) */
        return rrange(lo, hi);
    }
    if (d->type == T_FBANK)                             /* SENSE: the bank open enough to hear */
        return k < 8u ? rrange(30, 100) : k == 8u ? rrange(10, 60) : rrange(-6, 6);
    if (name_is(pp->name, "SUSTAIN"))
        return rrange(30, 100);
    if (name_is(pp->name, "MIX") && pp->fmt == F_PCT)
        return rrange(10, 60);
    if (d->type == T_AMP && k == 1u)
        return 0;                                       /* (AMP's curve: LIN) */
    if (d->type == T_FILT && k == 1u)
        return rrange(5, 60);                           /* (FILTER's resonance: up to 6) */
    switch (pp->fmt) {                                  /* SENSE */
    case F_HZ:                                          /* (tenths of Hz) musical ranges, not a random walk */
        if (d->type == T_GEN)
            return rlog(550, 8800);                     /* 55 .. 880 Hz */
        if (d->type == T_FILT)
            return rlog(2500, 40000);                   /* 250 Hz .. 4 kHz */
        if (d->type == T_TIEF)
            return rlog(2, 80);                         /* 0.2 .. 8 Hz */
        if (d->type == T_PULSE)
            return rlog(5, 80);
        if (d->type == T_GEI)
            return rlog(10, 400);
        return rlog(clampi(v / 2, lo, hi), clampi(v * 2, lo, hi));
    case F_MS:
        return rlog(clampi(5, lo, hi), clampi(1500, lo, hi));
    case F_DB:
        return rrange(clampi(-9, lo, hi), clampi(0, lo, hi));
    case F_PCT:
        if (name_is(pp->name, "LEVEL") || name_is(pp->name, "GAIN"))
            return rrange(clampi(50, lo, hi), clampi(100, lo, hi));
        if (name_is(pp->name, "FEEDBACK"))
            return rrange(10, 85);
        return rrange(lo, hi > 100 ? 100 : hi);
    case F_INT:
        if (name_is(pp->name, "LENGTH"))
            return rrange(clampi(4, lo, hi), hi);
        return rrange(lo, hi);
    case F_ST:
        return rrange(clampi(-12, lo, hi), clampi(12, lo, hi));
    case F_CENT:
        return rrange(-30, 30);
    case F_SHZ:
        return rrange(clampi(-200, lo, hi), clampi(200, lo, hi));
    default:
        return rrange(lo, hi);
    }
}

static void roll_steps(bdev_t *d, int dice)
{
    uint32_t i;
    for (i = 0; i < 16u; i++) {
        if (d->type == T_PULSES) {
            d->step[0][i] = (int16_t)(rr(100) < (dice ? 50u : 60u));
            d->step[1][i] = (int16_t)(dice ? rrange(1, 8) : rr(100) < 80u ? 1 : rrange(2, 3));
        } else if (d->type == T_VOLT) {
            d->step[0][i] = (int16_t)(dice ? rrange(-100, 100) : rrange(-40, 40));
        } else if (d->type == T_TIME) {                 /* ratios: SENSE mostly even, a few halves and doubles */
            static const int16_t R[8] = {4, 4, 4, 4, 4, 2, 8, 6};
            d->step[1][i] = dice ? (int16_t)rrange(1, 8) : R[rr(8)];
        } else if (d->type == T_XY) {
            if (dice) {
                d->step[0][i] = (int16_t)rrange(-24, 36);
            } else {                                    /* notes of its scale, an octave either way */
                int32_t st = rrange(-12, 12);
                d->step[0][i] = (int16_t)snap_root(st, QSCALE_MASK[d->p[XP_SCALE]]);
            }
        } else if (d->type == T_MTX) {
            d->step[0][i] = (int16_t)(dice ? rrange(-100, 100) : rrange(-50, 50));
        }
    }
    if (d->type == T_XY) {
        uint32_t acc = 0, xg = 0, yg = 0;
        for (i = 0; i < 16u; i++) {
            acc |= (uint32_t)(rr(100) < (dice ? 60u : 85u)) << i;
            xg |= (uint32_t)(rr(100) < 70u) << i;
            yg |= (uint32_t)(rr(100) < 30u) << i;
        }
        d->step[1][0] = (int16_t)(acc ? acc : 1u);
        d->step[1][1] = (int16_t)xg;
        d->step[1][2] = (int16_t)yg;
    }
}

/* the outputs a device could modulate with: MOD outputs of modulators, sequencers, logic */
static uint32_t mod_sources(int8_t *sd, int8_t *so, uint32_t max, uint32_t skip)
{
    uint32_t i, k, n = 0;
    for (i = 2; i < MAXDEV && n < max; i++) {
        const type_t *t;
        uint32_t f;
        if (!devs[i].used || i == skip)
            continue;
        t = &TYPES[devs[i].type];
        f = t->family;
        if (f != FAM_MOD && f != FAM_SEQ && f != FAM_LOGIC)
            continue;
        for (k = 0; k < t->nout && n < max; k++)
            if (t->out_kind[k] == K_MOD) {
                sd[n] = (int8_t)i;
                so[n++] = (int8_t)k;
            }
    }
    return n;
}

/* new modulation into a device's knobs: SENSE one or two modulators into its knob inputs; DICE also rewires its own
 * inputs from anything at all (the OUTPUT's feed and the SCOPE are left alone) */
static uint32_t roll_cables(uint32_t di, int dice)
{
    const type_t *t = &TYPES[devs[di].type];
    int8_t sd[64], so[64];
    uint32_t ns = mod_sources(sd, so, 64, di), c, k, made = 0, want;
    for (c = 0; c < ncab; c++)                          /* its knobs' cables go */
        if (cabs[c].dd == (int8_t)di && (uint32_t)cabs[c].di >= t->nin)
            cabs[c].sd = -1;
    cab_cleanup();
    want = dice ? (uint32_t)rrange(1, 3) : (uint32_t)rrange(1, 2);
    for (k = 0; k < want && ns && t->npar; k++) {
        uint32_t pi = t->nin + rr(t->npar), s = rr(ns), tries = 8;
        while (!in_shown(t, pi) && tries--)
            pi = t->nin + rr(t->npar);
        if (!in_shown(t, pi) || cab_exists(sd[s], so[s], (int)di, (int)pi, -1))
            continue;
        if (cab_add(sd[s], so[s], (int)di, (int)pi) >= 0) {
            in_amt_set(di, pi, (rr(2) ? 1 : -1) * rrange(15, dice ? 100 : 50));
            made++;
        }
    }
    if (dice && di != D_OUT)
        for (k = 0; k < t->nin; k++) {                  /* its own inputs: maybe something else */
            uint32_t s, j, n = 0;
            int8_t ad[128], ao[128];
            if (rr(100) >= 30u)
                continue;
            for (j = 2; j < MAXDEV && n < 128u; j++)
                if (devs[j].used && j != di)
                    for (s = 0; s < TYPES[devs[j].type].nout && n < 128u; s++) {
                        ad[n] = (int8_t)j;
                        ao[n++] = (int8_t)s;
                    }
            if (!n)
                break;
            s = rr(n);
            for (j = 0; j < ncab; j++)
                if (cabs[j].dd == (int8_t)di && cabs[j].di == (int8_t)k)
                    cabs[j].sd = -1;
            cab_cleanup();
            if (cab_add(ad[s], ao[s], (int)di, (int)k) >= 0)
                made++;
        }
    return made;
}

static uint32_t roll_device(uint32_t di, int dice, uint32_t depth, int cables)
{
    bdev_t *d = &devs[di];
    const type_t *t = &TYPES[d->type];
    uint32_t k, n = 0;
    if (d->type == T_MIDI)
        return 0;                                       /* (v0.12: MIDI's channel and controllers are yours) */
    for (k = 0; k < t->npar; k++) {
        const par_t *pp = &t->par[k];
        int32_t nv;
        if (d->type == T_OUT && k != 1u)
            continue;                                   /* (the OUTPUT: only its width) */
        if ((d->type == T_TIME && k != 0u && k != 1u && k != TP_RATE) || (d->type == T_XY && (k == XP_QUANT || k == XP_SCALE) && !dice))
            continue;
        if (rr(100) >= depth)
            continue;
        nv = roll_value(d, k, dice);
        if (pp->fmt != F_ENUM && depth < 100u && pp->fmt != F_HZ && pp->fmt != F_MS)
            nv = d->p[k] + (nv - d->p[k]) * (int32_t)depth / 100;
        if (nv != d->p[k])
            n++;
        d->p[k] = nv < pp->min ? pp->min : nv > pp->max ? pp->max : nv;
    }
    if (has_steps(d->type) && rr(100) < depth)
        roll_steps(d, dice);
    if (cables && di != D_OUT && d->type != T_SCOPE)
        roll_cables(di, dice);
    return n;
}

/* never silent: something reaches the OUTPUT, the OUTPUT is up, an AMP with nothing opening it is open */
static void never_silent(void)
{
    uint32_t i, c, fedout = 0;
    for (c = 0; c < ncab; c++)
        if (cabs[c].dd == (int8_t)D_OUT && cabs[c].sd >= 0)
            fedout = 1;
    if (!fedout) {
        uint8_t v[MAXDEV + 1];
        uint32_t n = vis_list(v);
        for (i = n; i-- > 0;)
            if (v[i] != D_OUT && audio_out(v[i]) >= 0) {
                cab_add(v[i], audio_out(v[i]), (int)D_OUT, 0);
                break;
            }
    }
    if (devs[D_OUT].p[0] < -12)
        devs[D_OUT].p[0] = -12;
    for (i = 2; i < MAXDEV; i++)
        if (devs[i].used && devs[i].type == T_AMP && devs[i].p[0] < 30 && !fed(i, 1))
            devs[i].p[0] = 80;
}

#include "bench_gen.c"

static void card_text(uint32_t line, const char *a, int32_t num, const char *b)
{
    char *p = g_put(ui.card_l[line], a);
    if (num >= 0)
        p = g_int(p, num);
    g_put(p, b);
}

static void glo_roll(int again)                         /* again: the automatic re-roll (keeps the undo) */
{
    int dev = ui.glop == 2u || (ui.glop == 0u && ui.page == PG_DEV);
    int dice = dev ? ui.gmode == 1u : 1, gcab = dev ? ui.gcab : 1;   /* (the whole patch: CHAOS = DICE, ADD DEV) */
    uint32_t changed = 0, i, added = 0, cab0 = ncab;
    rz ^= fm1_ms * 2654435761u + eng_halves;
    if (!rz)
        rz = 1;
    if (!again)
        undo_len = patch_pack(undo_buf, PB_MAX);        /* one undo: the patch before the first roll */
    ui.qmax = 0;
    ui.rerolls = again ? ui.rerolls : 0;
    for (i = 0; i < 3u; i++)
        ui.card_l[i][0] = 0;
    if (dev) {
        ui.card_dev = ui.cur;
        changed = roll_device(ui.cur, dice, ui.gdepth, gcab || dice);
        card_text(0, "", (int32_t)changed, changed == 1u ? " KNOB CHANGED" : " KNOBS CHANGED");
        card_text(1, has_steps(devs[ui.cur].type) ? "STEPS ROLLED TOO" : "", -1, "");
        card_text(2, gcab || dice ? "ITS MODULATION ROLLED" : "KEPT: CABLES", -1, "");
    } else {
        ui.card_dev = 0xFF;
        ui.actx = 0xFF;
        if (dice && gcab) {                             /* DICE + ADD DEV: one or two new devices */
            static const uint8_t POOL[12] = {T_GEN, T_NOISE, T_GEI, T_TIEF, T_SH, T_RING, T_FSH, T_FILT, T_TB, T_FBANK,
                                             T_CNT, T_QUANT};
            uint32_t want = (uint32_t)rrange(1, 2), k;
            for (k = 0; k < want && dev_count() < MAXUSER; k++) {
                int nd = dev_add(POOL[rr(12)]);
                cab_t tmp[SUG_MAX];
                int8_t dr;
                uint32_t m, j;
                if (nd < 0)
                    break;
                added++;
                m = suggest((uint32_t)nd, 0, tmp, &dr);
                if (dr >= 0)
                    cabs[(uint8_t)dr].sd = -1;
                for (j = 0; j < m; j++)
                    cab_add(tmp[j].sd, tmp[j].so, tmp[j].dd, tmp[j].di);
                cab_cleanup();
            }
        }
        for (i = 2; i < MAXDEV; i++)
            if (devs[i].used)
                changed += roll_device(i, dice, ui.gdepth, dice ? rr(100) < 35u : rr(100) < 20u);
        roll_device(D_OUT, dice, ui.gdepth, 0);
        card_text(0, "", (int32_t)changed, " KNOBS CHANGED");
        if (added)
            card_text(1, "ADDED ", (int32_t)added, added == 1u ? " DEVICE" : " DEVICES");
        else
            card_text(1, "STEPS AND GRIDS ROLLED", -1, "");
        g_put(g_int(g_put(ui.card_l[2], "CABLES NOW "), (int32_t)ncab), cab0 != ncab ? " (CHANGED)" : "");
    }
    never_silent();
    cab_cleanup();
    route_build();
    ui.card = !ui.glop;
    ui.card_ms = fm1_ms;
    ui.qwatch = 1;
    ui.qwatch_ms = fm1_ms;
    ui.lastgen = 0xFF;
}

/* ---- v0.12 CHAOS, controlled: a fresh COMPLEX (or VOICE) patch; its modulation, logic and sequencers rolled wild
 * (DICE), its sounds rolled sensibly (SENSE); one or two devices more, never a second noise; the OUTPUT left alone
 * (stereo, -6 dB). Then the audio ISR listens to it (aud_isr, 0.44 s, silent) and it is kept only if both sides are
 * heard and it isn't mostly noise; its OUTPUT LEVEL then set to a normal loudness. Up to 6 tries. */
static uint8_t chaos_heavy;                              /* v0.12.1: the last try needed too much time */
static void chaos_make(void)
{
    static const uint8_t POOL[9] = {T_TIEF, T_SH, T_RING, T_FSH, T_TB, T_FBANK, T_CNT, T_QUANT, T_ECHO};
    uint8_t play = eng_play;
    uint32_t want, k, i, nz = 0;
    rz ^= fm1_ms * 2654435761u + eng_halves + ui.chaos;
    if (!rz)
        rz = 1;
    gen_patch(rr(3) && !chaos_heavy ? GT_COMPLEX : GT_VOICE, GP_BOTH);
    eng_play = play;
    want = chaos_heavy ? 0u : (uint32_t)rrange(1, 2);     /* (v0.12.1: the last one too heavy: a lighter one) */
    for (k = 0; k < want && dev_count() < MAXUSER; k++) {
        int nd = dev_add(POOL[rr(9)]);
        cab_t tmp[SUG_MAX];
        int8_t dr;
        uint32_t m, j;
        if (nd < 0)
            break;
        m = suggest((uint32_t)nd, 0, tmp, &dr);
        if (dr >= 0)
            cabs[(uint8_t)dr].sd = -1;
        for (j = 0; j < m; j++)
            cab_add(tmp[j].sd, tmp[j].so, tmp[j].dd, tmp[j].di);
        cab_cleanup();
    }
    for (i = 2; i < MAXDEV; i++) {
        uint32_t fam;
        if (!devs[i].used || i == D_OUT)
            continue;
        fam = TYPES[devs[i].type].family;
        if (fam == FAM_MOD || fam == FAM_LOGIC || fam == FAM_SEQ)
            roll_device(i, 1, ui.gdepth, rr(100) < 40u);    /* the modulation: wild */
        else
            roll_device(i, 0, ui.gdepth, rr(100) < 20u);    /* the sounds: sensible */
    }
    for (i = 2; i < MAXDEV; i++)                         /* one noise at most, and not loud */
        if (devs[i].used && (devs[i].type == T_NOISE || devs[i].type == T_GEI)) {
            if (nz++) {
                dev_remove(i);
                continue;
            }
            if (devs[i].type == T_NOISE && devs[i].p[1] > -18)
                devs[i].p[1] = -18;
        }
    devs[D_OUT].p[0] = -6;                               /* the OUTPUT: stereo, as a new patch has it */
    if (devs[D_OUT].p[1] < 60)
        devs[D_OUT].p[1] = 60;
    if (!fed(D_OUT, 1))
        devs[D_OUT].p[3] = 1;                            /* (L to both sides when R has nothing) */
    never_silent();
    cab_cleanup();
    route_build();
    ui.card_l[0][0] = ui.card_l[1][0] = ui.card_l[2][0] = 0;
    g_put(g_int(g_put(ui.card_l[0], "CHAOS · LISTENING · "), ui.chaos), "");
    ui.card = !ui.glop;
    ui.card_ms = fm1_ms;
    aud_start();
}
static int chaos_check(void)                             /* 1: keep it (its level set), 0: try again */
{
    int32_t mx = aud_rl > aud_rr ? aud_rl : aud_rr, mn = aud_rl > aud_rr ? aud_rr : aud_rl, lv = devs[D_OUT].p[0], t;
    chaos_heavy = aud_us_max > (HALF_FRAMES * 1000000u / FS) * 70u / 100u;
    if (chaos_heavy)
        return 0;                                        /* v0.12.1: too heavy (over 70 % of the time a block has) */
    if (mx < 40 || mn * 6 < mx || aud_zc > 260)
        return 0;                                        /* silent, one side only, or mostly noise */
    for (t = mx; t * 1122 / 1000 <= 1000 && lv < 0; t = t * 1122 / 1000)
        lv++;                                            /* quiet: up 1 dB at a time towards RMS 0.1 */
    for (; t > 1600 && lv > -30; t = t * 1000 / 1122)
        lv--;                                            /* loud: down */
    devs[D_OUT].p[0] = lv;
    return 1;
}
static void chaos_tick(void)                             /* ui_tick: a listen finished */
{
    if (!ui.chaos || !aud_done)
        return;
    aud_done = 0;
    if (chaos_check() || ui.chaos >= 6u) {
        uint8_t plain = chaos_heavy;
        if (chaos_heavy) {                               /* v0.12.1: still too heavy after 6: a plain VOICE instead */
            uint8_t play = eng_play;
            gen_patch(GT_VOICE, GP_BOTH);
            eng_play = play;
            route_build();
            chaos_heavy = 0;
        }
        ui.chaos = 0;
        slot_mark(0xFF);
        ui.lastgen = GT_CHAOS;
        ui.card_l[0][0] = ui.card_l[1][0] = ui.card_l[2][0] = 0;
        g_put(g_int(g_put(g_put(ui.card_l[0], GT_NAME[GT_CHAOS]), " · "), (int32_t)dev_count()), " DEVICES");
        card_text(1, "THE KEYS, OR PLAY", -1, "");
        if (plain)
            card_text(2, "TOO HEAVY: A PLAIN VOICE", -1, "");
        else
            g_put(g_int(g_put(ui.card_l[2], "LEVEL SET · "), devs[D_OUT].p[0]), " DB");
        ui.card = !ui.glop;
        ui.card_ms = fm1_ms;
        ui.qwatch = 0;
        return;
    }
    ui.chaos++;
    chaos_make();
}

/* the GLO pop-up's roll (SEL): this device (SENSE / DICE), or a whole new patch of the kind picked. The first roll in a
 * pop-up keeps the undo (HOLD HOME): the patch from before it */
static void popup_roll(int again)
{
    uint32_t i;
    if (!again && !ui.grolled)
        undo_len = patch_pack(undo_buf, PB_MAX);
    if (!again)
        ui.rerolls = 0;                                 /* (a roll by hand: the quiet watch may roll it again) */
    if (ui.glop == 2u) {
        glo_roll(1);
    } else if (ui.gtype == GT_CHAOS) {                  /* v0.12 CHAOS: controlled, and listened to first (chaos_try) */
        ui.cur = 2;
        ui.hsel = 0;
        if (ui.page == PG_DEV)
            ui.page = PG_HOME;
        ui.chaos = 1;
        chaos_heavy = 0;
        chaos_make();
    } else {
        uint8_t play = eng_play;
        for (i = 0; i < 3u; i++)
            ui.card_l[i][0] = 0;
        gen_patch(ui.gtype, ui.gplay);
        eng_play = play;                                /* (a new patch doesn't stop or start the music) */
        slot_mark(0xFF);                                /* (a new patch: no slot yet) */
        ui.lastgen = ui.gtype;
        if (ui.gtype == GT_INIT) {
            card_text(0, "EMPTY: ONLY THE OUTPUT", -1, "");
            card_text(1, "ARP ADDS A DEVICE", -1, "");
        } else {
            g_put(g_int(g_put(g_put(ui.card_l[0], GT_NAME[ui.gtype]), " · "), (int32_t)dev_count()), " DEVICES");
            card_text(1, ui.gplay == GP_KEYS ? "PLAY THE KEYS" : ui.gplay == GP_SEQ ? "PLAY: PRESS PLAY" : "THE KEYS, OR PLAY", -1, "");
        }
        ui.qwatch = ui.gtype != GT_INIT && ui.gplay != GP_KEYS;
        ui.qwatch_ms = fm1_ms;
        ui.qmax = 0;
        ui.cur = 2;
        ui.hsel = 0;
        if (ui.page == PG_DEV)
            ui.page = PG_HOME;
    }
    ui.grolled++;
    ui.card = 0;
}

static void undo_roll(void)
{
    if (!undo_len) {
        toast("NOTHING TO UNDO");
        return;
    }
    {
        uint8_t play = eng_play;
        patch_unpack(undo_buf, undo_len);
        eng_play = play;                                /* (an undo doesn't stop the music) */
    }
    undo_len = 0;
    ui.card = 0;
    ui.grolled = 0;
    if (!devs[ui.cur].used)
        ui.page = PG_HOME;
    toast("UNDONE");
}

/* ================================================================== save / load */
static void settings_save(void)
{
    uint8_t s[45] = {'S', 'C', ui.lights, ui.autop, ui.font, ui.gmode, ui.gdepth, ui.gcab, ui.sproj, ui.hview,
                     ui.gtype, ui.gplay, set_clkin, set_clkout, set_sync, ui.usbq, th_mode, (uint8_t)(keys_oct + 3)};
    uint32_t m, k, c;
    for (m = 0; m < 2u; m++)                            /* (v0.10: the theme, both modes' colours) */
        for (k = 0; k < 4u; k++)
            for (c = 0; c < 3u; c++)
                s[18u + m * 12u + k * 3u + c] = th_rgb[m][k][c];
    s[42] = set_recm;                                   /* (v0.11: REC) */
    s[43] = set_recadv;
    s[44] = set_midich;                                 /* (v0.12: MIDI KEYS) */
    if (bs_write(BS_SETTINGS, s, sizeof s) == 0)
        ui.set_dirty = 0;
}
static void settings_load(void)
{
    uint32_t len;
    if (bs_read(BS_SETTINGS, pb_buf, &len) || pb_buf[0] != 'S' || !((pb_buf[1] == '8' && len == 12u) ||
                                                                    (pb_buf[1] == '9' && len == 16u) ||
                                                                    (pb_buf[1] == 'A' && len == 42u) ||
                                                                    (pb_buf[1] == 'B' && len == 44u) ||
                                                                    (pb_buf[1] == 'C' && len == 45u)))
        return;
    ui.lights = pb_buf[2] ? 1 : 0;
    ui.autop = pb_buf[3] < 3u ? pb_buf[3] : 1;
    ui.font = pb_buf[4] ? 1 : 0;
    ui.gmode = pb_buf[5] ? 1 : 0;
    ui.gdepth = (uint8_t)clampi(pb_buf[6], 10, 100);
    ui.gcab = pb_buf[7] ? 1 : 0;
    ui.sproj = pb_buf[8] < 9u ? pb_buf[8] : 0;
    ui.hview = pb_buf[9] < 3u ? pb_buf[9] : 0;
    if (pb_buf[1] == 'C')
        set_midich = pb_buf[44] <= 16u ? pb_buf[44] : 0;
    if (pb_buf[1] == 'B' || pb_buf[1] == 'C') {
        set_recm = pb_buf[42] < 3u ? pb_buf[42] : 2;
        set_recadv = pb_buf[43] >= 1u && pb_buf[43] <= 4u ? pb_buf[43] : 1;
    }
    if (pb_buf[1] == 'A' || pb_buf[1] == 'B' || pb_buf[1] == 'C') {
        uint32_t m, k, c;
        th_mode = pb_buf[16] & 1u;
        keys_oct = pb_buf[17] <= 6u ? (int32_t)pb_buf[17] - 3 : 0;
        for (m = 0; m < 2u; m++)
            for (k = 0; k < 4u; k++)
                for (c = 0; c < 3u; c++)
                    th_rgb[m][k][c] = pb_buf[18u + m * 12u + k * 3u + c];
        theme_apply();
    }
    if (pb_buf[1] == '9' || pb_buf[1] == 'A' || pb_buf[1] == 'B' || pb_buf[1] == 'C') {
        ui.gtype = pb_buf[10] < GT_N ? pb_buf[10] : 0;
        ui.gplay = pb_buf[11] < GP_N ? pb_buf[11] : 1;
        set_clkin = pb_buf[12] < 4u ? pb_buf[12] : 3;
        set_clkout = pb_buf[13] ? 1 : 0;
        set_sync = pb_buf[14] < 5u ? pb_buf[14] : 0;
        ui.usbq = pb_buf[15] ? 1 : 0;
    }
    g_valfont = ui.font ? &BF_VT20 : &BF_VT15;
}

/* v0.10: BENCH comes back as it was left. Every 2 s the patch is packed and its CRC taken: changed, and the same for
 * the last 2 s, and stopped (PLAY off: writing the flash stalls the audio for a moment), it is kept in its own record
 * (BS_LAST), at most every 10 s. The saved slots are never touched. pdirty: the patch differs from the slot it came from */
static uint16_t auto_crc, auto_prev;
static uint32_t auto_ms, auto_tick;
static void slot_mark(uint32_t slot)                    /* the patch now is that slot's (0xFF: no slot) */
{
    uint32_t len = patch_pack(pb_buf, PB_MAX);
    ui.chaos = 0;                                       /* (v0.12: another patch came: CHAOS stops trying) */
    ui.lastslot = (uint8_t)slot;
    ui.slot_crc = slot == 0xFFu ? 0u : bs_crc(pb_buf, len);
    ui.pdirty = 0;
}
static void auto_tick_run(void)
{
    uint32_t len;
    uint16_t c;
    if (fm1_ms - auto_tick < 2000u || !bs_ok)
        return;
    auto_tick = fm1_ms;
    len = patch_pack(pb_buf, PB_MAX - 2u);              /* (room for the 2 bytes in front) */
    if (!len)
        return;
    c = bs_crc(pb_buf, len);
    ui.pdirty = ui.lastslot != 0xFFu && c != ui.slot_crc;
    if (c != auto_crc && c == auto_prev && !eng_play && !eng_overload && !ui.chaos && (!auto_ms || fm1_ms - auto_ms >= 10000u)) {
        uint32_t k;
        uint8_t run = eng_run;
        for (k = len; k > 0u; k--)                      /* 'L', the slot, then the patch */
            pb_buf[k + 1u] = pb_buf[k - 1u];
        pb_buf[0] = 'L';
        pb_buf[1] = ui.lastslot;
        eng_run = 0;
        if (bs_write(BS_LAST, pb_buf, len + 2u) == 0) {
            auto_crc = c;
            auto_ms = fm1_ms ? fm1_ms : 1u;
        }
        eng_run = run;
        if (ui.set_dirty)
            settings_save();
    }
    auto_prev = c;
}
static void resume_load(void)                           /* power-on: the patch as it was left (else the starter) */
{
    uint32_t len, slen;
    if (bs_read(BS_LAST, pb_buf, &len) || len < 6u || pb_buf[0] != 'L')
        return;
    ui.lastslot = pb_buf[1];
    if (patch_unpack(pb_buf + 2, len - 2u)) {
        patch_default();
        ui.lastslot = 0xFF;
        return;
    }
    auto_crc = auto_prev = bs_crc(pb_buf + 2, len - 2u);
    eng_play = 0;                                       /* (PLAY starts it) */
    ui.slot_crc = 0;
    if (ui.lastslot < 64u && bs_read(ui.lastslot, pb_buf, &slen) == 0)
        ui.slot_crc = bs_crc(pb_buf, slen);
    else if (ui.lastslot >= 64u + WERK_N)
        ui.lastslot = 0xFF;
}

static uint8_t names_dirty;
static void save_patch(void)
{
    uint32_t id = ui.sproj * 8u + ui.spat, len;
    uint8_t run = eng_run;
    if (ui.sproj == WERK_P) {
        toast("WERK IS READ-ONLY");
        return;
    }
    if (!bs_ok) {
        toast("NO STORAGE ON THIS CHIP");
        return;
    }
    if (pat_saved(id) && !ui.sover) {
        ui.sover = 1;
        toast("SEL AGAIN = REPLACE");
        return;
    }
    ui.sover = 0;
    len = patch_pack(pb_buf, PB_MAX);
    if (!len) {
        toast("PATCH TOO BIG TO SAVE");
        return;
    }
    eng_run = 0;                                        /* (a quiet moment while the flash is written) */
    if (bs_write(id, pb_buf, len)) {
        eng_run = run;
        toast("SAVE FAILED");
        return;
    }
    if (names_dirty && names_save() == 0)
        names_dirty = 0;
    if (ui.set_dirty)
        settings_save();
    eng_run = run;
    slot_mark(id);
    toast("SAVED");
}
static void load_patch(void)
{
    uint32_t id = ui.sproj * 8u + ui.spat, len;
    if (ui.sproj == WERK_P) {                           /* a factory patch: built, not read */
        werk_build(ui.spat);
        undo_len = 0;
        ui.cur = 2;
        ui.hsel = 0;
        slot_mark(64u + ui.spat);
        toast("WERK LOADED · SAVE IT IN A PROJECT");
        return;
    }
    if (bs_read(id, pb_buf, &len) || patch_unpack(pb_buf, len)) {
        toast("COULD NOT LOAD");
        return;
    }
    undo_len = 0;
    ui.cur = 2;
    ui.hsel = 0;
    slot_mark(id);
    toast("LOADED · PLAY STARTS IT");
}

/* GLO on SAVE: a name with a German twist, two short words (GLAS FUNKE, KALT ROHR) */
#include "bench_sysex.c"

static void name_roll(void)
{
    static const char *const A[20] = {"KALT", "WARM", "GLAS", "NACHT", "TIEF", "HOCH", "LEISE", "LAUT", "HELL", "ALT",
                                      "NEU", "STAHL", "RAUH", "WEICH", "KLAR", "GRAU", "BLAU", "ROT", "WILD", "STILL"};
    static const char *const N[20] = {"ROHR", "FUNKE", "PULS", "BAND", "WELLE", "STROM", "KLANG", "TON", "HALL", "ECHO",
                                      "RAUM", "KREIS", "SPULE", "ZUG", "STERN", "FELD", "LICHT", "NEBEL", "STEIN", "WIND"};
    char b[24], *nm;
    uint32_t tries = 0, len;
    if (ui.sproj == WERK_P) {
        toast("WERK IS READ-ONLY");
        return;
    }
    rz ^= fm1_ms * 2654435761u + eng_halves;
    if (!rz)
        rz = 1;
    do
        len = (uint32_t)(g_put(g_put(g_put(b, A[rr(20)]), " "), N[rr(20)]) - b);
    while (len > NAME_N && ++tries < 20u);
    b[NAME_N] = 0;
    nm = save_name();
    g_put(nm, b);
    ui.spos = 0;
    names_dirty = 1;
}


/* ================================================================== controls */
#define BTN_OCTM 0u
#define BTN_OCTP 1u
#define BTN_FX 2u
#define BTN_SEL 3u
#define BTN_ENV 4u
#define BTN_LFO 5u
#define BTN_EDIT 6u
#define BTN_GLO 7u
#define BTN_HOME 8u
#define BTN_SAVE 9u
#define BTN_ARP 10u
#define BTN_SEQ 11u
#define BTN_PLAY 12u
#define BTN_REC 13u
#define HOLD_MS 500u

static void go(uint32_t page)
{
    if (pk.on)
        pk_close(0);
    cn.on = 0;
    if (ui.page == PG_DEV || ui.page == PG_PATCH) {
        cab_cleanup();
        route_build();
    }
    if (ui.page == PG_SAVE && page != PG_SAVE) {        /* leaving SAVE: names and settings kept */
        if (names_dirty && names_save() == 0)
            names_dirty = 0;
        if (ui.set_dirty)
            settings_save();
    }
    if (ui.page == PG_SET && page != PG_SET && ui.set_dirty)
        settings_save();
    ui.page = (uint8_t)page;
    ui.sect = 0;
    ui.row = 0;
    ui.hot = -1;
    ui.rm_arm = 0;
    ui.sover = 0;
}

static void home_select(uint32_t di)                    /* HOME's selection follows the device */
{
    uint8_t vis[MAXDEV + 1];
    uint32_t n = vis_list(vis), i;
    for (i = 0; i < n; i++)
        if (vis[i] == di)
            ui.hsel = (uint8_t)i;
}

static void open_dev(uint32_t di, uint32_t sect)
{
    if (di != ui.cur)
        ui.step = 0;
    ui.cur = (uint8_t)di;
    home_select(di);
    go(PG_DEV);
    ui.sect = (uint8_t)sect;
}

static void open_add(void)
{
    uint8_t vis[MAXDEV + 1];
    uint32_t n = vis_list(vis);
    if (ui.page != PG_ADD) {
        ui.back = ui.page;
        ui.actx = ui.page == PG_DEV ? ui.cur : ui.page == PG_HOME && ui.hsel < n ? vis[ui.hsel] : 0xFF;
        if (ui.actx < 2u || (ui.actx < MAXDEV && !devs[ui.actx].used))
            ui.actx = 0xFF;                             /* (not the SCOPE or the OUTPUT) */
    }
    go(PG_ADD);
    ui.asect = 0;
}

/* ENV, LFO, FX, SEQ: the next device of that kind (press again for the one after); none yet: ADD at that family */
static void jump(const uint8_t *types, uint32_t nt, uint32_t fam)
{
    uint8_t vis[MAXDEV + 1];
    uint32_t n = vis_list(vis), i, k, start = 0;
    for (i = 0; i < n; i++)
        if (vis[i] == ui.cur && ui.page == PG_DEV)
            start = i + 1u;
    for (k = 0; k < n; k++) {
        uint32_t d = vis[(start + k) % n], t;
        for (t = 0; t < nt; t++)
            if (devs[d].type == types[t]) {
                open_dev(d, 0);
                return;
            }
    }
    open_add();
    ui.afam = (uint8_t)fam;
    ui.asel = 0;
    ui.asect = 1;
    toast("NONE YET: ADD ONE");
}

static void step_device(int32_t dir)                    /* PRESET: the previous / next device (OCT before v0.10) */
{
    uint8_t vis[MAXDEV + 1];
    uint32_t n = vis_list(vis), i, at = 0;
    if (ui.page == PG_HOME) {
        uint32_t tot = n + (dev_count() < MAXUSER ? 1u : 0u);
        ui.hsel = (uint8_t)clampi((int32_t)ui.hsel + dir, 0, (int32_t)tot - 1);
        ui.rm_arm = 0;
        return;
    }
    if (ui.page != PG_DEV)
        return;
    for (i = 0; i < n; i++)
        if (vis[i] == ui.cur)
            at = i;
    at = (at + n + (uint32_t)(dir > 0 ? 1 : n - 1)) % n;
    open_dev(vis[at], 0);
}

static const uint8_t JUMP_LFO[4] = {T_GEN, T_NOISE, T_KEYS, T_GEI};            /* LFO: the generators */
static const uint8_t JUMP_ENV[10] = {T_IMP, T_TIEF, T_PULSE, T_SH, T_FOLL, T_LOG, T_CNT, T_CMP, T_QUANT, T_SW};
static const uint8_t JUMP_FX[11] = {T_FILT, T_AMP, T_XF, T_RING, T_FSH, T_TB, T_GATE, T_ECHO, T_FBANK, T_REV, T_ROT};
static const uint8_t JUMP_SEQ[5] = {T_TIME, T_PULSES, T_VOLT, T_XY, T_MTX};

static void add_selected(void)
{
    uint32_t t = FAM_TYPES[ui.afam][ui.asel];
    int di;
    if (dev_count() >= MAXUSER) {
        toast("24 DEVICES: FULL");
        return;
    }
    if ((t == T_ECHO || t == T_REV || t == T_ROT) && find_type(t, MAXDEV) >= 0) {
        toast(t == T_ECHO ? "ONE ECHO PER PATCH" : t == T_REV ? "ONE REVERB PER PATCH" : "ONE ROTARY PER PATCH");
        return;
    }
    di = dev_add(t);
    if (di < 0) {
        toast("NO ROOM FOR ITS OUTPUTS");
        return;
    }
    route_build();
    ui.cur = (uint8_t)di;
    go(PG_HOME);
    home_select((uint32_t)di);
    cn_start((uint32_t)di);                             /* AUTO-PATCH: suggest (ASK) or connect (AUTO) */
}

static void edit_click(void)                            /* EDIT: the next section (device), the next group (PATCH) */
{
    uint8_t vis[MAXDEV + 1], kind[12];
    uint32_t n = vis_list(vis);
    if (ui.page == PG_DEV) {
        uint32_t ns = dev_nsect(&devs[ui.cur], kind);
        ui.sect = (uint8_t)((ui.sect + 1u) % (ns ? ns : 1u));
        ui.row = 0;
        ui.hot = -1;
        ui.rm_arm = 0;
    } else if (ui.page == PG_PATCH) {
        ui.pgroup = (uint8_t)((ui.pgroup + 1u) % NGROUP);
        ui.row = 0;
        ui.rm_arm = 0;
    } else if (ui.page == PG_HOME && ui.hsel < n) {
        open_dev(vis[ui.hsel], 0);
    } else if (ui.page == PG_ADD) {
        ui.asect ^= 1u;
    } else if (ui.page == PG_SET) {
        ui.setg = (uint8_t)((ui.setg + 1u) % 4u);       /* SETTINGS: PANEL, CLOCK + USB, THEME, REC */
        ui.hot = -1;
    } else if (ui.page == PG_MAN) {
        man_chapter();
        ui.hot = -1;
    } else if (ui.page == PG_SAVE) {
        ui.ssect ^= 1u;
        ui.spos = 0;
    }
}

static int sel_cable(void)                              /* the cable that OUT / IN / PATCH has selected, -1 none */
{
    int8_t cc[MAXCAB];
    uint32_t n;
    if (ui.page == PG_PATCH) {
        n = patch_list(cc);
        return ui.row && ui.row <= n ? cc[ui.row - 1u] : -1;
    }
    if (ui.page == PG_DEV) {
        uint8_t kind[12];
        prow_t rows[RMAX];
        dev_nsect(&devs[ui.cur], kind);
        if (kind[ui.sect] != SK_OUT && kind[ui.sect] != SK_IN)
            return -1;
        n = port_rows(ui.cur, kind[ui.sect] == SK_OUT, rows);
        return ui.row < n ? rows[ui.row].cab : -1;
    }
    return -1;
}

static void open_patch(void)                            /* GLO held: PATCH, on the cables of the device you were on */
{
    uint32_t from = ui.page == PG_DEV ? ui.cur : 0xFFu;
    int8_t cc[MAXCAB];
    uint32_t n, i;
    ui.back = ui.page;
    go(PG_PATCH);
    if (from == 0xFFu) {
        ui.pgroup = 0;
        return;
    }
    ui.pgroup = (uint8_t)dev_group(from);
    n = patch_list(cc);
    if (!n) {
        ui.pgroup = 0;
        n = patch_list(cc);
    }
    for (i = 0; i < n; i++)
        if (cabs[cc[i]].sd == (int8_t)from || cabs[cc[i]].dd == (int8_t)from) {
            ui.row = (uint8_t)(i + 1u);
            break;
        }
}
static void go_back(void)
{
    uint32_t b = ui.back;
    go(b == PG_DEV && devs[ui.cur].used ? PG_DEV : b == PG_SAVE || b == PG_ADD ? b : PG_HOME);
}

static void name_roll(void);
static void glo_tap(void)
{
    if (ui.glop) {
        ui.glop = 0;                                    /* GLO again: the pop-up closes (the patch stays) */
    } else if (ui.page == PG_PATCH) {
        go(PG_SET);
        ui.back = ui.back;
    } else if (ui.page == PG_SET) {
        go(PG_MAN);
    } else if (ui.page == PG_MAN) {
        go_back();
    } else if (ui.page == PG_SAVE) {
        name_roll();                                    /* SAVE: GLO rolls a name */
    } else if (ui.page == PG_DEV) {
        ui.glop = 2;                                    /* this device: SENSE / DICE */
        ui.grolled = 0;
        ui.card = 0;
    } else {
        if (ui.page != PG_HOME) {
            home_select(ui.cur);
            go(PG_HOME);
        }
        ui.glop = 1;                                    /* a new patch: VOICE / COMPLEX / CHAOS / INIT */
        ui.grolled = 0;
        ui.card = 0;
    }
}
static void glo_hold(void)                              /* GLO held: PATCH, SETTINGS, MANUAL, back */
{
    ui.glop = 0;
    if (ui.page == PG_PATCH)
        go(PG_SET);
    else if (ui.page == PG_SET)
        go(PG_MAN);
    else if (ui.page == PG_MAN)
        go_back();
    else
        open_patch();
}

static void home_tap(void)
{
    if (ui.page != PG_HOME) {
        home_select(ui.cur);
        go(PG_HOME);
    } else {
        ui.hview = (uint8_t)((ui.hview + 1u) % 3u);
        ui.set_dirty = 1;
    }
}

/* SEL tapped on a device: on PULSES' steps the step on / off; VOLTAGE's step to 0; TIME's step to x1 */
static void sel_tap_dev(void)
{
    bdev_t *d = &devs[ui.cur];
    if (ui.sect != 0u || ui.step >= 16u)
        return;
    if (d->type == T_PULSES)
        d->step[0][ui.step] = (int16_t)!d->step[0][ui.step];
    else if (d->type == T_VOLT)
        d->step[0][ui.step] = 0;
    else if (d->type == T_TIME)
        d->step[1][ui.step] = 4;
}

static void ui_buttons(uint32_t pressed, uint32_t released)
{
    uint8_t vis[MAXDEV + 1];
    uint32_t n = vis_list(vis);
    if (released >> BTN_GLO & 1u && ui.glo_down) {
        ui.glo_down = 0;
        if (!ui.glo_fired)
            glo_tap();
    }
    if (released >> BTN_SEL & 1u && ui.sel_down) {    /* SEL let go: a tap (no knob turned) on a step grid */
        ui.sel_down = 0;
        ui.fine = 0;
        if (!ui.sel_used && ui.page == PG_DEV && !ui.rm_arm)
            sel_tap_dev();
    }
    if (released >> BTN_REC & 1u && ui.rec_down) {
        ui.rec_down = 0;
        if (!ui.rec_fired)
            rec_toggle();
    }
    if (released >> BTN_HOME & 1u && ui.home_down) {
        ui.home_down = 0;
        if (ui.glop_home) {                             /* (HOME on the GLO pop-up: a tap closes it) */
            ui.glop_home = 0;
            if (!ui.home_fired)
                ui.glop = 0;
        } else if (!ui.home_fired)
            home_tap();
    }
    if (!pressed)
        return;
    if (ui.rx == 3u)                                    /* restoring: the buttons wait */
        return;
    if (ui.rx == 2u) {                                  /* v0.11: a restore asks: SEL yes, anything else no */
        rs_answer((pressed >> BTN_SEL & 1u) != 0u);
        return;
    }
    if (ui.rx) {                                        /* the USB patch card: SEL loads, any other button: no */
        if (pressed >> BTN_SEL & 1u)
            rx_load();
        else
            ui.rx = 0;
        if (pressed >> BTN_HOME & 1u) {
            ui.home_down = 1;
            ui.home_fired = 1;
            ui.home_ms = fm1_ms;
        }
        return;
    }
    if (pk.on) {                                        /* the picker has the buttons: SEL takes, HOME keeps */
        if (pressed >> BTN_SEL & 1u)
            pk_close(1);
        else if (pressed >> BTN_HOME & 1u) {
            pk_close(0);
            ui.home_down = 1;
            ui.home_fired = 1;                          /* (its release does nothing more) */
            ui.home_ms = fm1_ms;
        }
        return;
    }
    if (ui.glop && !(pressed >> BTN_GLO & 1u) && !(pressed >> BTN_PLAY & 1u)) {   /* the GLO pop-up: SEL rolls */
        if (pressed >> BTN_SEL & 1u) {
            popup_roll(0);
            return;
        }
        if (pressed >> BTN_HOME & 1u) {                 /* HOME: closes it (held: undo) */
            ui.home_down = 1;
            ui.home_fired = 0;
            ui.home_ms = fm1_ms;
            ui.glop_home = 1;
            return;
        }
        ui.glop = 0;                                    /* any other button: closed (and does its own job) */
    }
    if (cn.on) {                                        /* the CONNECT? card: SEL connects, HOME skips */
        if (pressed >> BTN_SEL & 1u) {
            cn_apply();
            toast("CONNECTED");
            return;
        }
        cn.on = 0;                                      /* any other button: skipped (and does its own job) */
        if (pressed >> BTN_HOME & 1u) {
            ui.home_down = 1;
            ui.home_fired = 1;
            ui.home_ms = fm1_ms;
            return;
        }
    }
    if (ui.card && !(pressed >> BTN_GLO & 1u) && !(pressed >> BTN_HOME & 1u))
        ui.card = 0;
    if (pressed >> BTN_GLO & 1u) {
        ui.glo_down = 1;
        ui.glo_fired = 0;
        ui.glo_ms = fm1_ms;
    }
    if (pressed >> BTN_HOME & 1u) {
        ui.home_down = 1;
        ui.home_fired = 0;
        ui.home_ms = fm1_ms;
    }
    if (pressed >> BTN_EDIT & 1u)
        edit_click();
    if (pressed >> BTN_SEL & 1u) {
        ui.sel_down = 1;                                /* SEL held: a shift (fine steps; + PLAY: from the top) */
        ui.sel_used = 0;
        ui.fine = 1;
        if (ui.page == PG_HOME && ui.rm_arm == 1u && ui.hsel < n && vis[ui.hsel] >= 2u) {   /* REMOVE device */
            dev_remove(vis[ui.hsel]);
            ui.rm_arm = 0;
            if (ui.hsel && ui.hsel >= vis_list(vis))
                ui.hsel--;
            toast("DEVICE REMOVED");
        } else if (ui.rm_arm == 2u) {                   /* REMOVE cable */
            int c = sel_cable();
            if (c >= 0) {
                cabs[c].sd = -1;
                cab_cleanup();
                route_build();
                if (ui.row)
                    ui.row--;
                toast("CABLE REMOVED");
            }
            ui.rm_arm = 0;
        } else if (ui.page == PG_SAVE && ui.rm_arm == 3u) {
            ui.rm_arm = 0;
            load_patch();
        } else if (ui.page == PG_SAVE && ui.sproj == WERK_P) {
            load_patch();                               /* WERK: SEL loads (nothing to save there) */
        } else if (ui.page == PG_SAVE) {
            save_patch();
        } else if (ui.page == PG_SET && ui.setg == 2u) {
            theme_defaults();                           /* THEME: this mode's colours back to BENCH's */
        } else if (ui.page == PG_ADD) {
            add_selected();
        } else if (ui.page == PG_HOME) {
            if (ui.hsel < n)
                open_dev(vis[ui.hsel], 0);
            else
                open_add();
        }
    }
    if (pressed >> (BTN_OCTM) & 1u || pressed >> BTN_OCTP & 1u) {   /* OCT- / OCT+: the keyboard, an octave (v0.10) */
        int32_t o = clampi(keys_oct + (pressed >> BTN_OCTP & 1u ? 1 : -1), -3, 3);
        static char b[16];                              /* (the toast keeps a pointer to it) */
        keys_oct = o;
        g_int(g_put(b, o > 0 ? "KEYS OCT +" : "KEYS OCT "), o);
        toast(b);
    }
    if (pressed >> BTN_LFO & 1u)
        jump(JUMP_LFO, 4, 0);
    if (pressed >> BTN_ENV & 1u)
        jump(JUMP_ENV, 10, 1);
    if (pressed >> BTN_FX & 1u && ui.page != PG_SAVE)
        jump(JUMP_FX, 11, 2);
    if (pressed >> BTN_SEQ & 1u)
        jump(JUMP_SEQ, 5, 4);
    if (pressed >> BTN_ARP & 1u) {
        if (ui.page == PG_ADD)
            ui.asect ^= 1u;
        else
            open_add();
    }
    if (pressed >> BTN_PLAY & 1u) {
        if (ui.sel_down) {                              /* SEL + PLAY: every sequencer back to its first step */
            ui.sel_used = 1;
            eng_restart++;
            eng_play = 1;
            toast("FROM THE TOP");
        } else {
            if (!eng_play)
                eng_restart++;                          /* PLAY starts from the top (in step with the clock out) */
            eng_play = (uint8_t)!eng_play;
            toast(eng_play ? "RUN" : "STOP");
        }
    }
    if (pressed >> BTN_SAVE & 1u) {
        bdev_t *d = &devs[ui.cur];
        if (ui.page == PG_DEV && d->type == T_XY && (xy_keys_held || d->step[1][4])) {   /* XY: latch the keys */
            d->step[1][4] = (int16_t)(xy_keys_held ? xy_keys_held : 0);
            toast(xy_keys_held ? "LATCHED" : "UNLATCHED");
        } else if (ui.page == PG_SAVE) {
            ui.ssect ^= 1u;
            ui.spos = 0;
        } else {
            ui.back = ui.page;
            go(PG_SAVE);
            ui.ssect = 1;
        }
    }
    if (pressed >> BTN_FX & 1u && ui.page == PG_SAVE)
        sysex_send_slot();                              /* (FX also jumps to the processors: not on SAVE) */
    if (pressed >> BTN_REC & 1u) {                      /* v0.11: tap arms / stops REC, held clears (ui_tick) */
        ui.rec_down = 1;
        ui.rec_fired = 0;
        ui.rec_ms = fm1_ms;
    }
}

static void ui_tick(void)                               /* time-based: holds and timeouts */
{
    auto_tick_run();
    if (ui.glo_down && !ui.glo_fired && fm1_ms - ui.glo_ms >= HOLD_MS) {
        ui.glo_fired = 1;
        glo_hold();
    }
    chaos_tick();
    if (eng_overload != ovl_seen) {                    /* v0.12.1: the sound muted: say why, and the way out */
        ovl_seen = eng_overload;
        if (ovl_seen)
            ovl_ms = fm1_ms ? fm1_ms : 1u;
    }
    if (midi_cc_n != ui.cc_seen) {                     /* v0.12 CC LEARN: a MIDI knob set to LEARN takes the controller moved */
        uint32_t i, k;
        ui.cc_seen = midi_cc_n;
        for (i = 2; i < MAXDEV; i++)
            if (devs[i].used && devs[i].type == T_MIDI)
                for (k = 2; k < 6u; k++)
                    if (devs[i].p[k] < 0) {
                        static char lb[24];
                        devs[i].p[k] = midi_cc_num;
                        g_int(g_put(g_put(lb, TYPES[T_MIDI].par[k].name), " ◂ CC "), midi_cc_num);
                        toast(lb);
                        i = MAXDEV;
                        break;
                    }
    }
    if (rs.on && fm1_ms - rs.ms > 15000u)
        rs_end();                                       /* v0.11: a restore that went quiet */
    if (rs.asked && fm1_ms - ui.rx_ms > 30000u)
        rs_answer(0);
    if (ui.rec_down && !ui.rec_fired && fm1_ms - ui.rec_ms >= HOLD_MS) {
        ui.rec_fired = 1;
        rec_hold();
    }
    if (ui.rec && !rec_target(ui.rec_seq))
        ui.rec = 0;                                     /* (its sequencer went) */
    if (ui.home_down && !ui.home_fired && fm1_ms - ui.home_ms >= HOLD_MS + 100u) {
        ui.home_fired = 1;
        undo_roll();
    }
    if (pk.on && fm1_ms - pk.ms > 4000u)
        pk_close(0);                                    /* untouched: keep the old choice */
    if (ui.hot >= 0 && fm1_ms - ui.hot_ms > 2000u)
        ui.hot = -1;
    if (ui.rm_arm && fm1_ms - ui.rm_ms > 4000u)
        ui.rm_arm = 0;
    if (ui.card && fm1_ms - ui.card_ms > 5000u)
        ui.card = 0;
    if (ui.qwatch) {                                    /* never silent: a roll that stays near silent for 1.5 s while */
        int32_t m = eng_meter[0] > eng_meter[1] ? eng_meter[0] : eng_meter[1];   /* PLAY runs is rolled again (twice */
        if (m > ui.qmax)                                                         /* at most) */
            ui.qmax = (int16_t)m;
        if (fm1_ms - ui.qwatch_ms >= 1500u) {
            ui.qwatch = 0;
            if (eng_play && ui.qmax < 4 && ui.rerolls < 3u && (ui.page == PG_HOME || ui.page == PG_DEV)) {
                ui.rerolls++;
                if (ui.lastgen < GT_N)
                    popup_roll(1);
                else
                    glo_roll(1);
                toast("TOO QUIET: ROLLED AGAIN");
            }
        }
    }
}

static void amt_change(bdev_t *d, uint32_t in, int32_t c)  /* an input's amount for the next cable (an empty row) */
{
    uint32_t kind = in_kd(&TYPES[d->type], in);
    if (kind == K_PULSE)
        return;
    d->amt[in] = (int16_t)clampi(d->amt[in] + (c > 2 || c < -2 ? c * 5 : c * 2), kind == K_MOD ? -100 : 0, 100);
}
/* an amount knob on a device's own page (an input as a whole): every cable into it moves by the same step */
static void in_amt_turn(bdev_t *d, uint32_t in, int32_t c)
{
    uint32_t ci, kind = in_kd(&TYPES[d->type], in), any = 0;
    int32_t st = c > 2 || c < -2 ? c * 5 : c * 2, lo = kind == K_MOD ? -100 : 0;
    if (kind == K_PULSE)
        return;
    for (ci = 0; ci < ncab; ci++)
        if (cabs[ci].dd == (int8_t)(d - devs) && cabs[ci].di == (int8_t)in) {
            cabs[ci].am = (int8_t)clampi(cabs[ci].am + st, lo, 100);
            if (!any)
                d->amt[in] = cabs[ci].am;
            any = 1;
        }
    if (!any)
        amt_change(d, in, c);
    else
        route_build();
}
static void cab_amt_change(uint32_t ci, int32_t c)      /* v0.12: one cable's own amount */
{
    bdev_t *d = &devs[(uint8_t)cabs[ci].dd];
    uint32_t in = (uint8_t)cabs[ci].di, kind = in_kd(&TYPES[d->type], in);
    if (kind == K_PULSE)
        return;
    cabs[ci].am = (int8_t)clampi(cabs[ci].am + (c > 2 || c < -2 ? c * 5 : c * 2), kind == K_MOD ? -100 : 0, 100);
    d->amt[in] = cabs[ci].am;                           /* (and the next cable into it starts there) */
    route_build();
}

static void dev_knobs(const int32_t *st)
{
    bdev_t *d = &devs[ui.cur];
    const type_t *t = &TYPES[d->type];
    uint8_t kind[12];
    uint32_t ns = dev_nsect(d, kind), k;
    int32_t scroll = st[1];
    if (st[0]) {
        ui.sect = (uint8_t)clampi((int32_t)ui.sect + st[0], 0, (int32_t)ns - 1);
        ui.row = 0;
        ui.hot = -1;
        ui.rm_arm = 0;
    }
    if (kind[ui.sect] == SK_OUT || kind[ui.sect] == SK_IN) {
        uint32_t side = kind[ui.sect] == SK_OUT;
        prow_t rows[RMAX];
        uint32_t n = port_rows(ui.cur, side, rows);
        if (scroll) {
            ui.row = (uint8_t)clampi((int32_t)ui.row + scroll, 0, (int32_t)n - 1);
            ui.rm_arm = 0;
        }
        if (ui.row >= n)
            return;
        if (st[2] || st[4]) {                           /* K1: this row's cable (or a new one); K3: another on this port */
            prow_t pr = rows[ui.row];
            int c = st[2] ? pr.cab : -1, isnew = 0;
            if (c < 0) {
                c = side ? cab_add((int)ui.cur, pr.port, -1, 0) : cab_add(-1, 0, (int)ui.cur, pr.port);
                isnew = 1;
            }
            if (c >= 0)
                pk_open(c, side ? 1u : 2u, st[2] ? 0u : 2u, isnew);
            return;
        }
        if (st[3]) {
            prow_t pr = rows[ui.row];
            if (pr.cab >= 0)
                cab_amt_change((uint32_t)pr.cab, st[3]);
            else if (!side)
                amt_change(d, pr.port, st[3]);
        }
        if (st[5] > 0 && rows[ui.row].cab >= 0) {
            ui.rm_arm = 2;
            ui.rm_ms = fm1_ms;
        } else if (st[5] < 0) {
            ui.rm_arm = 0;
        }
        return;
    }
    if (d->type == T_XY) {
        uint32_t s = ui.sect;
        if (s == 0u) {
            if (scroll)
                ui.step = (uint8_t)clampi((int32_t)ui.step + scroll, 0, 3);
            for (k = 0; k < 4u; k++)
                if (st[2 + k]) {
                    int16_t *v = &d->step[0][ui.step * 4u + k];
                    *v = (int16_t)clampi(*v + st[2 + k], -36, 48);
                }
        } else if (s == 1u || s == 2u) {
            int16_t *m = &d->step[1][s == 1u ? 0u : 1u + ui.xyg];
            if (scroll)
                ui.xyc = (uint8_t)clampi((int32_t)ui.xyc + scroll, 0, 15);
            if (st[2])
                *m = (int16_t)(st[2] > 0 ? (uint16_t)*m | (1u << ui.xyc) : (uint16_t)*m & ~(1u << ui.xyc));
            if (s == 2u && st[3])
                ui.xyg = st[3] > 0 ? 1 : 0;
        } else if (s == 3u || s == 4u) {
            const uint8_t PI[6] = {(uint8_t)(XP_XCNT + (s == 4u)), (uint8_t)(XP_XCLK + (s == 4u)), (uint8_t)(XP_XGATE + (s == 4u)),
                                   (uint8_t)(XP_XOPP + (s == 4u)), (uint8_t)(XP_XFN + (s == 4u)), XP_MISS};
            if (scroll)
                ui.row = (uint8_t)clampi((int32_t)ui.row + scroll, 0, 5);
            if (st[2])
                d->p[PI[ui.row]] = step_par(&XY_PAR[PI[ui.row]], d->p[PI[ui.row]], st[2]);
            if (st[3]) {
                uint32_t pi = XP_XOFS + (s == 4u);
                d->p[pi] = step_par(&XY_PAR[pi], d->p[pi], st[3]);
            }
            if (st[4])
                d->p[XP_SNAKE] = step_par(&XY_PAR[XP_SNAKE], d->p[XP_SNAKE], st[4]);
            if (st[5])
                d->p[XP_GLIDE] = step_par(&XY_PAR[XP_GLIDE], d->p[XP_GLIDE], st[5]);
        } else {
            for (k = 0; k < XY_SECT[5].n; k++)
                if (st[2 + k])
                    d->p[XY_SECT[5].item[k]] = step_par(&XY_PAR[XY_SECT[5].item[k]], d->p[XY_SECT[5].item[k]], st[2 + k]);
        }
        return;
    }
    if (d->type == T_MTX && ui.sect == 0u) {
        if (scroll)
            ui.step = (uint8_t)clampi((int32_t)ui.step + scroll, 0, 3);
        for (k = 0; k < 4u; k++)
            if (st[2 + k]) {
                int16_t *v = &d->step[0][ui.step * 4u + k];
                *v = (int16_t)clampi(*v + (st[2 + k] > 2 || st[2 + k] < -2 ? st[2 + k] * 5 : st[2 + k]), -100, 100);
            }
        return;
    }
    {
        sect_t stmp;
        const sect_t *sc = dev_sect(d, ui.sect, &stmp);
        if (scroll && is_seq(d->type) && ui.sect == 0u)
            ui.step = (uint8_t)clampi((int32_t)ui.step + scroll, 0, d->p[0] - 1);
        for (k = 0; k < sc->n; k++) {
            int32_t c = st[2 + k];
            uint8_t it = sc->item[k];
            if (!c)
                continue;
            if (it & IT_S)
                seq_change(d, it & 0x3Fu, c);
            else if (it & IT_A)
                in_amt_turn(d, it & 0x7Fu, c);
            else if (d->type == T_TIME && it == TP_RATE && !rec_knobs_live(ui.cur))
                time_rate_step(d, c, ui.fine);
            else if (rec_knobs_live(ui.cur))
                rec_knob(ui.cur, it, c);                    /* v0.11 REC: into the step playing */
            else
                d->p[it] = step_par(&t->par[it], d->p[it], c);
        }
        if (is_seq(d->type) && ui.step >= d->p[0])
            ui.step = (uint8_t)(d->p[0] - 1);
    }
}

static void ui_knobs(const int32_t *st)                 /* st: SELECT, ALGO, K1..K4, PRESET */
{
    uint8_t vis[MAXDEV + 1];
    uint32_t n = vis_list(vis), k;
    int32_t scroll = st[1];
    /* PRESET (v0.10): the previous / next device, where OCT- / OCT+ used to; it scrolls only where a list has it
     * (the pickers, the pop-ups, ADD's devices, the manual) */
    if (st[6] && !pk.on && !cn.on && !ui.glop && !ui.rx && (ui.page == PG_HOME || ui.page == PG_DEV)) {
        int32_t c = st[6];
        for (; c > 0; c--)
            step_device(1);
        for (; c < 0; c++)
            step_device(-1);
        if (ui.sel_down)
            ui.sel_used = 1;
        return;
    }
    if (!scroll && ui.page != PG_ADD)
        scroll = st[6];                                 /* (elsewhere PRESET scrolls, as before) */
    if (pk.on) {                                        /* the picker: the knob that opened it, ALGO or PRESET */
        if (st[2 + pk.knob])
            pk_move(st[2 + pk.knob]);
        if (scroll)
            pk_move(scroll);
        return;
    }
    if (cn.on) {                                        /* the CONNECT? card: ALGO, PRESET or K1 through the list */
        int32_t c = scroll ? scroll : st[2];
        if (c && cn.nalt > 1u) {
            cn.alt = (uint8_t)clampi((int32_t)cn.alt + c, 0, (int32_t)cn.nalt - 1);
            cn_load();
        }
        return;
    }
    for (k = 2; k < 6u; k++)
        if (st[k]) {
            ui.hot = (int8_t)(k - 2u);
            ui.hot_ms = fm1_ms;
        }
    if (ui.sel_down && (st[0] || st[1] || st[2] || st[3] || st[4] || st[5] || st[6]))
        ui.sel_used = 1;                                /* (SEL was a shift: its release does nothing more) */
    if (ui.glop) {                                      /* the GLO pop-up has the knobs */
        int32_t c1 = st[2] ? st[2] : scroll ? scroll : st[0];
        if (ui.glop == 2u) {
            if (c1)
                ui.gmode = c1 > 0 ? 1 : 0;
            if (st[3])
                ui.gdepth = (uint8_t)clampi((int32_t)ui.gdepth + st[3] * 10, 10, 100);
            if (st[4])
                ui.gcab = st[4] > 0 ? 1 : 0;
        } else {
            if (c1)
                ui.gtype = (uint8_t)clampi((int32_t)ui.gtype + c1, 0, (int32_t)GT_N - 1);
            if (st[3])
                ui.gplay = (uint8_t)clampi((int32_t)ui.gplay + st[3], 0, (int32_t)GP_N - 1);
        }
        if (c1 || st[3] || st[4])
            ui.set_dirty = 1;
        return;
    }
    if (ui.card && (st[2] || st[3] || st[4] || st[5])) {   /* the randomize card has the knobs while it is up */
        ui.card_ms = fm1_ms;
        if (st[2])
            ui.gmode = st[2] > 0 ? 1 : 0;
        if (st[3])
            ui.gdepth = (uint8_t)clampi((int32_t)ui.gdepth + st[3] * 10, 10, 100);
        if (st[4])
            ui.gcab = st[4] > 0 ? 1 : 0;
        if (st[5] > 0)
            undo_roll();
        ui.set_dirty = 1;
        return;
    }
    if (ui.page == PG_HOME) {
        uint32_t tot = n + (dev_count() < MAXUSER ? 1u : 0u);
        int32_t mv = st[0] ? st[0] : scroll;
        if (mv) {
            ui.hsel = (uint8_t)clampi((int32_t)ui.hsel + mv, 0, (int32_t)tot - 1);
            ui.rm_arm = 0;
        }
        if (st[2]) {
            ui.zoom = (uint8_t)clampi((int32_t)ui.zoom + st[2], 1, 32);
            scope_step = ui.zoom;
        }
        if (st[3])
            ui.sgain = (uint8_t)clampi((int32_t)ui.sgain + st[3], 1, 8);
        if (st[4]) {
            ui.hview = (uint8_t)clampi((int32_t)ui.hview + st[4], 0, 2);
            ui.set_dirty = 1;
        }
        if (st[5] > 0 && ui.hsel < n && vis[ui.hsel] >= 2u) {   /* K4: arm REMOVE; SEL does it (not the OUTPUT) */
            ui.rm_arm = 1;
            ui.rm_ms = fm1_ms;
        } else if (st[5] < 0) {
            ui.rm_arm = 0;
        }
        return;
    }
    if (ui.page == PG_DEV) {
        dev_knobs(st);
        return;
    }
    if (ui.page == PG_PATCH) {
        int8_t cc[MAXCAB];
        uint32_t np = patch_list(cc);
        int c;
        if (st[0]) {
            ui.pgroup = (uint8_t)clampi((int32_t)ui.pgroup + st[0], 0, (int32_t)NGROUP - 1);
            ui.row = 0;
            np = patch_list(cc);
        }
        if (scroll) {
            ui.row = (uint8_t)clampi((int32_t)ui.row + scroll, 0, (int32_t)np);
            ui.rm_arm = 0;
        }
        if (ui.row == 0u || ui.row > np) {              /* + NEW CABLE: K1 picks its source, then its target */
            if (st[2]) {
                c = cab_add(-1, 0, -1, 0);
                if (c >= 0) {
                    pk_open(c, 2, 0, 1);
                    pk.chain = 1;
                }
            }
            return;
        }
        c = cc[ui.row - 1u];
        if (st[2]) {
            pk_open(c, 2, 0, 0);
            return;
        }
        if (st[3])
            cab_amt_change((uint32_t)c, st[3]);         /* v0.12: this cable's own amount */
        if (st[4]) {
            pk_open(c, 1, 2, 0);
            return;
        }
        if (st[5] > 0) {
            ui.rm_arm = 2;
            ui.rm_ms = fm1_ms;
        } else if (st[5] < 0) {
            ui.rm_arm = 0;
        }
        return;
    }
    if (ui.page == PG_MAN) {
        if (scroll || st[0] || st[2])
            man_scroll(scroll ? scroll : st[0] ? st[0] : st[2]);
        return;
    }
    if (ui.page == PG_SET) {
        if (st[0])
            ui.setg = (uint8_t)clampi((int32_t)ui.setg + st[0], 0, 3);
        if (ui.setg == 2u) {
            theme_knobs(st, scroll);
            return;
        }
        if (scroll)
            ui.setg = (uint8_t)clampi((int32_t)ui.setg + scroll, 0, 3);
        if (ui.setg == 3u) {
            if (st[2])
                set_recm = (uint8_t)clampi((int32_t)set_recm + st[2], 0, 2);
            if (st[3])
                set_recadv = (uint8_t)clampi((int32_t)set_recadv + st[3], 1, 4);
            if (st[4])
                set_midich = (uint8_t)clampi((int32_t)set_midich + st[4], 0, 16);
        } else if (ui.setg == 1u) {
            if (st[2])
                set_clkin = (uint8_t)clampi((int32_t)set_clkin + st[2], 0, 3);
            if (st[3])
                set_clkout = st[3] > 0 ? 1 : 0;
            if (st[4])
                set_sync = (uint8_t)clampi((int32_t)set_sync + st[4], 0, 4);
            if (st[5])
                ui.usbq = st[5] > 0 ? 1 : 0;
        } else {
            if (st[2])
                ui.lights = st[2] > 0 ? 1 : 0;
            if (st[3])
                ui.autop = (uint8_t)clampi((int32_t)ui.autop + st[3], 0, 2);
            if (st[4]) {
                ui.font = (uint8_t)clampi((int32_t)ui.font + st[4], 0, 1);
                g_valfont = ui.font ? &BF_VT20 : &BF_VT15;
            }
            if (st[5])
                ui.hview = (uint8_t)clampi((int32_t)ui.hview + st[5], 0, 2);
        }
        if (st[2] || st[3] || st[4] || st[5])
            ui.set_dirty = 1;
        return;
    }
    if (ui.page == PG_SAVE) {
        int32_t sel = st[2] ? st[2] : scroll;
        if (st[0]) {
            ui.ssect = st[0] > 0 ? 1 : 0;
            ui.spos = 0;
        }
        if (sel) {
            if (ui.ssect)
                ui.spat = (uint8_t)clampi((int32_t)ui.spat + sel, 0, 7);
            else {
                ui.sproj = (uint8_t)clampi((int32_t)ui.sproj + sel, 0, (int32_t)WERK_P);
                ui.set_dirty = 1;
            }
            ui.rm_arm = 0;
            ui.sover = 0;
            ui.spos = 0;
        }
        if (ui.sproj == WERK_P && (st[3] || st[4])) {
            /* (WERK: no letters to change) */
        } else if (st[3]) {
            const char *nm = save_name();
            uint32_t len = 0;
            while (len < NAME_N && nm[len])
                len++;
            ui.spos = (uint8_t)clampi((int32_t)ui.spos + st[3], 0, (int32_t)(len < NAME_N ? len : NAME_N - 1u));
        }
        if (st[4] && ui.sproj != WERK_P) {              /* K3: the letter at the position K2 picked */
            char *nm = save_name();
            int32_t i, at = 0, nl = (int32_t)sizeof LETTERS - 1, len = 0;
            while (len < (int32_t)NAME_N && nm[len])
                len++;
            for (i = len; i <= (int32_t)ui.spos; i++)
                nm[i] = ' ';
            if ((int32_t)ui.spos >= len)
                nm[ui.spos + 1u] = 0;
            for (i = 0; i < nl; i++)
                if (LETTERS[i] == nm[ui.spos])
                    at = i;
            nm[ui.spos] = LETTERS[(((at + st[4]) % nl) + nl) % nl];
            nm[NAME_N] = 0;
            names_dirty = 1;
        }
        if (st[5] > 0 && slot_has(ui.sproj, ui.spat)) {
            ui.rm_arm = 3;
            ui.rm_ms = fm1_ms;
        } else if (st[5] < 0) {
            ui.rm_arm = 0;
        }
        return;
    }
    /* PG_ADD: ALGO (and K1) the family, PRESET (and K2) the device, as on the strip (v0.9) */
    if (st[0])
        ui.asect = (uint8_t)(st[0] > 0 ? 1 : 0);
    if (st[1] || st[6] || st[2] || st[3]) {
        int32_t f = ui.afam, s2 = ui.asel, cf = st[2] ? st[2] : st[1], cd = st[3] ? st[3] : st[6];
        if (cf) {
            f = clampi(f + cf, 0, (int32_t)NFAM - 1);
            if (f != ui.afam)
                s2 = 0;
            ui.asect = 0;
        }
        if (cd) {
            s2 = clampi(s2 + cd, 0, FAM_N[f] - 1);
            ui.asect = 1;
        }
        ui.afam = (uint8_t)f;
        ui.asel = (uint8_t)s2;
    }
}

/* the keys: on the XY SEQ page the 16 lowest keys are its touch grid (on ACCESS / GATES they switch locations on and
 * off); the other keys, and all keys elsewhere, play the KEYS device. notes: held keys, ev: a key pressed (-1 none) */
static int xy_page(void) { return ui.page == PG_DEV && devs[ui.cur].type == T_XY && ui.sect < 6u; }
static void ui_keys(uint32_t notes, int ev)
{
    uint32_t i;
    int xy = xy_page();
    if (ev >= 0) {
        if (xy && ev < 16) {
            bdev_t *d = &devs[ui.cur];
            if (ui.sect == 1u || ui.sect == 2u) {
                int16_t *m = &d->step[1][ui.sect == 1u ? 0u : 1u + ui.xyg];
                *m = (int16_t)((uint16_t)*m ^ (1u << (uint32_t)ev));
                ui.xyc = (uint8_t)ev;
            } else {
                d->step[1][3] = (int16_t)ev;
            }
        } else {
            keys_last = ev;
            keys_trig++;
            keys_from_midi = 0;                         /* (v0.12: KEYS follows whichever was played last) */
            rec_key(ev);                                /* v0.11: REC armed: into the sequencer too */
        }
    }
    xy_keys_held = (uint16_t)(xy && ui.sect != 1u && ui.sect != 2u ? notes & 0xFFFFu : 0u);
    keys_held = xy ? notes & ~0xFFFFu : notes;
    for (i = 2; i < MAXDEV; i++)
        if (devs[i].used && devs[i].type == T_XY)
            devs[i].touch = (uint16_t)((i == ui.cur ? xy_keys_held : 0u) | (uint16_t)devs[i].step[1][4]);
}

#ifndef BENCH_HOST
static void ui_poll(void)
{
    static uint32_t last_draw;
    static uint64_t lit;
    int32_t st[7];
    uint32_t k, rel, pressed;
    uint64_t want;
    for (k = 0; k < 7u; k++)
        st[k] = fm1_enc_take(k);
    pressed = fm1_input_edges(&rel);
    while (fm1_input_key_peek() >= 0) {
        int e = fm1_input_key_peek();
        fm1_input_key_pop();
        if (e & 0x80)
            ui_keys(fm1_in.notes, e & 0x7F);
    }
    ui_keys(fm1_in.notes, -1);
    /* (MIDI in: the audio ISR drains the ring, bench_clock.c) */
    ui_buttons(pressed, rel);
    ui_knobs(st);
    ui_tick();
    /* the lights: LIGHTS ON: every button's label lit, the one held goes dark; PLAY blinks while it runs. OFF: only what
     * is held, and PLAY while it runs. On the XY page the keys of the location playing and the keys held light up */
    if (ui.lights) {
        want = (uint64_t)(0x3FFFu & ~fm1_in.buttons);
        if (eng_play && (fm1_ms / 300u) & 1u)
            want &= ~(1ull << BTN_PLAY);
    } else {
        want = (uint64_t)fm1_in.buttons;
        if (eng_play)
            want |= 1ull << BTN_PLAY;
    }
    want &= ~3ull;                                      /* OCT- / OCT+: the keyboard's octave (0: dark, +-1 lit, */
    if (keys_oct && (keys_oct * keys_oct == 1 || (fm1_ms / 250u) & 1u))   /* +-2, +-3 blinking) */
        want |= keys_oct > 0 ? 1ull << BTN_OCTP : 1ull << BTN_OCTM;
    want &= ~(1ull << BTN_REC);                         /* REC: lit while armed, blinking while it records */
    if (ui.rec && (!eng_play || (fm1_ms / 400u) & 1u))
        want |= 1ull << BTN_REC;
    want |= (uint64_t)fm1_in.notes << 14;
    if (xy_page())
        want |= 1ull << (14u + devs[ui.cur].vis[0]);
    for (k = 0; k < 41u; k++)
        if ((want ^ lit) >> k & 1u)
            fm1_led_key(k, (int)(want >> k & 1u));
    lit = want;
    if (scope_ready) {
        for (k = 0; k < SCOPE_N; k++) {
            ui.scope[k] = scope_buf[k];
            ui.scope_r[k] = scope_buf_r[k];
        }
        ui.scope_ok = 1;
        scope_ready = 0;
    }
    if (!scope_want && !scope_ready)
        scope_want = 1;
    if (fm1_ms - last_draw < 33u)
        return;
    last_draw = fm1_ms;
    g_begin();
    ui_draw();
    g_flush();
}
#endif

/* the splash (v0.9, after Stephen's drawing): a studio's panels in green, red and yellow, drawn in code (no picture
 * stored). BENCH, the version and the credit are live text. Integers only (the main loop) */
#define SP_G RGB(0x6D, 0xB4, 0x4A)
#define SP_R RGB(0xFF, 0x2A, 0x1A)
#define SP_Y RGB(0xF2, 0xE6, 0x4A)
static void sp_ring2(int32_t x, int32_t y, int32_t r, uint16_t c) { g_ring(x, y, r, c); g_ring(x, y, r - 1, c); }
static void sp_wave(int32_t x0, int32_t y0, uint32_t kind)   /* 43 px: 0 sine, 1 triangle, 2 square */
{
    static const int8_t S16[16] = {0, 2, 3, 4, 4, 4, 3, 2, 0, -2, -3, -4, -4, -4, -3, -2};   /* 4 x sin, 16 steps */
    int32_t i, px = x0, py = y0;
    for (i = 0; i <= 43; i++) {
        int32_t y;
        if (kind == 0u)
            y = y0 - S16[i % 16];
        else if (kind == 1u) {
            int32_t ph = i % 14;
            y = y0 + (ph < 7 ? ph : 14 - ph) * 6 / 7 - 3;
        } else
            y = y0 + ((i / 7) & 1 ? -3 : 3);
        if (kind == 2u && i && ((i / 7) & 1) != (((i - 1) / 7) & 1))
            g_line(x0 + i, y0 - 3, x0 + i, y0 + 3, SP_Y);
        g_line(px, py, x0 + i, y, SP_Y);
        g_line(px, py + 1, x0 + i, y + 1, SP_Y);
        px = x0 + i;
        py = y;
    }
}
static void bench_splash(void)
{
    int32_t i;
    g_clear(RGB(0, 0, 0));                              /* (the splash keeps its own colours, whatever the theme) */
    g_box(17, 48, 206, 174, 2, SP_G);                   /* the frame and its panels */
    g_fill(119, 48, 2, 174, SP_G);
    g_fill(17, 92, 103, 2, SP_G);
    g_fill(120, 133, 103, 2, SP_G);
    g_fill(17, 177, 206, 2, SP_G);
    g_disc(30, 57, 3, SP_R);                            /* top left: a dot, three bars, a ring, six knobs */
    for (i = 0; i < 3; i++)
        g_fill(24 + i * 5, 67, 2, 13, SP_R);
    sp_ring2(53, 69, 13, SP_G);
    for (i = 0; i < 6; i++)
        g_disc(75 + (i % 3) * 15, 57 + (i / 3) * 16, 3, SP_G);
    g_disc(135, 57, 3, SP_G);                           /* top right: the big dial */
    g_fill(128, 75, 15, 2, SP_G);
    sp_ring2(176, 92, 27, SP_R);
    sp_ring2(176, 92, 15, SP_G);
    g_disc(176, 92, 6, SP_G);
    g_disc(135, 118, 3, SP_G);
    g_disc(30, 104, 3, SP_G);                           /* middle left: lines, the second dial, a red lamp */
    g_fill(98, 104, 17, 2, SP_R);
    for (i = 0; i < 3; i++)
        g_fill(24, 124 + i * 7, 17, 2, SP_G);
    sp_ring2(74, 139, 27, SP_G);
    sp_ring2(74, 139, 14, SP_R);
    g_disc(74, 139, 6, SP_G);
    g_disc(30, 162, 7, SP_R);
    g_disc(132, 144, 3, SP_R);                          /* middle right: a big knob, six jacks */
    g_disc(154, 155, 13, SP_G);
    for (i = 0; i < 6; i++)
        sp_ring2(177 + (i % 3) * 15, 145 + (i / 3) * 15, 4, SP_G);
    for (i = 0; i < 6; i++)                             /* bottom left: knobs, two LEDs, a meter */
        g_disc(30 + i * 15, 186, 3, SP_G);
    for (i = 0; i < 3; i++)
        g_disc(30 + i * 15, 200, 3, SP_G);
    g_disc(30, 212, 1, SP_R);
    g_disc(45, 212, 1, SP_G);
    g_box(74, 196, 34, 19, 1, SP_G);
    g_box(75, 197, 32, 17, 1, SP_G);
    for (i = -10; i <= 10; i++) {                       /* the meter's arc */
        int32_t y = 210 - (100 - i * i) * 8 / 100;
        g_fill(91 + i, y, 1, 2, SP_R);
    }
    for (i = 0; i < 3; i++) {                           /* bottom right: lamps, knobs, and the three waves */
        g_disc(132 + i * 15, 186, 3, SP_R);
        g_disc(132 + i * 15, 200, 3, SP_G);
    }
    g_disc(132, 212, 1, SP_G);
    g_disc(147, 212, 1, SP_G);
    sp_wave(173, 186, 0);
    sp_wave(173, 198, 1);
    sp_wave(173, 210, 2);
    g_text_s(&BF_VT20, 17, 7, "BENCH", RGB(0xFF, 0xFF, 0xFF), 3);   /* the live text */
    g_text(&BF_VT15, 140, 9, "AN ELECTRONIC", SP_Y);
    g_text(&BF_VT15, 140, 24, "MUSIC STUDIO", SP_Y);
    g_text(&BF_VT15, 19, 224, FELUCCA_VERSION, RGB(0xFF, 0xFF, 0xFF));
    g_text_r(&BF_VT15, 222, 224, "qu.one/r0dian", RGB(0xFF, 0xFF, 0xFF));
}
