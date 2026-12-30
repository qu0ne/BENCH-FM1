/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the M-VAVE FM-1. Copyright (C) 2026 qu0ne (qu.one/r0dian).
 * web/bench_web.c: BENCH in the browser. The firmware's own BENCH code (engine, devices, store, pages, SysEx) compiled
 * to WebAssembly with no hardware: the page (docs/play/play.js) turns the knobs, presses the buttons and keys, feeds
 * MIDI, pulls the sound block by block and draws the 240 x 240 frame. The flash is 1 MiB in memory that the page keeps
 * in the browser. What is left out: USB (audio, the update protocol), the LCD and key drivers, MIDI clock out.
 * Built by web/build_web.sh (clang --target=wasm32, no C library: the firmware's own libc.c). */
#include <stdint.h>
#define BENCH_HOST 1
#ifndef FELUCCA_VERSION
#define FELUCCA_VERSION "v1.0.0"
#endif
#define RING_PUBLISH() ((void)0)
#define HALF_FRAMES 128u
#define FS 44118u
#define FS_F 44118.0f
#define SCOPE_N 240u
#define EXPORT(n) __attribute__((export_name(#n)))
#include "libc.c"
static void *memmove(void *d, const void *s, unsigned n)
{
    uint8_t *a = d;
    const uint8_t *b = s;
    if (a < b)
        while (n--)
            *a++ = *b++;
    else
        while (n--)
            a[n] = b[n];
    return d;
}
static volatile uint32_t fm1_ms, eng_us_last = 400, eng_halves;
static volatile uint8_t eng_overload, eng_run;
static volatile uint32_t scope_step = 1;
static void fm1_wdt_feed(void) { eng_halves++; }   /* (wait_blocks: no audio interrupt runs alongside here, so the
                                                       wait for it is over at once) */
/* the flash: 1 MiB of NOR in memory (erase to FF, program clears bits). The page saves it in the browser */
static uint8_t nor[0x100000];
static uint32_t nor_dirty;                       /* bumped on every erase / program: the page saves when it changes */
static int st_read(uint32_t off, void *dst, uint32_t n) { memcpy(dst, &nor[off], n); return 0; }
static int st_erase(uint32_t off) { memset(&nor[off & ~0xFFFu], 0xFF, 0x1000); nor_dirty++; return 0; }
static int st_prog(uint32_t off, const void *src, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++)
        nor[off + i] &= ((const uint8_t *)src)[i];
    nor_dirty++;
    return 0;
}
#include "bench/bench_fonts.h"
#include "bench/bench_gfx.c"
/* MIDI in: the ring the engine drains (bench_clock.c), filled by the page (Web MIDI) */
#define MQ 64u
static uint32_t midi_in_q[MQ];
static uint8_t midi_in_source[MQ];
static volatile uint32_t mi_w, mi_r;
static volatile uint8_t midi_in_overflow;
static void midi_out_event(uint32_t pkt) { (void)pkt; }
static uint8_t usb_quad_now(void) { return 0; }
static volatile uint32_t master_q12 = 2048;
#include "bench/bench_dsp.h"
#include "bench/bench_engine.c"
#include "bench/bench_store.c"
#include "bench/bench_ui.c"

/* ---- the panel */
static uint32_t in_buttons, in_notes, ev_press, ev_rel;
static int32_t enc_acc[7];
static uint8_t key_q[32];
static uint32_t key_n;
static uint32_t lights_lo, lights_hi;
static float out_l[HALF_FRAMES], out_r[HALF_FRAMES];
static float out_buf[2 * HALF_FRAMES];

EXPORT(bw_init) void bw_init(int fresh)             /* power-on (fresh: the flash was empty) */
{
    if (fresh)
        memset(nor, 0xFF, sizeof nor);
    bench_splash();
    patch_default();
    bs_ok = 1;
    bs_scan();
    settings_load();
    names_load();
    resume_load();
    theme_apply();
    eng_run = 1;
    g_force = 1;
}
EXPORT(bw_nor) uint8_t *bw_nor(void) { return nor; }
EXPORT(bw_nor_size) uint32_t bw_nor_size(void) { return sizeof nor; }
EXPORT(bw_nor_dirty) uint32_t bw_nor_dirty(void) { return nor_dirty; }
EXPORT(bw_fb) uint16_t *bw_fb(void) { return gfb; }
EXPORT(bw_audio) float *bw_audio(void) { return out_buf; }
EXPORT(bw_button) void bw_button(uint32_t id, int down)
{
    if (id > 13u)
        return;
    if (down && !(in_buttons >> id & 1u)) {
        in_buttons |= 1u << id;
        ev_press |= 1u << id;
    } else if (!down && (in_buttons >> id & 1u)) {
        in_buttons &= ~(1u << id);
        ev_rel |= 1u << id;
    }
}
EXPORT(bw_encoder) void bw_encoder(uint32_t n, int32_t clicks) { if (n < 7u) enc_acc[n] += clicks; }
EXPORT(bw_key) void bw_key(uint32_t n, int down)     /* the 27 keys, 0 = the lowest (F) */
{
    if (n > 26u)
        return;
    if (down && !(in_notes >> n & 1u)) {
        in_notes |= 1u << n;
        if (key_n < sizeof key_q)
            key_q[key_n++] = (uint8_t)n;
    } else if (!down)
        in_notes &= ~(1u << n);
}
EXPORT(bw_midi) void bw_midi(uint32_t status, uint32_t d1, uint32_t d2)   /* a MIDI message from Web MIDI */
{
    if (mi_w - mi_r >= MQ) {
        midi_in_overflow = 1;
        return;
    }
    midi_in_q[mi_w % MQ] = (status >> 4 & 0x0Fu) | (status & 0xFFu) << 8 | (d1 & 0x7Fu) << 16 | (d2 & 0x7Fu) << 24;
    midi_in_source[mi_w % MQ] = 1;
    mi_w++;
}
EXPORT(bw_master) void bw_master(uint32_t q12) { master_q12 = q12 > 4088u ? 4088u : q12; }

/* the main loop's pass (bench_ui.c ui_poll, without the hardware): input, holds, the lights; draws when asked */
EXPORT(bw_poll) void bw_poll(uint32_t ms, int draw)
{
    uint32_t k, p = ev_press, r = ev_rel;
    int32_t st[7];
    uint64_t want;
    fm1_ms = ms;
    for (k = 0; k < 7u; k++) {
        st[k] = enc_acc[k];
        enc_acc[k] = 0;
    }
    ev_press = ev_rel = 0;
    for (k = 0; k < key_n; k++)
        ui_keys(in_notes | 1u << key_q[k], key_q[k]);
    key_n = 0;
    ui_keys(in_notes, -1);
    ui_buttons(p, r);
    ui_knobs(st);
    ui_tick();
    if (ui.lights) {
        want = (uint64_t)(0x3FFFu & ~in_buttons);
        if (eng_play && (fm1_ms / 300u) & 1u)
            want &= ~(1ull << BTN_PLAY);
    } else {
        want = (uint64_t)in_buttons;
        if (eng_play)
            want |= 1ull << BTN_PLAY;
    }
    want &= ~3ull;
    if (keys_oct && (keys_oct * keys_oct == 1 || (fm1_ms / 250u) & 1u))
        want |= keys_oct > 0 ? 1ull << BTN_OCTP : 1ull << BTN_OCTM;
    want &= ~(1ull << BTN_REC);
    if (ui.rec && (!eng_play || (fm1_ms / 400u) & 1u))
        want |= 1ull << BTN_REC;
    want |= (uint64_t)in_notes << 14;
    if (xy_page())
        want |= 1ull << (14u + devs[ui.cur].vis[0]);
    lights_lo = (uint32_t)want;
    lights_hi = (uint32_t)(want >> 32);
    if (draw)
        ui_draw();
}
EXPORT(bw_lights_lo) uint32_t bw_lights_lo(void) { return lights_lo; }
EXPORT(bw_lights_hi) uint32_t bw_lights_hi(void) { return lights_hi; }

/* one block of sound (128 frames, interleaved L R in out_buf), as bench_audio.c's ISR: CHAOS listening renders in
 * place of the sound (silent); the scope gets a frame when the page has drawn the last one */
EXPORT(bw_render) uint32_t bw_render(uint32_t us_last)
{
    uint32_t i;
    float m = (float)master_q12 * (1.0f / 4096.0f) * 0.5f;
    eng_us_last = us_last;
    eng_halves++;
    if (!eng_run || eng_overload) {
        memset(out_buf, 0, sizeof out_buf);
        return 0;
    }
    if (aud_on) {
        if (eng_us_last > aud_us_max)
            aud_us_max = eng_us_last;
        aud_isr();
        memset(out_buf, 0, sizeof out_buf);
        return 1;
    }
    bench_render(out_l, out_r, HALF_FRAMES);
    for (i = 0; i < HALF_FRAMES; i++) {
        out_buf[2 * i] = out_l[i] * m;
        out_buf[2 * i + 1] = out_r[i] * m;
    }
    if (!ui.scope_ok || (eng_halves & 7u) == 0u) {
        const float *s = bench_scope_sig(out_l);
        for (i = 0; i < SCOPE_N; i++) {
            float a = s[i * HALF_FRAMES / SCOPE_N] * 3.0f, b = out_r[i * HALF_FRAMES / SCOPE_N] * 3.0f;
            a = a > 1.9f ? 1.9f : a < -1.9f ? -1.9f : a;
            b = b > 1.9f ? 1.9f : b < -1.9f ? -1.9f : b;
            ui.scope[i] = (int16_t)(a * 16384.0f);
            ui.scope_r[i] = (int16_t)(b * 16384.0f);
        }
        ui.scope_ok = 1;
    }
    return 2;
}
EXPORT(bw_overload) uint32_t bw_overload(void) { return eng_overload; }

/* SysEx, as from the BENCH Librarian over USB (bench_sysex.c): the page puts a message in sx_in, the answers come out of
 * host_sx_out */
static uint8_t sx_in[4096];
EXPORT(bw_sx_in) uint8_t *bw_sx_in(void) { return sx_in; }
EXPORT(bw_sx_frame) int bw_sx_frame(uint32_t n) { return n <= sizeof sx_in ? sysex_frame(sx_in, n) : 0; }
EXPORT(bw_sx_out) uint8_t *bw_sx_out(void) { return host_sx_out; }
EXPORT(bw_sx_out_n) uint32_t bw_sx_out_n(void) { return host_sx_n; }
EXPORT(bw_sx_out_clear) void bw_sx_out_clear(void) { host_sx_n = 0; }
