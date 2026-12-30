/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the M-VAVE FM-1. Copyright (C) 2026 Stephen (BENCH).
 * Reduced from main.c of Kitten Rack / Matryoshka / Felucca (Leo Kuroshita, Hügelton Instruments; morgulbrut; glvno).
 * bench_main.c: boot and main loop. Kept from Felucca so the FM-1 can ALWAYS be re-flashed:
 *  - the M-UPGRADE update protocol, answered from the first second, before anything BENCH runs;
 *  - the boot-loop guard: two failed boots in a row -> update mode (USB + update only);
 *  - OCT- + OCT+ held at power-on -> update mode;
 *  - the audio overload guard (bench_audio.c) keeps the main loop, and with it USB, alive;
 *  - the chip's mask-ROM mode only by its explicit SysEx (chip_boot). */
extern uint32_t _data_start[], _data_end[], _data_load[], _bss_start[], _bss_end[];
extern uint32_t _pool_start[], _pool_end[], _rt_start[], _rt_end[], _rt_load[];

#define SPLASH_MS 1500u

void fm1_timer5_irq(uint32_t *f)                /* f: the saved registers (fm1_isr.S); 10 kHz */
{
    static uint32_t sub, last, acc;
    uint32_t t0 = fm1_ticks();
    (void)f;
    fm1_timer5_ack();
    fm1_input_tick();
    acc += t0 - last;                           /* milliseconds from the 24 MHz TIMER4 */
    last = t0;
    while (acc >= 1000u * FM1_TICKS_PER_US) {
        acc -= 1000u * FM1_TICKS_PER_US;
        fm1_ms++;
    }
    if (sub++ % 5u == 0u) {
        usb_poll();                             /* 2 kHz: all USB traffic lives here */
        uart_midi_poll();                       /* the TRS jack */
    }
    if (sub == 10u)
        sub = 0;
}
extern void isr_timer5(void);

static void hexs(char *b, uint32_t v)
{
    uint32_t i;
    for (i = 0; i < 8u; i++)
        b[i] = "0123456789ABCDEF"[(v >> (28u - 4u * i)) & 15u];
    b[8] = 0;
}

/* a fatal exception (hal/fm1_irq.h): straight to the LCD (not through the frame), then a reset */
static void fm1_fault(const fm1_crash_t *c)
{
    char b[12];
    uint32_t t0;
    fm1_audio_stop();
    lcd_service = lcd_yield = 0;
    lcd_wake_now();
    lcd_fill(0, 0, 240, 240, C_SIGNAL);
    text5x7(8, 8, "BENCH CRASH", 3, C_CREAM, C_SIGNAL);
    hexs(b, c->vec);
    text5x7(10, 50, b, 2, C_CREAM, C_SIGNAL);
    hexs(b, c->pc);
    text5x7(10, 70, b, 2, C_CREAM, C_SIGNAL);
    hexs(b, c->emu);
    text5x7(10, 90, b, 2, C_CREAM, C_SIGNAL);
    t0 = fm1_ticks();
    while ((uint32_t)(fm1_ticks() - t0) < 4000u * 1000u * FM1_TICKS_PER_US)
        ;
    fm1_reboot();
}

/* MASTER pot (ADC 0..1023, square law), smoothed */
static int32_t master_knob = 512 * 16;
static void master_poll(void)
{
    int32_t a = fm1_adc_read(FM1_ADC_MASTER);
    if (a >= 0) {
        uint32_t k;
        master_knob += (a * 16 - master_knob) / 8;
        k = (uint32_t)(master_knob / 16);
        master_q12 = (k * k) >> 8;
    }
}
static void master_boot(void)
{
    uint32_t i;
    (void)fm1_adc_read(FM1_ADC_MASTER);         /* the first conversion after the pin setup: dropped */
    for (i = 0; i < 3u; i++) {
        int32_t a = fm1_adc_read(FM1_ADC_MASTER);
        if (a >= 0) {
            master_knob = a * 16;
            master_q12 = ((uint32_t)a * (uint32_t)a) >> 8;
            return;
        }
    }
}

/* the chip's mask-ROM download mode: only the explicit SysEx F0 22 24 35 7D F7 gets here */
static void chip_boot(void)
{
    fm1_audio_stop();
    lcd_fill(0, 0, 240, 240, C_INK);
    text5x7(12, 100, "CHIP BOOT MODE", 2, C_SIGNAL, C_INK);
    text5x7(12, 130, "(USB) POWER OFF TO LEAVE", 1, C_GREY, C_INK);
    fm1_delay_ms(20);
    usb_detach();
    fm1_delay_ms(30);
    bootguard.pending = 0;
    fm1_enter_uboot();
}

/* update mode: USB and the firmware update only, until the power goes off */
static uint32_t flash_id;                       /* the chip's JEDEC id, read at boot */

static void update_screen(const char *why)
{
    g_clear(C_INK);
    g_topbar("BENCH · UPDATE MODE", FELUCCA_VERSION);
    g_text(&BF_VT20, 12, 40, "UPDATE MODE", C_CREAM);
    g_text(&BF_SS8, 12, 80, "CONNECT USB AND RUN THE INSTALLER", C_CREAM);
    g_text(&BF_SS8, 12, 92, "OR M-FLASHER TO INSTALL A FIRMWARE.", C_CREAM);
    g_text(&BF_SS8, 12, 120, why, C_SIGNAL);
    {
        char b[32], *p = g_put(b, "FLASH ID ");
        uint32_t i;
        for (i = 0; i < 6u; i++)
            *p++ = "0123456789ABCDEF"[(flash_id >> (20u - 4u * i)) & 15u];
        g_put(p, flash_ok ? "" : ": NO UPDATES");
        g_text(&BF_SS8, 12, 134, b, flash_ok ? C_GREY : C_SIGNAL);
    }
    g_text(&BF_SS8, 12, 220, "POWER OFF TO LEAVE", C_GREY);
    g_force = 1;
    g_flush();
}

static void update_only(const char *why)
{
    eng_run = 0;
    bootguard.pending = 0;                      /* this boot did not fail: a watchdog reset from here starts normally */
    midi_in_quiet();                            /* nothing drains MIDI in here: it must not hold the SysEx back */
#if FELUCCA_UAC
    usb_uac_switch(0);                          /* MIDI only */
#endif
    update_screen(why);
    for (;;) {
        const uint8_t *fp;
        uint32_t fn;
        fm1_wdt_feed();
        usb_retry(fm1_ms);
        if (ota_frame_get(&fp, &fn) && fn >= 3u && fp[0] == 0x7Du && fp[1] == 0x4Du && fp[2] == 0x31u)
            ota_frame_done();                   /* Kitten Rack's editor SysEx: BENCH has no editor link */
        ota_service();                          /* M-UPGRADE handshake */
        if (usb.ota_req) {
            usb.ota_req = 0;
            if (flash_ok)
                ota_session();                  /* returns only if nothing was committed */
            update_screen(why);
        }
        if (usb.uboot_req)
            chip_boot();
    }
}

/* USB host requests, every main-loop pass: the update protocol, the chip boot SysEx, and BENCH's patch SysEx (7D 42 4E ...,
 * bench_sysex.c). Kitten Rack's editor SysEx (7D 4D 31 ...) is dropped: BENCH has no editor link */
static void host_poll(void)
{
    const uint8_t *fp;
    uint32_t fn;
    if (ota_frame_get(&fp, &fn) && fn >= 3u && fp[0] == 0x7Du && fp[1] == 0x4Du && fp[2] == 0x31u)
        ota_frame_done();
    if (ota_frame_get(&fp, &fn) && sysex_frame(fp, fn))   /* BENCH's own: a patch from the computer (bench_sysex.c) */
        ota_frame_done();
    ota_service();
    if (usb.ota_req) {
        usb.ota_req = 0;
        eng_run = 0;
        midi_in_quiet();
        if (flash_ok)
            ota_session();                      /* returns only if nothing was committed */
        midi_in_resume();
        g_force = 1;                            /* the update screens drew over the frame */
        eng_run = 1;
    }
    if (usb.uboot_req)
        chip_boot();
}

static void fm1_main(int update)                /* update: the boot guard saw two failed boots */
{
    uint32_t t_splash;
    flash_id = FL_FAR(fl_jedec_ram)();
    flash_ok = flash_id == 0x856014u || flash_id == 0xB36014u;   /* the two 1 MiB parts FM-1s ship with (Puya; since
                                                    autumn 2026 UC25HQ80), else no update staging */
    if (flash_ok)
        ota_boot_cleanup();
    lcd_init();
    bench_splash();
    g_force = 1;
    g_flush();
    t_splash = fm1_ms;
    fm1_input_init();
    fm1_adc_init();
    master_boot();
    patch_default();                            /* (RAM only; the audio stays silent until eng_run) */
    audio_init();                               /* BEFORE the top of RAM is locked: it writes its interrupt vector there.
                                                   (v0.3-v0.6.0 did this after the lock: a CPU exception at boot on the FM-1,
                                                   which the emulator does not model) */
    uart_midi_init();                           /* before TIMER5: PORTH read-modify-write */
    fm1_timer5_start(isr_timer5, 4);
    fm1_guard_lock_top();
    fm1_irq_enable_all();
    fm1_delay_ms(30);                           /* the key scan has run: OCT- + OCT+ can be read */
    if (!update && (fm1_in.buttons & 3u) != 3u && flash_ok) {   /* the settings before USB starts: USB AUDIO (STEREO /
                                                   4 OUTS) decides what the computer sees. Not in update mode, and a
                                                   crash here counts as a failed boot (two: update mode) */
        bs_ok = 1;
        bs_scan();
        settings_load();
#if FELUCCA_UAC
        usb_quad = ui.usbq;
#endif
    }
#if FELUCCA_UAC
    if (update || (fm1_in.buttons & 3u) == 3u)
        usb_uac_switch(0);                      /* update mode: the host only ever sees the MIDI-only device */
#endif
    usb_start();
    if (update)
        update_only("TWO BOOTS IN A ROW FAILED");
    if ((fm1_in.buttons & 3u) == 3u)
        update_only("OCT- + OCT+ HELD AT POWER-ON");
    {                                           /* a second for an installer before BENCH runs */
        uint32_t t0 = fm1_ms;
        while (fm1_ms - t0 < 1000u) {
            fm1_wdt_feed();
            usb_retry(fm1_ms);
            host_poll();
        }
    }
    if (!bs_ok) {                               /* the store: projects, patches, names, settings (read above) */
        bs_ok = flash_ok;
        bs_scan();
        settings_load();
    }
    names_load();
    resume_load();                              /* v0.10: the patch as it was left (stopped), else the starter patch */
    theme_apply();
    eng_run = 1;
    while (fm1_ms - t_splash < SPLASH_MS) {
        fm1_wdt_feed();
        usb_retry(fm1_ms);
        host_poll();
    }
    {   /* presses while booting are not commands */
        uint32_t rel;
        (void)fm1_input_edges(&rel);
        while (fm1_input_key_peek() >= 0)
            fm1_input_key_pop();
    }
    g_force = 1;
    for (;;) {
        fm1_wdt_feed();
        usb_retry(fm1_ms);
        if (fm1_ms > 30000u && bootguard.pending) {   /* a crash or hang in the first 30 s counts as a failed boot */
            bootguard.pending = 0;
            bootguard.failed = 0;
        }
        master_poll();
        ui_poll();
        host_poll();
    }
}

void fm1_cstart(void)
{
    uint32_t *s, *d, p3, src, wdt;
    int update = 0;
    fm1_time_init();
    fm1_reset_reason();
    p3 = fm1_boot.p3_rst;                       /* (fm1_boot is in .bss: kept across the clear below) */
    src = fm1_boot.rst_src;
    wdt = fm1_boot.wdt_con;
    fm1_wdt_arm(0x0D);
    if (bootguard.magic != BOOTGUARD_MAGIC) {
        bootguard.magic = BOOTGUARD_MAGIC;
        bootguard.failed = 0;
        bootguard.pending = 0;
    }
    if (bootguard.pending)
        bootguard.failed++;
    bootguard.pending = 1;
    if (bootguard.failed >= 2u) {               /* two in a row: update mode (USB + update only) */
        bootguard.failed = 0;
        bootguard.pending = 0;
        update = 1;
    }
    fm1_irq_init();
    for (d = _bss_start; d < _bss_end; d++)
        *d = 0;
    for (d = _pool_start; d < _pool_end; d++)
        *d = 0;
    for (s = _data_load, d = _data_start; d < _data_end; s++, d++)
        *d = *s;
    for (s = _rt_load, d = _rt_start; d < _rt_end; s++, d++)
        *d = *s;                                /* flash driver code that must run from RAM */
    fm1_mailbox_clear();
    fm1_crash.magic = 0;
    fm1_boot.p3_rst = (uint8_t)p3;
    fm1_boot.rst_src = src;
    fm1_boot.wdt_con = (uint8_t)wdt;
    fm1_guard_enable(FM1_GUARD_STACK | FM1_GUARD_WRITE | FM1_GUARD_BUS | FM1_GUARD_PC);
    fm1_main(update);
    for (;;)
        ;
}
