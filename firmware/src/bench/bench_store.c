/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the M-VAVE FM-1. Copyright (C) 2026 Stephen (BENCH).
 * bench_store.c: patches packed into bytes (saving, loading, the randomizer's undo), and BENCH's flash store.
 *
 * The store: 73 sectors of 4 KiB in the data region (0x97000 .. 0xDFFFF), which the update loader never erases. A
 * sector holds one record: a 40-byte header (magic, id, sequence number, length, CRCs, name) and the data from offset
 * 256. Saving takes a free sector, erases it, writes the data, then the header (the commit), and reads it back; the old
 * record of that id is left as it was and loses to the newer sequence number at the next scan. So a power cut at any
 * moment leaves the old patch or the new one, never a broken one. Records: 64 patches (8 projects x 8), the names
 * (id 64) and the settings (id 65). Sectors holding anything else (another firmware's data) count as free.
 * Needs st_read / st_erase / st_prog (storage_hw.c; the host preview has its own on a RAM image). */

/* ---------------------------------------------------------------- patch <-> bytes */
#define PB_MAX 3840u
static uint8_t pb_buf[PB_MAX] BENCH_POOL;       /* save / load */
static uint8_t undo_buf[PB_MAX] BENCH_POOL;     /* the state before the last randomize */
static uint32_t undo_len;

static uint8_t *pb_u32(uint8_t *b, uint32_t v)
{
    b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); b[2] = (uint8_t)(v >> 16); b[3] = (uint8_t)(v >> 24);
    return b + 4;
}
static uint32_t pb_rd32(const uint8_t *b) { return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24; }

/* 'B' '9' (v0.9; '8' still loads: see patch_unpack), the device count, the cable count; per device: slot, type, num, npar, p[] (4 bytes each), ninputs, amounts
 * (1 byte each), the steps (64 bytes, sequencers only); per cable 4 bytes. Returns the length, 0 if it doesn't fit */
static uint32_t patch_pack(uint8_t *b, uint32_t max)
{
    uint8_t *p = b, *end = b + max;
    uint32_t i, k, nd = 0, c;
    for (i = 1; i < MAXDEV; i++)
        nd += devs[i].used;
    if (max < 4u)
        return 0;
    *p++ = 'B';
    *p++ = '9';
    *p++ = (uint8_t)nd;
    *p++ = (uint8_t)ncab;
    for (i = 1; i < MAXDEV; i++) {
        const bdev_t *d = &devs[i];
        const type_t *t;
        uint32_t ni;
        if (!d->used)
            continue;
        t = &TYPES[d->type];
        ni = in_total(t);
        if (p + 5u + 4u * t->npar + ni + (has_steps(d->type) ? 64u : 0u) > end)
            return 0;
        *p++ = (uint8_t)i;
        *p++ = d->type;
        *p++ = d->num;
        *p++ = t->npar;
        for (k = 0; k < t->npar; k++)
            p = pb_u32(p, (uint32_t)d->p[k]);
        *p++ = (uint8_t)ni;
        for (k = 0; k < ni; k++)
            *p++ = (uint8_t)(int8_t)d->amt[k];
        if (has_steps(d->type))
            for (k = 0; k < 32u; k++) {
                int16_t v = d->step[k >> 4][k & 15u];
                *p++ = (uint8_t)v;
                *p++ = (uint8_t)((uint16_t)v >> 8);
            }
    }
    for (c = 0; c < ncab; c++) {
        if (p + 4u > end)
            return 0;
        *p++ = (uint8_t)cabs[c].sd;
        *p++ = (uint8_t)cabs[c].so;
        *p++ = (uint8_t)cabs[c].dd;
        *p++ = (uint8_t)cabs[c].di;
    }
    if (nlocks && p + 3u <= end) {                      /* v0.11: the recorded knobs ('R', a count, 8 bytes each; what */
        uint8_t *cnt;                                   /* doesn't fit stays out). Older BENCH reads past them */
        uint32_t n = 0;
        *p++ = 'R';
        cnt = p;
        p += 2;
        for (c = 0; c < nlocks && p + 8u <= end; c++, n++) {
            *p++ = locks[c].dev;
            *p++ = locks[c].par;
            *p++ = locks[c].seq;
            *p++ = locks[c].step;
            p = pb_u32(p, (uint32_t)locks[c].val);
        }
        cnt[0] = (uint8_t)n;
        cnt[1] = (uint8_t)(n >> 8);
    }
    if (p + 3u + ncab <= end) {                         /* v0.12: each cable's own amount ('C', a count, one byte each, in */
        *p++ = 'C';                                     /* the cables' order). Older BENCH: the input's amount */
        *p++ = (uint8_t)ncab;
        *p++ = (uint8_t)(ncab >> 8);
        for (c = 0; c < ncab; c++)
            *p++ = (uint8_t)cabs[c].am;
    }
    return (uint32_t)(p - b);
}

/* a v0.8 TIME: MS mode had a time per step, RATIO mode quarters of BASE. v0.9 has one RATE and a ratio per step */
static void time_from_v08(bdev_t *d)
{
    uint32_t i;
    if (d->p[2] == 1) {                                 /* RATIO: the same */
        d->p[TP_RATE] = d->p[3] * 100;
    } else {                                            /* MS: the first step's time is the rate, the others ratios of it */
        int32_t b = d->step[0][0] < 10 ? 10 : d->step[0][0];
        d->p[TP_RATE] = b * 100;
        for (i = 0; i < 16u; i++) {
            int32_t r = (d->step[0][i] * 4 + b / 2) / b;
            d->step[1][i] = (int16_t)(r < 1 ? 1 : r > 16 ? 16 : r);
        }
    }
    d->p[TP_RATE] = d->p[TP_RATE] < 1000 ? 1000 : d->p[TP_RATE] > 400000 ? 400000 : d->p[TP_RATE];
    d->p[2] = 0;                                        /* shown in MS, as it was */
}

/* the patch from bytes: checked as it goes (a bad record never makes a bad patch: what doesn't fit is left out). The
 * sequencers come back stopped */
static int patch_unpack(const uint8_t *b, uint32_t len)
{
    const uint8_t *p = b, *end = b + len;
    uint32_t nd, nc, i, k, v8, nsaved;
    int8_t cmap[256];                                   /* v0.12: a saved cable's place among the cables made */
    if (len < 4u || p[0] != 'B' || (p[1] != '8' && p[1] != '9'))
        return -1;
    v8 = p[1] == '8';                                   /* v0.8: the OUTPUT had 2 inputs (its knob inputs move up 2) */
    nd = p[2];
    nc = p[3];
    p += 4;
    eng_play = 0;
    patch_reset_devs();                                 /* (the SCOPE and the OUTPUT, nothing else) */
    for (i = 0; i < nd; i++) {
        uint32_t slot, type, num, np, ni;
        int di;
        if (p + 4u > end)
            break;
        slot = p[0];
        type = p[1];
        num = p[2];
        np = p[3];
        p += 4;
        if (p + 4u * np + 1u > end)
            break;
        di = -1;
        if (type < T_COUNT && type != T_SCOPE && slot < MAXDEV) {
            if (type == T_OUT)
                di = slot == D_OUT ? (int)D_OUT : -1;
            else if (slot >= 2u)
                di = dev_add_at(slot, type, num);
        }
        for (k = 0; k < np; k++, p += 4)
            if (di >= 0 && k < TYPES[type].npar) {
                const par_t *pp = &TYPES[type].par[k];
                int32_t v = (int32_t)pb_rd32(p);
                devs[di].p[k] = v < pp->min ? pp->min : v > pp->max ? pp->max : v;
            }
        ni = *p++;
        if (p + ni > end)
            break;
        for (k = 0; k < ni; k++, p++) {
            uint32_t kk = v8 && type == T_OUT && k >= 2u ? k + 2u : k;
            if (di >= 0 && kk < MAXIN) {
                int32_t a = (int8_t)*p;
                devs[di].amt[kk] = (int16_t)(a < -100 ? -100 : a > 100 ? 100 : a);
            }
        }
        if (type < T_COUNT && has_steps(type)) {
            if (p + 64u > end)
                break;
            for (k = 0; k < 32u; k++, p += 2)
                if (di >= 0)
                    devs[di].step[k >> 4][k & 15u] = (int16_t)((uint16_t)p[0] | (uint16_t)p[1] << 8);
        }
        if (di >= 0 && type == T_TIME && np < 5u)
            time_from_v08(&devs[di]);
    }
    nsaved = nc;
    for (i = 0; i < 256u; i++)
        cmap[i] = -1;
    for (i = 0; i < nc && p + 4u <= end; i++, p += 4) {
        int sd = (int8_t)p[0], so = (int8_t)p[1], dd = (int8_t)p[2], dj = (int8_t)p[3];
        if (v8 && dd == (int)D_OUT && dj >= 2)
            dj += 2;
        if (sd < 0 || dd < 0 || sd >= MAXDEV || dd >= MAXDEV || !devs[sd].used || !devs[dd].used)
            continue;
        if (so < 0 || so >= TYPES[devs[sd].type].nout || dj < 0 || dj >= (int)in_total(&TYPES[devs[dd].type]))
            continue;
        if (!cab_exists(sd, so, dd, dj, -1))
            cmap[i] = (int8_t)cab_add(sd, so, dd, dj);
    }
    if (p + 3u <= end && p[0] == 'R') {                 /* v0.11: the recorded knobs */
        uint32_t n = (uint32_t)p[1] | (uint32_t)p[2] << 8;
        p += 3;
        for (i = 0; i < n && p + 8u <= end; i++, p += 8) {
            uint32_t dv = p[0], pa = p[1], sq = p[2], stp = p[3];
            if (dv < MAXDEV && sq < MAXDEV && devs[dv].used && devs[sq].used && is_seq(devs[sq].type) && stp < 16u &&
                pa < TYPES[devs[dv].type].npar) {
                const par_t *pp = &TYPES[devs[dv].type].par[pa];
                int32_t v = (int32_t)pb_rd32(p + 4);
                lock_set(dv, pa, sq, stp, v < pp->min ? pp->min : v > pp->max ? pp->max : v);
            }
        }
    }
    if (p + 3u <= end && p[0] == 'C') {                 /* v0.12: the cables' own amounts (their order as saved) */
        uint32_t n = (uint32_t)p[1] | (uint32_t)p[2] << 8;
        p += 3;
        if (n == nsaved)
            for (i = 0; i < n && p < end; i++, p++)
                if (cmap[i] >= 0) {
                    int32_t a = (int8_t)*p;
                    cabs[(uint8_t)cmap[i]].am = (int8_t)(a < -100 ? -100 : a > 100 ? 100 : a);
                }
    }
    route_build();
    return 0;
}

/* ---------------------------------------------------------------- the flash store */
#define BS_NSEC 73u
#define BS_BASE 0x97000u
#define BS_MAGIC 0x38484342u                    /* "BCH8" */
#define BS_DATA 256u
#define BS_NAMES 64u                            /* the record of the projects' and patches' names */
#define BS_SETTINGS 65u
#define BS_LAST 66u                             /* v0.10: the patch as it was left ('L', its slot, the patch) */
#define BS_NID 67u
#define BS_NONE 0xFFu
#define NAME_N 10u
typedef struct {
    uint32_t magic, id, seq, len;
    uint16_t crc, hcrc;
    char name[12];
    uint32_t rsv[2];
} bs_hdr_t;
typedef char bs_hdr_ok[sizeof(bs_hdr_t) == 40u ? 1 : -1];

static uint8_t bs_sec[BS_NID];                  /* the sector of each record */
static uint8_t bs_live[BS_NSEC];
static uint32_t bs_seq, bs_next;
static uint8_t bs_ok;                           /* the store is usable (a known flash chip) */
static char proj_name[8][NAME_N + 1] BENCH_POOL, pat_name[64][NAME_N + 1] BENCH_POOL;

static uint16_t bs_crc(const uint8_t *b, uint32_t n)   /* CRC-16/CCITT */
{
    uint32_t c = 0xFFFFu, i, k;
    for (i = 0; i < n; i++) {
        c ^= (uint32_t)b[i] << 8;
        for (k = 0; k < 8u; k++)
            c = c & 0x8000u ? (c << 1) ^ 0x1021u : c << 1;
    }
    return (uint16_t)c;
}
static uint32_t bs_addr(uint32_t s) { return BS_BASE + s * 0x1000u; }
static uint16_t bs_hcrc(const bs_hdr_t *h)
{
    bs_hdr_t t = *h;
    t.hcrc = 0;
    return bs_crc((const uint8_t *)&t, sizeof t);
}

static void names_default(void)
{
    uint32_t i;
    for (i = 0; i < 8u; i++)
        g_put(g_int(g_put(proj_name[i], "PROJECT "), (int32_t)i + 1), "");
    for (i = 0; i < 64u; i++)
        g_put(g_int(g_put(pat_name[i], "PATCH "), (int32_t)(i % 8u) + 1), "");
}

static void bs_scan(void)
{
    uint32_t s, i;
    uint32_t seqs[BS_NID];
    for (i = 0; i < BS_NID; i++) {
        bs_sec[i] = BS_NONE;
        seqs[i] = 0;
    }
    bs_seq = 1;
    for (s = 0; s < BS_NSEC; s++) {
        bs_hdr_t h;
        bs_live[s] = 0;
        if (!bs_ok || st_read(bs_addr(s), &h, sizeof h))
            continue;
        if (h.magic != BS_MAGIC || h.id >= BS_NID || h.len > PB_MAX || h.hcrc != bs_hcrc(&h))
            continue;
        if (h.seq >= bs_seq)
            bs_seq = h.seq + 1u;
        if (bs_sec[h.id] != BS_NONE) {
            if (h.seq < seqs[h.id])
                continue;                       /* an older copy: free */
            bs_live[bs_sec[h.id]] = 0;
        }
        bs_sec[h.id] = (uint8_t)s;
        seqs[h.id] = h.seq;
        bs_live[s] = 1;
    }
}

static int bs_read(uint32_t id, uint8_t *b, uint32_t *len)
{
    bs_hdr_t h;
    if (!bs_ok || id >= BS_NID || bs_sec[id] == BS_NONE)
        return -1;
    if (st_read(bs_addr(bs_sec[id]), &h, sizeof h) || h.magic != BS_MAGIC || h.id != id || h.len > PB_MAX)
        return -2;
    if (st_read(bs_addr(bs_sec[id]) + BS_DATA, b, h.len) || bs_crc(b, h.len) != h.crc)
        return -3;
    *len = h.len;
    return 0;
}

static int bs_write(uint32_t id, const uint8_t *b, uint32_t len)
{
    bs_hdr_t h, chk;
    uint32_t k, s = BS_NSEC;
    if (!bs_ok || id >= BS_NID || len > PB_MAX)
        return -1;
    for (k = 0; k < BS_NSEC; k++) {             /* a free sector, the search going round (spreads the wear) */
        uint32_t t = (bs_next + k) % BS_NSEC;
        if (!bs_live[t]) {
            s = t;
            break;
        }
    }
    if (s >= BS_NSEC)
        return -2;
    bs_next = (s + 1u) % BS_NSEC;
    for (k = 0; k < sizeof h; k++)
        ((uint8_t *)&h)[k] = 0;
    h.magic = BS_MAGIC;
    h.id = id;
    h.seq = bs_seq++;
    h.len = len;
    h.crc = bs_crc(b, len);
    h.hcrc = bs_hcrc(&h);
    if (st_erase(bs_addr(s)))
        return -3;
    if (len && st_prog(bs_addr(s) + BS_DATA, b, len))
        return -4;
    if (st_prog(bs_addr(s), &h, sizeof h))      /* the header last: the commit */
        return -5;
    if (st_read(bs_addr(s), &chk, sizeof chk) || chk.hcrc != h.hcrc || chk.seq != h.seq)
        return -6;
    if (bs_sec[id] != BS_NONE)
        bs_live[bs_sec[id]] = 0;                /* (the old copy stays until its sector is reused: it loses on seq) */
    bs_sec[id] = (uint8_t)s;
    bs_live[s] = 1;
    return 0;
}

/* the names: 8 project names and 64 patch names, NAME_N letters each */
static void names_load(void)
{
    uint32_t len, i, k;
    names_default();
    if (bs_read(BS_NAMES, pb_buf, &len) || len != 72u * NAME_N)
        return;
    for (i = 0; i < 72u; i++) {
        char *d = i < 8u ? proj_name[i] : pat_name[i - 8u];
        for (k = 0; k < NAME_N; k++) {
            char c = (char)pb_buf[i * NAME_N + k];
            d[k] = (c >= ' ' && c < 0x7F) ? c : ' ';
        }
        d[NAME_N] = 0;
        for (k = NAME_N; k > 0u && d[k - 1u] == ' '; k--)
            d[k - 1u] = 0;                      /* (trailing spaces off) */
    }
}
static int names_save(void)
{
    uint32_t i, k;
    for (i = 0; i < 72u; i++) {
        const char *s = i < 8u ? proj_name[i] : pat_name[i - 8u];
        uint32_t end = 0;
        for (k = 0; k < NAME_N; k++) {
            if (!end && !s[k])
                end = 1;
            pb_buf[i * NAME_N + k] = (uint8_t)(end ? ' ' : s[k]);
        }
    }
    return bs_write(BS_NAMES, pb_buf, 72u * NAME_N);
}
static int pat_saved(uint32_t id) { return id < 64u && bs_sec[id] != BS_NONE; }
