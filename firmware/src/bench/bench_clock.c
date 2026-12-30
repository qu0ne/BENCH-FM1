/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the M-VAVE FM-1. Copyright (C) 2026 Stephen (BENCH).
 * bench_clock.c: the clock BENCH shares with other gear (v0.9). Included by bench_engine.c; runs in the audio ISR.
 *  - MIDI IN (the TRS jack and USB): clock (24 a beat), Start, Continue, Stop. The ring (midi_queue.h) is drained here,
 *    once a block, so a clock is placed on the 2.9 ms block grid. A TIME set to SYNC MIDI follows the clocks.
 *  - MIDI CLOCK OUT (USB only: the TRS jack is an input): 24 a beat at the master TIME's rate while PLAY runs, and Start /
 *    Stop with PLAY. Not sent while a clock comes in (no echo).
 *  - SYNC OUT: a pulse on the R channel of the audio jack (and USB), 1, 2, 4 or 24 a beat, for analog gear (L then carries
 *    the mix in mono). It follows the incoming MIDI clock when there is one, else the master TIME.
 * The master TIME is the first TIME in the patch (its RATE is a 16th: a beat is 4 of its x1 steps). */
static volatile uint8_t set_clkin = 3;          /* CLOCK IN: 0 OFF, 1 TRS, 2 USB, 3 ANY (settings) */
static volatile uint8_t set_clkout = 1;         /* CLOCK OUT (USB): 0 OFF, 1 ON */
static volatile uint8_t set_sync;               /* SYNC OUT: 0 OFF, else SYNC_PPQN[set_sync] pulses a beat */
static const uint8_t SYNC_PPQN[5] = {0, 1, 2, 4, 24};
static volatile int8_t eng_master = -1;         /* the master TIME's slot (route_build), -1 none */
static float sync_buf[BLK] BENCH_POOL;                     /* this block's SYNC OUT pulse, 0 / 1 (the audio ISR puts it on R) */
static uint8_t sync_blk;                        /* sync_buf is in use this block */
static float clk_mph, clk_pulse;
static uint32_t clk_beat;
static uint8_t clk_last_play;

#define MIDI_RT(st) (0x0Fu | (uint32_t)(st) << 8)   /* a USB-MIDI packet: cable 0, a single-byte realtime message */

static void clock_midi_in(void)                 /* before the devices render */
{
    uint32_t got = 0, guard = 0;
    while (mi_r != mi_w && guard++ < MQ) {
        uint32_t at = mi_r % MQ, pkt = midi_in_q[at], src = midi_in_source[at], st = (pkt >> 8) & 0xFFu;
        RING_PUBLISH();
        mi_r++;
        if (st >= 0x80u && st < 0xF0u) {        /* v0.12: notes, controllers, bend (bench_midi.h), from any input */
            midi_chan(st, (pkt >> 16) & 0x7Fu, (pkt >> 24) & 0x7Fu);
            continue;
        }
        if (!set_clkin || (set_clkin == 1u && src != 2u) || (set_clkin == 2u && src != 1u))
            continue;
        if (st == 0xF8u) {
            got++;
        } else if (st == 0xFAu) {               /* Start: from the top */
            eng_restart++;
            eng_play = 1;
        } else if (st == 0xFBu) {               /* Continue */
            eng_play = 1;
        } else if (st == 0xFCu) {               /* Stop */
            eng_play = 0;
        }
    }
    midi_in_overflow = 0;
    clk_new = got;
    if (got) {
        float per = clk_since / (float)got;
        if (per > 8.0f)
            clk_est = clk_live ? clk_est * 0.75f + per * 0.25f : per;
        clk_since = 0.0f;
        clk_live = 1;
    } else if (clk_since > FS_F * 0.5f) {
        clk_live = 0;                           /* no clock for half a second: the TIMEs run on their own RATE */
    }
}

static void clock_block(uint32_t n)             /* after the devices: clock out, SYNC OUT */
{
    int ext = clk_live && set_clkin;
    uint32_t ppqn = SYNC_PPQN[set_sync < 5u ? set_sync : 0u], per = ppqn ? 24u / ppqn : 0u, i;   /* per: clocks a pulse */
    float tick = 0.0f, pw = MS_SAMPLES(5);
    if (!ext && eng_master >= 0 && devs[(uint8_t)eng_master].used && devs[(uint8_t)eng_master].type == T_TIME)
        tick = (float)devs[(uint8_t)eng_master].p[TP_RATE] * (FS_F / 100000.0f) * (4.0f / 24.0f);   /* a 16th / 6 */
    if (ext)
        tick = clk_est;
    if (per && tick > 1.0f && pw > tick * (float)per * 0.5f)
        pw = tick * (float)per * 0.5f;
    if (tick > 1.0f)
        clk_beat_smp = tick * 24.0f;            /* v0.12: a beat, for LFO SYNC (120 BPM with no TIME and no clock in) */
    else if (!ext)
        clk_beat_smp = FS_F * 0.5f;
    if (eng_play != clk_last_play) {            /* PLAY: Start / Stop out, and the beat from the top */
        clk_last_play = eng_play;
        if (eng_play)
            clk_starts++;
        if (set_clkout && !ext)
            midi_out_event(MIDI_RT(eng_play ? 0xFAu : 0xFCu));
        clk_mph = 0.0f;
        clk_beat = 0;
        clk_pulse = eng_play && per ? pw : 0.0f;
    }
    for (i = 0; i < n; i++) {
        uint32_t t = 0;
        if (eng_play) {
            if (ext) {
                t = i == 0u ? clk_new : 0u;
            } else if (tick > 1.0f) {
                clk_mph += 1.0f;
                if (clk_mph >= tick) {
                    clk_mph -= tick;
                    t = 1;
                    if (set_clkout)
                        midi_out_event(MIDI_RT(0xF8u));
                }
            }
        }
        if (t && per) {
            clk_beat += t;
            if (clk_beat >= per) {
                clk_beat %= per;
                clk_pulse = pw;
            }
        }
        sync_buf[i] = clk_pulse > 0.0f ? 1.0f : 0.0f;
        if (clk_pulse > 0.0f)
            clk_pulse -= 1.0f;
    }
    sync_blk = per != 0u;
    clk_since += (float)n;
}

/* the audio ISR (bench_audio.c), after the render: SYNC OUT on: L carries the mix (L + R), R the pulse (0 / 1) */
static int bench_sync_out(float *l, float *r, uint32_t n)
{
    uint32_t i;
    if (!sync_blk)
        return 0;
    for (i = 0; i < n; i++) {
        l[i] = (l[i] + r[i]) * 0.5f;
        r[i] = sync_buf[i];
    }
    return 1;
}
/* the OUTPUT's 3 and 4 as I2S words (like L and R: x the MASTER), interleaved, for USB AUDIO = 4 OUTS */
static void bench_out34(int32_t *q, uint32_t n, float m)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        q[2u * i] = (int32_t)(bd_clamp(eng_out3[i], -1.0f, 1.0f) * m);
        q[2u * i + 1u] = (int32_t)(bd_clamp(eng_out4[i], -1.0f, 1.0f) * m);
    }
}
