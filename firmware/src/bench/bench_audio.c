/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the M-VAVE FM-1. Copyright (C) 2026 Stephen (BENCH).
 * Based on audio.c of Kitten Rack / Matryoshka / Felucca (Leo Kuroshita, Hügelton Instruments; morgulbrut; glvno).
 * bench_audio.c: the I2S output (ALNK0 -> codec) and its ISR. Each half buffer (128 frames, 2.9 ms at 44.118 kHz)
 * BENCH's engine renders in float (the AC79's FPU, -mfprev1), then the MASTER knob, the 24-bit I2S words, the USB
 * audio tap and the scope's capture. Registers: hal/fm1_audio.h */
#define HALF_FRAMES 128u
#define HALF_WORDS (HALF_FRAMES * 2u)
#define FS 44118u
#define FS_F 44118.0f

static int32_t abuf[2u * HALF_WORDS] __attribute__((aligned(4)));

static volatile uint8_t eng_run;                   /* 0: silence (booting, a flash write, an overload) */
static volatile uint32_t master_q12 = 2048;        /* the MASTER pot, 0..4088 (Q12), square law */
static volatile uint32_t eng_us_last, eng_us_max, eng_halves;
static volatile uint8_t eng_overload;              /* the render took too long twice in a row: muted until the patch changes */
static uint8_t ovl_bits;

static void bench_render(float *l, float *r, uint32_t n);    /* bench_engine.c */
static volatile uint8_t aud_on;                                /* v0.12: CHAOS listening (bench_engine.c) */
static void aud_isr(void);
static volatile uint32_t aud_us_max;                           /* v0.12.1: the longest half while listening */
static void aud_abort(void);                                   /* v0.12.1: too slow while listening */
static int bench_sync_out(float *l, float *r, uint32_t n);  /* bench_engine.c (v0.9): SYNC OUT on: L the mix, R pulses */
static void bench_out34(int32_t *q, uint32_t n, float m);   /* bench_engine.c (v0.9): the OUTPUT's 3 and 4, as I2S words */
static const float *bench_scope_sig(const float *mainl);   /* bench_engine.c: what the HOME scope shows */

/* the scope (HOME's top half): the main loop reads a frame of the output, decimated, after a trigger. Floats stay in
 * the audio ISR (the main loop does integer maths only), so the samples are kept as int16, +-1.0 = +-16384 */
#define SCOPE_N 240u
static int16_t scope_buf[SCOPE_N], scope_buf_r[SCOPE_N];   /* L (or the SCOPE input) and R */
static volatile uint8_t scope_want;               /* main loop: 1 = capture the next frame */
static volatile uint8_t scope_ready;              /* ISR: a frame is in scope_buf */
static volatile uint32_t scope_step = 1;          /* samples per scope column (the time base) */
static uint32_t scope_i, scope_sub;
static float scope_prev;
static uint8_t scope_armed;

static void scope_take(const float *x, const float *xr, uint32_t n)
{
    uint32_t i;
    if (!scope_want)
        return;
    for (i = 0; i < n; i++) {
        float v = x[i];
        if (!scope_armed) {                          /* wait for a rising zero crossing (or give up after a half) */
            if ((scope_prev <= 0.0f && v > 0.0f) || scope_sub++ > HALF_FRAMES * 8u) {
                scope_armed = 1;
                scope_i = 0;
                scope_sub = 0;
            }
            scope_prev = v;
            continue;
        }
        if (scope_sub++ % scope_step)
            continue;
        scope_buf_r[scope_i] = (int16_t)((xr[i] > 1.9f ? 1.9f : xr[i] < -1.9f ? -1.9f : xr[i]) * 16384.0f);
        scope_buf[scope_i++] = (int16_t)((v > 1.9f ? 1.9f : v < -1.9f ? -1.9f : v) * 16384.0f);
        if (scope_i >= SCOPE_N) {
            scope_armed = 0;
            scope_sub = 0;
            scope_want = 0;
            scope_ready = 1;
            return;
        }
    }
}

#if FELUCCA_UAC
static void uac_render_start(void);                /* usb.c (included after this file) */
static void uac_tap(const int32_t *out, uint32_t n);
#endif

#define OVL_TICKS ((HALF_FRAMES * 1000000u / FS) * 85u / 100u * FM1_TICKS_PER_US)
static float eng_l[HALF_FRAMES], eng_r[HALF_FRAMES];
static int32_t eng_q34[2u * HALF_FRAMES] BENCH_POOL;   /* the OUTPUT's 3 and 4 for USB (4 OUTS) */
#if FELUCCA_UAC
static uint8_t usb_quad;                           /* USB AUDIO = 4 OUTS (set at power-on, before USB starts; usb.c) */
static const int32_t *uac_q34;                     /* this block's 3 and 4 for usb.c's tap */
#endif

void fm1_alnk0_irq(void)                           /* via isr_alnk0 (hal/fm1_isr.S) */
{
    uint8_t p = fm1_audio_pending();
    fm1_audio_ack_aux(p);
    if (p & FM1_AUDIO_HALF) {
        uint32_t half = fm1_audio_free_half(), i, t0 = fm1_ticks(), all;
        int32_t *o = &abuf[half * HALF_WORDS];
#if FELUCCA_UAC
        uac_render_start();
#endif
        if (eng_run && !eng_overload && aud_on) {     /* v0.12: CHAOS listening (silent) */
            aud_isr();
            for (i = 0; i < HALF_WORDS; i++)
                o[i] = 0;
            for (i = 0; i < 2u * HALF_FRAMES; i++)
                eng_q34[i] = 0;
        } else if (eng_run && !eng_overload) {
            float m = (float)master_q12 * (8388607.0f / 4096.0f) * 0.5f;   /* +-1.0 -> 24 bit, -6 dBFS at full MASTER (the
                                                                       engine itself never goes past -1 dB: safety()) */
            int sync;
            bench_render(eng_l, eng_r, HALF_FRAMES);
            scope_take(bench_scope_sig(eng_l), eng_r, HALF_FRAMES);
            sync = bench_sync_out(eng_l, eng_r, HALF_FRAMES);
            for (i = 0; i < HALF_FRAMES; i++) {
                float a = eng_l[i], b = eng_r[i];
                a = a > 1.0f ? 1.0f : a < -1.0f ? -1.0f : a;
                b = b > 1.0f ? 1.0f : b < -1.0f ? -1.0f : b;
                o[2u * i] = (int32_t)(a * m);
                o[2u * i + 1u] = sync ? (b > 0.5f ? 7549746 : 0) : (int32_t)(b * m);   /* (SYNC OUT: R at 90 %, MASTER
                                                                                       or not: a clear pulse for analog gear) */
            }
#if FELUCCA_UAC
            if (usb_quad) {
                bench_out34(eng_q34, HALF_FRAMES, m);
                uac_q34 = eng_q34;
            }
#endif
        } else {
            for (i = 0; i < HALF_WORDS; i++)
                o[i] = 0;
            for (i = 0; i < 2u * HALF_FRAMES; i++)
                eng_q34[i] = 0;
        }
#if FELUCCA_UAC
        uac_tap(o, HALF_FRAMES);
#endif
        fm1_audio_ack_half();
        all = fm1_ticks() - t0;                    /* includes the key scan and USB poll nested in the ISR */
        ovl_bits = (uint8_t)(ovl_bits << 1 | (all > OVL_TICKS));
        eng_us_last = all / FM1_TICKS_PER_US;
        if (aud_on && eng_us_last > aud_us_max)
            aud_us_max = eng_us_last;
        if ((ovl_bits & 3u) == 3u && eng_run) {    /* two halves in a row over 85 %: mute, or the main loop starves */
            if (aud_on) {                          /* (v0.12.1: CHAOS listening: that patch fails, no mute) */
                aud_abort();
                ovl_bits = 0;
            } else
                eng_overload = 1;                  /* (until the patch changes: route_build, v0.12.1) */
        }
        if (eng_us_last > eng_us_max)
            eng_us_max = eng_us_last;
        eng_halves++;
    }
}
extern void isr_alnk0(void);

static void audio_init(void)
{
    uint32_t i;
    for (i = 0; i < 2u * HALF_WORDS; i++)
        abuf[i] = 0;
    fm1_audio_init(abuf, HALF_WORDS, isr_alnk0, 3);
}
