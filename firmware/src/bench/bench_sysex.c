/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the M-VAVE FM-1. Copyright (C) 2026 Stephen (BENCH).
 * bench_sysex.c (v0.9): patches to and from a computer over USB MIDI (SysEx). Included by bench_ui.c.
 * A message (bytes between F0 and F7, all 7-bit):
 *   7D 42 4E 01 part parts slot name[10] data... sum      a patch, in 1..6 parts (700 patch bytes a part at most)
 *   7D 42 4E 02 slot                                      ask the FM-1 for a patch: slot 0..63, or 127 = the one playing
 * 7D is the manufacturer id for non-commercial use; 42 4E = "BN". slot: project x 8 + patch (127: the patch playing).
 * data: the patch's bytes (patch_pack) 8-to-7: each 7 bytes as one byte of their top bits, then their 7 low halves.
 * sum: the data bytes added up, & 7F. Any tool that saves and sends SysEx files (.syx) keeps patches this way, e.g.
 * MIDI-OX on Windows or SysEx Librarian on a Mac; BENCH LIBRARIAN (a web page) does it too.
 * A patch that arrives asks first (SEL loads it as the patch playing, stopped; SAVE then keeps it where you like).
 * v0.11, a whole backup back in one go:
 *   7D 42 4E 02 64 / 65                                   ask for the names record / the settings record (sent as 01, slot 64 / 65)
 *   7D 42 4E 03 n                                         a restore of n patches begins: the FM-1 asks (SEL), answers 04 1 / 04 0
 *   (then 01 messages: each patch straight into its slot (0..63); slot 64: the names, 65: the settings)
 *   7D 42 4E 05 slot ok                                   the FM-1: that record is kept (ok 1) or not (0)
 *   7D 42 4E 06                                           the restore ends (15 s of silence ends it too) */
#define SX_PART 700u
#define SX_MSG (17u + (SX_PART + 6u) / 7u * 8u + 2u)
static uint8_t rx_buf[PB_MAX] BENCH_POOL;
static uint32_t rx_len, rx_part, rx_parts;
static char rx_name[NAME_N + 1];
static uint8_t sx_msg[SX_MSG + 2] BENCH_POOL;

static uint32_t sx_pack7(const uint8_t *s, uint32_t n, uint8_t *d)   /* 8-to-7; returns the bytes written */
{
    uint32_t i, k, o = 0;
    for (i = 0; i < n; i += 7u) {
        uint8_t top = 0;
        for (k = 0; k < 7u && i + k < n; k++)
            top |= (uint8_t)((s[i + k] >> 7) << k);
        d[o++] = top;
        for (k = 0; k < 7u && i + k < n; k++)
            d[o++] = s[i + k] & 0x7Fu;
    }
    return o;
}
static uint32_t sx_unpack7(const uint8_t *s, uint32_t n, uint8_t *d, uint32_t max)
{
    uint32_t i = 0, o = 0, k;
    while (i < n) {
        uint8_t top = s[i++];
        for (k = 0; k < 7u && i < n; k++, i++) {
            if (o >= max)
                return 0;
            d[o++] = (uint8_t)(s[i] | ((top >> k) & 1u) << 7);
        }
    }
    return o;
}

#ifdef BENCH_HOST
static uint8_t host_sx_out[16384];
static uint32_t host_sx_n;
static int sx_wire(const uint8_t *p, uint32_t n)
{
    if (host_sx_n + n <= sizeof host_sx_out) {
        memcpy(host_sx_out + host_sx_n, p, n);
        host_sx_n += n;
    }
    return 0;
}
#else
static int sx_wire(const uint8_t *p, uint32_t n) { return ota_wire_send(p, n); }
#endif

/* one patch (len bytes in b) out as SysEx, named nm, from slot */
static int sx_send_patch(const uint8_t *b, uint32_t len, uint32_t slot, const char *nm)
{
    uint32_t parts = (len + SX_PART - 1u) / SX_PART, p, i;
    for (p = 0; p < parts; p++) {
        uint32_t at = p * SX_PART, n = len - at < SX_PART ? len - at : SX_PART, m = 0, e, sum = 0;
        sx_msg[m++] = 0xF0;
        sx_msg[m++] = 0x7D;
        sx_msg[m++] = 0x42;
        sx_msg[m++] = 0x4E;
        sx_msg[m++] = 0x01;
        sx_msg[m++] = (uint8_t)p;
        sx_msg[m++] = (uint8_t)parts;
        sx_msg[m++] = (uint8_t)(slot & 0x7Fu);
        for (i = 0; i < NAME_N; i++) {                  /* (the name in every part: v0.11 fix, it was in the first only) */
            const char *q = nm;
            uint32_t k;
            char c = ' ';
            for (k = 0; q && q[k] && k < i; k++)
                ;
            if (q && k == i && q[k])
                c = q[k];
            sx_msg[m++] = (uint8_t)(c & 0x7F);
        }
        e = sx_pack7(b + at, n, sx_msg + m);
        for (i = 0; i < e; i++)
            sum += sx_msg[m + i];
        m += e;
        sx_msg[m++] = (uint8_t)(sum & 0x7Fu);
        sx_msg[m++] = 0xF7;
        if (sx_wire(sx_msg, m))
            return -1;
    }
    return 0;
}

/* FX on SAVE: the patch in the selected slot (or the one playing, if the slot is empty) */
static void sysex_send_slot(void)
{
    uint32_t id = ui.sproj * 8u + ui.spat, len = 0, slot = id;
    const char *nm = pat_name[id < 64u ? id : 0u];
    if (ui.sproj == WERK_P) {
        toast("WERK: LOAD IT, THEN SEND IT");
        return;
    }
    if (!pat_saved(id) || bs_read(id, pb_buf, &len)) {
        len = patch_pack(pb_buf, PB_MAX);
        slot = 127u;
        nm = "PLAYING";
    }
    if (!len) {
        toast("NOTHING TO SEND");
        return;
    }
    toast(sx_send_patch(pb_buf, len, slot, nm) ? "USB: NOBODY LISTENING" : "SENT OVER USB");
}

/* v0.11: the restore (a whole backup into the slots) */
static struct { uint8_t on, asked, n; uint8_t got; uint32_t ms; } rs;
static void sx_small(uint8_t cmd, uint8_t a, uint8_t b, int two)
{
    uint8_t m[8] = {0xF0, 0x7D, 0x42, 0x4E, cmd, a, b, 0xF7};
    if (!two) {
        m[6] = 0xF7;
        sx_wire(m, 7u);
    } else {
        sx_wire(m, 8u);
    }
}
static void rs_answer(int yes)                          /* the card: SEL (yes) or anything else */
{
    ui.rx = 0;
    rs.asked = 0;
    if (yes) {
        rs.on = 1;
        rs.got = 0;
        rs.ms = fm1_ms;
        eng_play = 0;                                   /* (writing the flash stalls the audio: stopped is quiet) */
        ui.rx = 3;                                      /* the progress card */
    }
    sx_small(0x04, yes ? 1u : 0u, 0, 0);
}
static void rs_end(void)
{
    static char b[32];                                  /* (the toast keeps a pointer to it) */
    if (!rs.on)
        return;
    rs.on = 0;
    ui.rx = 0;
    if (names_dirty && names_save() == 0)
        names_dirty = 0;
    g_put(g_put(g_int(g_put(b, "RESTORED "), rs.got), " PATCHES"), "");
    toast(rs.got ? b : "NOTHING RESTORED");
    if (ui.lastslot < 64u && pat_saved(ui.lastslot)) {  /* the * on HOME: against the slot as it is now */
        uint32_t len, nl = patch_pack(pb_buf, PB_MAX);
        uint16_t c = bs_crc(pb_buf, nl);
        if (bs_read(ui.lastslot, pb_buf, &len) == 0)
            ui.slot_crc = bs_crc(pb_buf, len);
        ui.pdirty = ui.slot_crc != c;
    }
}
static void rs_record(uint32_t slot)                    /* a record arrived during a restore: into its place */
{
    int ok = 0;
    uint32_t i;
    rs.ms = fm1_ms;
    if (slot < 64u && rx_len >= 4u && rx_buf[0] == 'B' && (rx_buf[1] == '8' || rx_buf[1] == '9')) {
        ok = bs_write(slot, rx_buf, rx_len) == 0;
        if (ok) {
            for (i = 0; i <= NAME_N; i++)
                pat_name[slot][i] = rx_name[i];
            names_dirty = 1;
        }
    } else if (slot == BS_NAMES && rx_len == 72u * NAME_N) {
        ok = bs_write(BS_NAMES, rx_buf, rx_len) == 0;
        if (ok) {
            names_load();
            names_dirty = 0;
        }
    } else if (slot == BS_SETTINGS && rx_len >= 12u && rx_buf[0] == 'S') {
        ok = bs_write(BS_SETTINGS, rx_buf, rx_len) == 0;
        if (ok)
            settings_load();
    }
    rs.got = (uint8_t)(rs.got + (ok && slot < 64u ? 1 : 0));   /* (the patches: the card counts those) */
    sx_small(0x05, (uint8_t)slot, ok ? 1u : 0u, 1);
}

/* one SysEx frame from the computer (main loop): 1 if it was BENCH's */
static int sysex_frame(const uint8_t *f, uint32_t n)
{
    if (n < 4u || f[0] != 0x7Du || f[1] != 0x42u || f[2] != 0x4Eu)
        return 0;
    if (f[3] == 0x02u && n >= 5u) {                                /* a request: send that slot, or the patch playing */
        uint32_t slot = f[4], len = 0;
        if (slot == BS_NAMES || slot == BS_SETTINGS) {  /* v0.11: the names and the settings, for a backup */
            if (slot == BS_SETTINGS && ui.set_dirty)
                settings_save();
            if (slot == BS_NAMES && names_dirty && names_save() == 0)
                names_dirty = 0;
            if (bs_read(slot, pb_buf, &len) == 0)
                sx_send_patch(pb_buf, len, slot, slot == BS_NAMES ? "NAMES" : "SETTINGS");
            else
                sx_small(0x05, (uint8_t)slot, 0, 1);    /* (none kept yet) */
            return 1;
        }
        if (slot < 64u && pat_saved(slot) && bs_read(slot, pb_buf, &len) == 0)
            sx_send_patch(pb_buf, len, slot, pat_name[slot]);
        else if ((len = patch_pack(pb_buf, PB_MAX)) != 0)
            sx_send_patch(pb_buf, len, 127u, "PLAYING");
        return 1;
    }
    if (f[3] == 0x03u && n >= 5u) {                     /* v0.11: a restore begins: ask first */
        rs.n = f[4];
        rs.asked = 1;
        rs.on = 0;
        ui.rx = 2;
        ui.rx_ms = fm1_ms;
        return 1;
    }
    if (f[3] == 0x06u) {                                /* the restore ends */
        rs_end();
        return 1;
    }
    if (f[3] == 0x01u && n >= 18u) {                    /* a patch, part by part */
        uint32_t part = f[4], parts = f[5], i, sum = 0, d;
        const uint8_t *data = f + 17;
        uint32_t dn = n - 18u;
        for (i = 0; i < dn; i++)
            sum += data[i];
        if ((sum & 0x7Fu) != f[n - 1u] || !parts || parts > 6u || part >= parts) {
            toast("USB: A BROKEN PATCH");
            rx_part = rx_parts = 0;
            return 1;
        }
        if (part == 0u) {
            rx_len = 0;
            rx_parts = parts;
            for (i = 0; i < NAME_N; i++)
                rx_name[i] = (char)(f[7 + i] >= 32u && f[7 + i] < 127u ? f[7 + i] : ' ');
            rx_name[NAME_N] = 0;
            for (i = NAME_N; i > 0u && rx_name[i - 1u] == ' '; i--)
                rx_name[i - 1u] = 0;
        } else if (part != rx_part || parts != rx_parts) {
            rx_part = rx_parts = 0;                     /* (a part missing: start again) */
            return 1;
        }
        d = sx_unpack7(data, dn, rx_buf + rx_len, PB_MAX - rx_len);
        rx_len += d;
        rx_part = part + 1u;
        if (rx_part == rx_parts) {
            rx_part = rx_parts = 0;
            if (rs.on) {                                /* v0.11: a restore: straight into its slot */
                rs_record(f[6]);
                return 1;
            }
            if (f[6] == BS_NAMES || f[6] == BS_SETTINGS) {
                toast("USB: SETTINGS COME BACK WITH A RESTORE");
                return 1;
            }
            if (rx_len >= 4u && rx_buf[0] == 'B' && (rx_buf[1] == '8' || rx_buf[1] == '9')) {
                ui.rx = 1;                              /* the card: SEL loads it */
                ui.rx_ms = fm1_ms;
            } else {
                toast("USB: NOT A BENCH PATCH");
            }
        }
        return 1;
    }
    return 1;
}

static void rx_load(void)                               /* SEL on the card: the patch from USB is the one playing */
{
    ui.rx = 0;
    if (patch_unpack(rx_buf, rx_len)) {
        toast("COULD NOT LOAD IT");
        return;
    }
    undo_len = 0;
    ui.cur = 2;
    ui.hsel = 0;
    if (ui.page == PG_DEV)
        ui.page = PG_HOME;
    slot_mark(0xFF);
    toast("LOADED · SAVE KEEPS IT");
}

static void draw_rx(void)
{
    int32_t x = 14, y = 70, w = 212, h = 74;
    char b[40];
    g_fill(x, y, w, h, C_INK);
    g_box(x, y, w, h, 1, C_SIGNAL);
    if (ui.rx == 2u) {                                  /* v0.11: a restore asks */
        g_text(&BF_SS8, x + 6, y + 6, "RESTORE A BACKUP OVER USB", C_SIGNAL);
        g_put(g_put(g_int(b, rs.n), " PATCHES"), " INTO THEIR SLOTS");
        g_text(&BF_VT20, x + 6, y + 20, b, C_WHITE);
        g_text(&BF_SS8, x + 6, y + 44, "REPLACES WHAT IS IN THOSE SLOTS", C_GREY);
        g_text(&BF_SS8, x + 6, y + h - 12, "SEL = RESTORE", C_CREAM);
        g_text_r(&BF_SS8, x + w - 6, y + h - 12, "HOME = NO", C_GREY);
        return;
    }
    if (ui.rx == 3u) {                                  /* restoring */
        g_text(&BF_SS8, x + 6, y + 6, "RESTORING · KEEP USB IN", C_SIGNAL);
        g_put(g_int(g_put(g_int(b, rs.got), " / "), rs.n), "");
        g_text(&BF_VT20, x + 6, y + 22, b, C_WHITE);
        g_text(&BF_SS8, x + 6, y + h - 12, "THE LIBRARIAN SAYS WHEN IT IS DONE", C_GREY);
        return;
    }
    g_text(&BF_SS8, x + 6, y + 6, "A PATCH CAME OVER USB", C_SIGNAL);
    g_text(&BF_VT20, x + 6, y + 20, rx_name[0] ? rx_name : "NO NAME", C_WHITE);
    g_put(g_int(b, (int32_t)rx_len), " BYTES · LOADS STOPPED");
    g_text(&BF_SS8, x + 6, y + 44, b, C_GREY);
    g_text(&BF_SS8, x + 6, y + h - 12, "SEL = LOAD IT", C_CREAM);
    g_text_r(&BF_SS8, x + w - 6, y + h - 12, "HOME = NO", C_GREY);
}
