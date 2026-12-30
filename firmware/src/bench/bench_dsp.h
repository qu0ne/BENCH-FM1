/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the M-VAVE FM-1. Copyright (C) 2026 Stephen (BENCH).
 * bench_dsp.h: the few single-precision functions the devices need. No libm on the FM-1. Floats live only in the
 * audio ISR (the devices' render functions); the main loop works in integers. */
#ifndef BENCH_DSP_H
#define BENCH_DSP_H

typedef union { float f; uint32_t u; int32_t i; } bd_bits_t;

static inline float bd_clamp(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

/* 2^x for x in [-30, 30], rel. error ~2e-6 */
static inline float bd_exp2(float x)
{
    bd_bits_t b;
    float f, p;
    int32_t i;
    x = bd_clamp(x, -30.0f, 30.0f);
    i = (int32_t)(x + 128.0f) - 128;             /* floor for x > -128 */
    f = x - (float)i;
    p = 1.0f + f * (0.693147181f + f * (0.240226507f + f * (0.0555041087f + f * (0.00961812911f + f * 0.00133335581f))));
    b.u = (uint32_t)(i + 127) << 23;
    return p * b.f;
}

/* sin(2 pi p), p in [0, 1) */
static inline float bd_sin_turn(float p)
{
    float t = p - 0.5f, x, x2;
    if (t > 0.25f)
        t = 0.5f - t;
    else if (t < -0.25f)
        t = -0.5f - t;
    x = 6.28318531f * t;
    x2 = x * x;
    return -(x * (1.0f - x2 * (0.166666667f - x2 * (0.00833333333f - x2 * 0.000198412698f))));
}

/* white noise, -1..1 (xorshift32) */
static inline float bd_noise(uint32_t *s)
{
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return (float)(int32_t)x * (1.0f / 2147483648.0f);
}

/* log2(x) for x > 0, abs. error ~1e-4 */
static inline float bd_log2(float x)
{
    bd_bits_t b;
    float m;
    int32_t e;
    b.f = x > 1e-30f ? x : 1e-30f;
    e = (int32_t)((b.u >> 23) & 0xFFu) - 127;
    b.u = (b.u & 0x007FFFFFu) | 0x3F800000u;        /* the mantissa, 1..2 */
    m = b.f - 1.0f;
    return (float)e + m * (1.4425449f + m * (-0.7181452f + m * (0.4575485f + m * (-0.2779042f + m * (0.1217970f - m * 0.0258411f)))));
}

/* dB (integer) -> gain */
static inline float bd_db(int32_t db) { return db <= -60 ? 0.0f : bd_exp2((float)db * 0.166096405f); }
#endif
