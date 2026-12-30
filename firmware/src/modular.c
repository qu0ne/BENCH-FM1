/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the M-VAVE FM-1. Copyright (C) 2026 Stephen (BENCH).
 * Drivers: Felucca (Leo Kuroshita, Hügelton Instruments), Modular-1 (morgulbrut), Matryoshka (glvno), Kitten Rack
 * (BlackKittenDevices). GPL-3.0-only, as theirs.
 *
 * BENCH firmware: one compilation unit (the HAL is header-only), compiled by tools/build.py.
 * From Kitten Rack only the low-level layer is kept: the HAL (hal/), the LCD driver, the 5x7 font (crash and update
 * screens), USB (MIDI, audio out, the update protocol; BENCH's copy names the device "FM-1 BENCH"), TRS MIDI, flash storage and the update path. Kitten Rack's
 * engine, pages, presets and editor link are NOT compiled in. Everything above the drivers is BENCH's (src/bench/). */

#ifndef FELUCCA_ID
#define FELUCCA_ID "FM-1_23624100"   /* BENCH's package identity (build.py PRODUCT) */
#endif
#ifndef FELUCCA_VERSION
#define FELUCCA_VERSION "v1.0.0"
#endif
#define FELUCCA_FLASH 1
#define FELUCCA_OTA 1
#define FELUCCA_OTA_DRYRUN 0
#define FELUCCA_CDC 0
#ifndef FELUCCA_UAC
#define FELUCCA_UAC 1            /* USB audio out: the FM-1 as a 44.1 kHz stereo recording device */
#endif
#define FELUCCA_UAC_48K 0
#ifndef FELUCCA_UAC_TONE
#define FELUCCA_UAC_TONE 0
#endif
#define UAC_IN_SHIFT 8           /* the I2S words carry 24 bit in the low bits: >> 8 for the 16-bit stream */

#include <stdint.h>
#include "fm1_time.h"
#include "fm1_sys.h"
#include "fm1_irq.h"
#include "fm1_guard.h"
#include "fm1_input.h"
#include "fm1_timer.h"
#include "fm1_audio.h"
#include "fm1_adc.h"
#include "fm1_flash.h"
#include "fm1_lcd_hw.h"
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")

static volatile uint32_t fm1_ms;                   /* milliseconds since boot (TIMER5 ISR) */
struct { uint32_t magic, failed, pending; } bootguard __attribute__((section(".noinit")));
#define BOOTGUARD_MAGIC 0x42475244u

/* ---- the drivers (Kitten Rack's files, unchanged) */
#include "libc.c"
#include "div64.c"
#define SCR_POOL __attribute__((section(".pool")))
#include "lcd.c"
#include "font5x7.c"
#define BENCH_POOL __attribute__((section(".pool")))
#include "bench/bench_fonts.h"
#include "bench/bench_gfx.c"        /* (before the audio: the colours) */
#include "bench/bench_audio.c"      /* (BENCH's own: the ISR renders BENCH, not Kitten Rack's engine) */
#include "usb.c"                  /* (BENCH's copy: only its name changed, "FM-1 BENCH") */
#include "midi_uart.c"
#include "storage_hw.c"
#include "ota.c"
#include "ota_hw.c"

/* ---- BENCH */
#include "bench/bench_dsp.h"
#include "bench/bench_engine.c"   /* devices, cables, the render */
#include "bench/bench_store.c"    /* saving: patches as bytes, the flash store */
#include "bench/bench_ui.c"       /* the pages */
#include "bench/bench_main.c"
