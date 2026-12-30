/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the M-VAVE FM-1. Copyright (C) 2026 Stephen (BENCH).
 * bench_gen.h (v0.9): the names of GLO's kinds of patch and of the factory patches (WERK), for the pages.
 * The builders are in bench_gen.c. */
enum { GT_VOICE, GT_COMPLEX, GT_CHAOS, GT_INIT, GT_N };
enum { GP_KEYS, GP_SEQ, GP_BOTH, GP_N };
static const char *const GT_NAME[GT_N] = {"VOICE", "COMPLEX", "CHAOS", "INIT"};
static const char *const GT_INFO[GT_N] = {"2 OSC · FILTER · AMP", "CROSS-MOD · WEST COAST", "WILD MOD · LISTENED TO",
                                          "EMPTY · OUTPUT ONLY"};
static const char *const GP_NAME[GP_N] = {"KEYS", "SEQ", "BOTH"};

#define WERK_N 8u
static const char *const WERK_NAME[WERK_N] = {"SUB BASS", "ZWEI OSZ", "SEQ BASS", "WEST FM", "BONG SEQ", "SEQ PLINK",
                                              "BAND DRONE", "GEIGER WDR"};
static const char *const WERK_INFO[WERK_N] = {"KEYS · SUBTRACTIVE", "KEYS · TWO OSC + PLATE", "SEQ · RESONANT + ECHO",
                                              "KEYS · FM + LOW-PASS GATE", "SEQ · FM BONGS + SPRING",
                                              "SEQ · PLUCKS + PING-PONG", "FREE · DRONE + ROTARY", "FREE · 1950s STUDIO"};

