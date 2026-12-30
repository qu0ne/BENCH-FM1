/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the FM-1: runs BENCH's engine, store and pages on a computer with the firmware's own code (bench_engine.c,
 * bench_store.c, bench_ui.c, bench_gfx.c), renders screens to images and checks the audio, saving and randomize.
 *   gcc -O1 -Ifirmware/src -o bench_preview tools/bench_preview.c -lm && ./bench_preview OUTDIR            */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <time.h>
#define BENCH_HOST 1
#define FELUCCA_VERSION "v1.0.0"
#define RING_PUBLISH() ((void)0)
#define HALF_FRAMES 128u
#define FS 44118u
#define FS_F 44118.0f
#define SCOPE_N 240u
static volatile uint32_t fm1_ms, eng_us_last = 220, eng_halves;
static volatile uint8_t eng_overload, eng_run;
static volatile uint32_t scope_step = 1;
static void fm1_wdt_feed(void) {}
/* the flash, simulated: 1 MiB of NOR (erase to FF, program clears bits); cut_after: a power cut after n more writes */
static uint8_t nor[0x100000];
static int cut_after = -1, cuts;
static int st_read(uint32_t off, void *dst, uint32_t n) { memcpy(dst, &nor[off], n); return 0; }
static int st_erase(uint32_t off) { if (cut_after == 0) { cuts++; return -9; } if (cut_after > 0) cut_after--; memset(&nor[off & ~0xFFFu], 0xFF, 0x1000); return 0; }
static int st_prog(uint32_t off, const void *src, uint32_t n)
{
    uint32_t i;
    if (cut_after == 0) { cuts++; return -9; }
    if (cut_after > 0) cut_after--;
    for (i = 0; i < n; i++) nor[off + i] &= ((const uint8_t *)src)[i];
    return 0;
}
#include "bench/bench_fonts.h"
#include "bench/bench_gfx.c"
/* MIDI (usb.c / midi_queue.h on the FM-1): a ring the test fills, and the packets the engine sends out */
#define MQ 64u
static uint32_t midi_in_q[MQ];
static uint8_t midi_in_source[MQ];
static volatile uint32_t mi_w, mi_r;
static volatile uint8_t midi_in_overflow;
static uint32_t mout[4096], mout_n;
static void midi_out_event(uint32_t pkt) { if (mout_n < 4096u) mout[mout_n++] = pkt; }
static void midi_in_put(uint32_t st, uint32_t src) { midi_in_q[mi_w % MQ] = 0x0Fu | st << 8; midi_in_source[mi_w % MQ] = (uint8_t)src; mi_w++; }
static uint8_t usb_quad_now(void) { return 0; }
#include "bench/bench_dsp.h"
#include "bench/bench_engine.c"
#include "bench/bench_store.c"
#include "bench/bench_ui.c"
#include "v08_patch.h"

static float L[HALF_FRAMES], R[HALF_FRAMES];
static double peak, sumsq;
static long nan_count, nsamp, trig_count;
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("  FAIL: " __VA_ARGS__); printf("\n"); } } while (0)
static int heavy_n, heavy_now, listens;                  /* v1.0.0: the next n listens take 2500 us a half (too heavy) */
static void run(int blocks)
{
    int b;
    uint32_t i;
    for (b = 0; b < blocks; b++) {
        if (aud_on) {                                   /* (the audio ISR: CHAOS listening, the sound silent) */
            if (aud_k == 0u) { listens++; if (heavy_n > 0) { heavy_n--; heavy_now = 1; } else heavy_now = 0; }
            if ((heavy_now ? 2500u : eng_us_last) > aud_us_max) aud_us_max = heavy_now ? 2500u : eng_us_last;
            aud_isr();
            fm1_ms += 3;
            eng_halves++;
            continue;
        }
        bench_render(L, R, HALF_FRAMES);
        fm1_ms += 3;
        eng_halves++;
        for (i = 0; i < HALF_FRAMES; i++) {
            if (L[i] != L[i] || R[i] != R[i]) nan_count++;
            if (fabsf(L[i]) > peak) peak = fabsf(L[i]);
            if (fabsf(R[i]) > peak) peak = fabsf(R[i]);
            sumsq += L[i] * L[i];
            nsamp++;
        }
        if (b == blocks - 1) {
            const float *s = bench_scope_sig(L);
            for (i = 0; i < SCOPE_N; i++) {
                ui.scope[i] = (int16_t)(fmaxf(-1.9f, fminf(1.9f, s[i * HALF_FRAMES / SCOPE_N] * 3.0f)) * 16384.0f);
                ui.scope_r[i] = (int16_t)(fmaxf(-1.9f, fminf(1.9f, R[i * HALF_FRAMES / SCOPE_N] * 3.0f)) * 16384.0f);
            }
            ui.scope_ok = 1;
        }
    }
}
static double last_peak, last_rms;
static void report(const char *what)
{
    last_peak = peak;
    last_rms = sqrt(sumsq / (nsamp ? nsamp : 1));
    printf("%-44s peak %.3f  rms %.4f  nan %ld\n", what, peak, last_rms, nan_count);
    CHECK(peak <= 0.8913, "%s: peak %.4f over the -1 dB ceiling", what, peak);
    CHECK(nan_count == 0, "%s: NaN", what);
    peak = sumsq = 0; nsamp = nan_count = trig_count = 0;
}
static void shot_fb(const char *dir, const char *name, int draw)
{
    char p[256];
    FILE *f;
    uint32_t i;
    if (draw)
        ui_draw();
    snprintf(p, sizeof p, "%s/%s.ppm", dir, name);
    f = fopen(p, "wb");
    fprintf(f, "P6\n%d %d\n255\n", GW, GH);
    for (i = 0; i < GW * GH; i++) {
        uint16_t c = g_be(gfb[i]);
        uint8_t px[3] = {(uint8_t)((c >> 8) & 0xF8), (uint8_t)((c >> 3) & 0xFC), (uint8_t)((c << 3) & 0xF8)};
        fwrite(px, 1, 3, f);
    }
    fclose(f);
}
static void shot(const char *dir, const char *name) { shot_fb(dir, name, 1); }
static void turn(int enc, int clicks) { int32_t st[7] = {0}; st[enc] = clicks; ui_knobs(st); ui_tick(); }
static void press(int btn) { ui_buttons(1u << btn, 0); ui_tick(); ui_buttons(0, 1u << btn); ui_tick(); }
static void hold(int btn) { ui_buttons(1u << btn, 0); fm1_ms += 700; ui_tick(); ui_buttons(0, 1u << btn); ui_tick(); }
static int find(uint32_t type, int nth) { int i; for (i = 0; i < MAXDEV; i++) if (devs[i].used && devs[i].type == type && !nth--) return i; return -1; }
static void add_type(uint32_t t)                    /* ARP, then the family and device for t, then SEL */
{
    uint32_t f, i;
    press(BTN_ARP);
    for (f = 0; f < NFAM; f++)
        for (i = 0; i < FAM_N[f]; i++)
            if (FAM_TYPES[f][i] == t) { ui.afam = (uint8_t)f; ui.asel = (uint8_t)i; }
    ui.actx = 0xFF;                                 /* (no selected device: the plain suggestions) */
    press(BTN_SEL);
}
static void dump(const char *w)
{
    unsigned c; char a[24], b[24];
    printf("  -- %s: %u cables\n", w, ncab);
    for (c = 0; c < ncab; c++) { out_short(a, cabs[c].sd, cabs[c].so); in_short(b, cabs[c].dd, cabs[c].di); printf("     %s -> %s\n", a, b); }
}
static int sect_of(uint32_t di, uint32_t k)          /* the index of a device's OUT / IN section */
{
    uint8_t kind[12];
    uint32_t n = dev_nsect(&devs[di], kind), s;
    for (s = 0; s < n; s++) if (kind[s] == k) return (int)s;
    return -1;
}
static uint32_t out_edges(int d, int o, int blocks)  /* rising edges on an output over some blocks */
{
    uint32_t n = 0, i; int b; float last = 0;
    for (b = 0; b < blocks; b++) {
        bench_render(L, R, HALF_FRAMES);
        for (i = 0; i < HALF_FRAMES; i++) { float v = OBUF(d, o)[i]; n += v > 0.5f && last <= 0.5f; last = v; }
    }
    return n;
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    int i;
    uint32_t len0, len1;
    memset(nor, 0xFF, sizeof nor);
    bench_splash(); shot_fb(dir, "00-splash", 0);
    bs_ok = 1;
    bs_scan();
    names_load();
    patch_default();
    printf("output buffers used %u of %u, devices %u\n", OB_N - ob_free(), OB_N, dev_count());
    run(400); report("power-up (PLAY off: silent)");
    CHECK(last_peak == 0.0, "not silent at power-up");
    press(BTN_PLAY);
    run(1400); report("PLAY on, 4 s (PULSES GATE -> ADSR)");
    CHECK(last_rms > 0.005, "starter patch too quiet");
    shot(dir, "01-home-scope-devices");
    press(BTN_HOME); shot(dir, "02-home-devices");
    press(BTN_HOME); shot(dir, "03-home-scope-LR");
    press(BTN_HOME);
    CHECK(ui.hview == 0, "HOME views don't cycle");

    /* ENVELOPE: click (EDIT) through its sections, then the knob inputs */
    { int ev = find(T_IMP, 0), lf = find(T_TIEF, 0), s;
      open_dev((uint32_t)ev, 0); shot(dir, "04-env-time");
      press(BTN_EDIT); shot(dir, "05-env-shape");
      press(BTN_EDIT); shot(dir, "06-env-out");
      press(BTN_EDIT); shot(dir, "07-env-in");
      s = sect_of((uint32_t)ev, SK_IN); CHECK(ui.sect == (uint8_t)s, "EDIT didn't reach IN");
      /* LFO 1 -> ENVELOPE ATTACK: the ATTACK row, K1, pick LFO 1 OUT, SEL */
      { prow_t rows[RMAX]; uint32_t n = port_rows((uint32_t)ev, 0, rows), r;
        for (r = 0; r < n; r++) if (rows[r].port == TYPES[T_IMP].nin + 0u) ui.row = (uint8_t)r;
        turn(2, 1);
        while (pk.on && !(pk.ed[pk.cur] == lf && pk.ei[pk.cur] == 0)) pk_move(1);
        press(BTN_SEL); }
      CHECK(fed((uint32_t)ev, TYPES[T_IMP].nin), "LFO -> ATTACK not patched");
      turn(3, -10);                                           /* its amount */
      shot(dir, "08-env-in-attack-modulated");
      { int32_t a0 = devs[ev].p[0]; run(200); CHECK(devs[ev].p[0] == a0, "the knob kept a modulated value"); }
      press(BTN_EDIT); }
    run(400); report("ENV ATTACK modulated by LFO");

    /* XY SEQ: the CONNECT? list, the grid, keys, X FUN, gates */
    add_type(T_XY);
    printf("XY card on %d, alternatives %d, cables %d\n", cn.on, cn.nalt, cn.n);
    shot(dir, "09-connect-xy");
    press(BTN_SEL);
    dump("after XY");
    { int xy = find(T_XY, 0); uint32_t e;
      open_dev((uint32_t)xy, 0);
      run(800);
      e = out_edges(xy, 4, 700); printf("XY moves in 2 s: %u, at location %u\n", e, devs[xy].vis[0]);
      CHECK(e > 2, "XY SEQ doesn't move");
      shot(dir, "10-xy-grid");
      turn(3, 2); shot(dir, "11-xy-grid-knob");
      fm1_ms += 3000; ui_tick();
      ui_keys(0x0001u | 0x0020u | 0x0400u, 5);                  /* hold keys 0, 5, 10 */
      run(600);
      { int b; int ok = 1; for (b = 0; b < 200; b++) { bench_render(L, R, HALF_FRAMES); if (!((0x0421u >> devs[xy].vis[0]) & 1u)) ok = 0; } CHECK(ok, "XY left the held keys"); }
      shot(dir, "12-xy-keys-held");
      press(BTN_SAVE); CHECK(devs[xy].step[1][4] == 0x0421, "latch");
      ui_keys(0, -1); run(200);
      CHECK(devs[xy].touch == 0x0421, "latched touch");
      press(BTN_SAVE); ui_keys(0, -1); CHECK(devs[xy].touch == 0, "unlatch");
      press(BTN_EDIT); ui_keys(0, 3); CHECK(!((uint16_t)devs[xy].step[1][0] >> 3 & 1u), "key didn't switch ACCESS");
      shot(dir, "13-xy-access");
      ui_keys(0, 3);
      press(BTN_EDIT); shot(dir, "14-xy-gates");
      press(BTN_EDIT); turn(1, 1); turn(2, 2); shot(dir, "15-xy-xfun");
      turn(4, 3); run(600); report("XY: CLK x MOD = OR, snake path 3");
      devs[xy].p[XP_SNAKE] = 0; devs[xy].p[XP_XCLK] = 0;
      press(BTN_EDIT); press(BTN_EDIT); shot(dir, "16-xy-quant");
    }
    run(600); report("with XY SEQ");

    /* MATRIX, FILTERBANK, REVERB, QUANTIZER */
    add_type(T_MTX); press(BTN_SEL);
    { int m = find(T_MTX, 0); open_dev((uint32_t)m, 0); run(650); printf("MATRIX at row-step %u col-step %u\n", devs[m].vis[0], devs[m].vis[1]);
      CHECK(devs[m].vis[0] != 0 || devs[m].vis[1] != 0, "MATRIX doesn't move"); shot(dir, "17-matrix"); }
    add_type(T_FBANK); shot(dir, "18-connect-filterbank"); press(BTN_SEL);
    { int f = find(T_FBANK, 0); open_dev((uint32_t)f, 0); shot(dir, "19-filterbank"); }
    add_type(T_REV); shot(dir, "20-connect-reverb"); press(BTN_SEL);
    { int r = find(T_REV, 0); open_dev((uint32_t)r, 0); shot(dir, "21-reverb"); }
    add_type(T_REV); printf("second reverb: %s\n", ui.toast);
    add_type(T_QUANT); press(BTN_SEL);
    { int q = find(T_QUANT, 0); open_dev((uint32_t)q, 0); shot(dir, "22-quantizer"); }
    dump("after the new devices");
    run(1400); report("matrix, filterbank, reverb, quantizer");
    CHECK(last_rms > 0.002, "too quiet with the new devices");
    { int o = (int)D_OUT; open_dev((uint32_t)o, 0); run(100); shot(dir, "23-output"); }

    /* PATCH (GLO held), by family; SETTINGS (GLO again) */
    open_dev((uint32_t)find(T_IMP, 0), 0);
    hold(BTN_GLO);
    CHECK(ui.page == PG_PATCH, "GLO held didn't open PATCH");
    printf("PATCH opened on group %s, row %u\n", GROUP_NAME[ui.pgroup], ui.row);
    shot(dir, "24-patch-mod-group");
    press(BTN_EDIT); shot(dir, "25-patch-process-group");
    press(BTN_GLO); CHECK(ui.page == PG_SET, "GLO on PATCH didn't open SETTINGS");
    shot(dir, "26-settings");
    press(BTN_GLO); CHECK(ui.page == PG_MAN, "GLO on SETTINGS: not the MANUAL");
    press(BTN_GLO); CHECK(ui.page == PG_DEV, "GLO on the MANUAL didn't go back");

    /* ADD lists */
    press(BTN_ARP); turn(1, 2); shot(dir, "27-add-family"); press(BTN_ARP); turn(6, 8); shot(dir, "28-add-processors");
    press(BTN_HOME); press(BTN_HOME);

    /* GLO on a device: the pop-up, SEL rolls (SENSE), then its undo (HOLD HOME) */
    { int ps = find(T_PULSES, 0);
      open_dev((uint32_t)ps, 0);
      len0 = patch_pack(pb_buf, PB_MAX);
      { static uint8_t before[PB_MAX]; memcpy(before, pb_buf, len0);
        press(BTN_GLO); CHECK(ui.glop == 2, "GLO on a device: no pop-up");
        CHECK(len0 == patch_pack(pb_buf, PB_MAX) && !memcmp(before, pb_buf, len0), "GLO rolled before SEL");
        shot(dir, "29-glo-device-popup");
        press(BTN_SEL); CHECK(ui.grolled == 1, "SEL didn't roll");
        shot(dir, "29b-glo-device-rolled");
        hold(BTN_HOME);
        len1 = patch_pack(pb_buf, PB_MAX);
        CHECK(len1 == len0 && !memcmp(before, pb_buf, len0), "undo didn't restore the patch exactly");
        press(BTN_GLO); CHECK(!ui.glop, "GLO didn't close the pop-up"); } }
    run(400); report("after GLO + undo");

    /* GLO on HOME: the pop-up; VOICE / COMPLEX x KEYS / SEQ / BOTH, CHAOS x 40: never over -1 dB, never NaN */
    { int k, quiet = 0, quiet_c = 0, tp, pl;
      press(BTN_HOME); if (ui.page != PG_HOME) press(BTN_HOME);
      press(BTN_GLO); CHECK(ui.glop == 1, "GLO on HOME: no pop-up");
      shot(dir, "30-glo-popup");
      if (!eng_play) press(BTN_PLAY);
      for (tp = 0; tp < 2; tp++) for (pl = 0; pl < 3; pl++) for (k = 0; k < 6; k++) {
        int w; ui.gtype = (uint8_t)tp; ui.gplay = (uint8_t)pl; press(BTN_SEL);
        CHECK(ui.glop == 1, "pop-up closed after a roll");
        if (pl == GP_KEYS) { ui_keys(1u << 12, 12); }
        for (w = 0; w < 14; w++) { run(50); ui_tick(); }
        if (pl == GP_KEYS) { ui_keys(0, -1); run(20); ui_keys(1u << 12, 12); }   /* (a key again: AD envelopes fade) */
        peak = 0; sumsq = 0; nsamp = 0; run(600); last_rms = sqrt(sumsq / nsamp);
        if (pl == GP_KEYS) ui_keys(0, -1);
        if (last_rms < 0.003) { quiet++; printf("  quiet %s / %s (rms %.4f, %u devices)\n", GT_NAME[tp], GP_NAME[pl], last_rms, dev_count()); }
        CHECK(peak <= 0.8913 && !nan_count, "%s %s roll %d: peak %.3f nan %ld", GT_NAME[tp], GP_NAME[pl], k, peak, nan_count);
        peak = 0; sumsq = 0; nsamp = 0; nan_count = 0;
        if (k == 0) { char nm[40]; snprintf(nm, sizeof nm, "30-%s-%s", GT_NAME[tp], GP_NAME[pl]); shot(dir, nm); } }
      ui.gtype = GT_CHAOS;
      { int one = 0, noisy = 0, tries = 0, gaveup = 0;
        for (k = 0; k < 40; k++) { int w, nzc = 0; uint32_t i, j; double el = 0, er = 0; float prv = 0; long zc = 0, ns = 0;
          press(BTN_SEL); CHECK(ui.chaos == 1, "CHAOS didn't listen");
          for (w = 0; w < 40 && ui.chaos; w++) { run(30); ui_tick(); }
          CHECK(!ui.chaos, "CHAOS still listening"); tries += 0;
          if (!strstr(ui.card_l[2], "LEVEL SET")) gaveup++;
          for (i = 2; i < MAXDEV; i++) if (devs[i].used && (devs[i].type == T_NOISE || devs[i].type == T_GEI)) nzc++;
          CHECK(nzc <= 1, "CHAOS: %d noises", nzc);
          ui_keys(1u << 12, 12); peak = 0; sumsq = 0; nsamp = 0;
          for (j = 0; j < 300; j++) { run(1); if (j >= 60) for (i = 0; i < HALF_FRAMES; i++) { float m = L[i] + R[i]; el += L[i] * L[i]; er += R[i] * R[i]; if ((m > 0) != (prv > 0) && fabsf(m) > 0.002f) zc++; prv = m; ns++; } }
          ui_keys(0, -1);
          { double rl = sqrt(el / ns), rr2 = sqrt(er / ns), mx = rl > rr2 ? rl : rr2, mn = rl > rr2 ? rr2 : rl;
            if (mx < 0.003) quiet_c++; else if (mn < mx / 6) one++; if (zc * 1000 / ns > 260) noisy++;
            if (k < 3) printf("  CHAOS %d: L %.3f R %.3f zc %ld/1000, %u devices, OUT %d dB, %s\n", k, rl, rr2, zc * 1000 / ns, dev_count(), devs[D_OUT].p[0], ui.card_l[0]); }
          CHECK(peak <= 0.8913 && !nan_count, "CHAOS roll %d: peak %.3f nan %ld", k, peak, nan_count); peak = 0; sumsq = 0; nsamp = 0; nan_count = 0; }
        printf("CHAOS x40: quiet %d, one side %d, noisy %d, gave up after 6 tries %d\n", quiet_c, one, noisy, gaveup);
        CHECK(quiet_c <= 2 && one <= 2 && noisy <= 2, "CHAOS still too chaotic"); (void)tries; }
      shot(dir, "31-glo-chaos");
      ui.gtype = GT_INIT; press(BTN_SEL); CHECK(dev_count() == 0 && devs[D_OUT].used, "INIT: not only the OUTPUT");
      shot(dir, "31b-glo-init");
      hold(BTN_HOME); CHECK(dev_count() > 0, "undo after INIT");
      press(BTN_GLO);
      printf("new patches: quiet %d/36 (VOICE + COMPLEX); devices %u cables %u\n", quiet, dev_count(), ncab);
      CHECK(quiet <= 2, "too many quiet new patches: %d", quiet); }

    /* SAVE: a patch, names, a reload, the settings, a power cut */
    { static uint8_t before[PB_MAX]; uint32_t l0, l1;
      press(BTN_SAVE); CHECK(ui.page == PG_SAVE, "SAVE page");
      turn(2, 2);                                       /* patch 3 */
      turn(4, 1); turn(3, 1); turn(4, 2);               /* rename: "PATCH 3" -> letters */
      shot(dir, "32-save");
      l0 = patch_pack(before, PB_MAX);
      press(BTN_SEL); printf("save: %s\n", ui.toast);
      CHECK(pat_saved(2), "patch not saved");
      press(BTN_SEL); printf("save again: %s\n", ui.toast); press(BTN_SEL); printf("  then: %s\n", ui.toast);
      shot(dir, "33-save-saved");
      press(BTN_HOME); patch_default();
      press(BTN_SAVE); ui.sproj = 0; ui.spat = 2; turn(5, 1); press(BTN_SEL); printf("load: %s\n", ui.toast);
      l1 = patch_pack(pb_buf, PB_MAX);
      CHECK(l0 == l1 && !memcmp(before, pb_buf, l0), "loaded patch differs from saved (%u vs %u bytes)", l0, l1);
      CHECK(!eng_play, "a loaded patch should be stopped");
      printf("patch size %u bytes of %u\n", l0, PB_MAX);
      /* a reboot: scan the flash again */
      ui.lights = 0; ui.set_dirty = 1; settings_save(); ui.lights = 1;
      memset(bs_sec, 0, sizeof bs_sec); bs_scan(); names_load(); settings_load();
      CHECK(pat_saved(2) && !ui.lights, "after reboot: patch %d lights %d", pat_saved(2), ui.lights);
      printf("after reboot: patch 3 named '%s'\n", pat_name[2]);
      ui.lights = 1;
      /* a power cut in the middle of saving patch 3 again: the old one must survive */
      { uint32_t lb; patch_default(); cut_after = 2; ui.sproj = 0; ui.spat = 2; ui.sover = 1; press(BTN_SEL); cut_after = -1;
        printf("save with power cut: %s (cuts %d)\n", ui.toast, cuts);
        memset(bs_sec, 0, sizeof bs_sec); bs_scan();
        CHECK(bs_read(2, pb_buf, &lb) == 0 && lb == l0 && !memcmp(before, pb_buf, l0), "the old patch didn't survive the power cut"); }
      /* many saves: the store wraps round its sectors without losing records */
      { int k; for (k = 0; k < 300; k++) { ui.spat = (uint8_t)(k % 8); ui.sproj = (uint8_t)(k / 8 % 8); ui.sover = 1; save_patch(); }
        memset(bs_sec, 0, sizeof bs_sec); bs_scan(); { int c = 0; uint32_t id; for (id = 0; id < 64; id++) c += pat_saved(id); printf("after 300 saves: %d patches readable\n", c); CHECK(c == 64, "records lost"); } }
      press(BTN_HOME); }

    /* full: 24 devices, the biggest patch still saves */
    { int k; uint32_t l; patch_reset_devs(); for (k = 0; k < 30; k++) dev_add(k % 2 ? T_XY : T_MTX);
      printf("devices %u, output buffers free %u\n", dev_count(), ob_free());
      for (k = 0; k < MAXCAB; k++) cab_add(2 + k % 20, 0, 2 + (k + 1) % 20, k % 6);
      l = patch_pack(pb_buf, PB_MAX); printf("24 sequencers + %u cables: %u bytes\n", ncab, l); CHECK(l > 0, "the biggest patch doesn't fit");
      route_build(); run(200); report("24 sequencers"); }

    /* stress: feedback, resonance, top frequencies */
    patch_default();
    add_type(T_ECHO); press(BTN_SEL); add_type(T_REV); press(BTN_SEL); add_type(T_FBANK); press(BTN_SEL);
    press(BTN_PLAY); if (!eng_play) press(BTN_PLAY);
    { int e = find(T_ECHO, 0), r = find(T_REV, 0), f = find(T_FBANK, 0);
      devs[e].p[1] = 110; devs[e].p[0] = 10; devs[e].p[4] = 100;
      devs[r].p[1] = 99; devs[r].p[2] = 0; devs[r].p[3] = 100; devs[r].p[4] = 6;
      devs[f].p[8] = 300; devs[f].p[9] = 12; for (i = 0; i < 8; i++) devs[f].p[i] = 100;
      for (i = 0; i < MAXDEV; i++) if (devs[i].used && devs[i].type == T_GEN) { devs[i].p[0] = 200000; devs[i].amt[1] = 100; devs[i].p[4] = 0; }
      devs[D_OUT].p[0] = 0; }
    run(3000); report("stress: echo 110%, reverb 99%, bank Q 30 +12 dB");

    /* ===================================================================== v0.9 */
    /* TIME: 120 BPM, equal steps, the units, a ratio, EVEN, SEL + PLAY from the top */
    { int tm; uint32_t e; char b[32];
      patch_default(); eng_play = 0; press(BTN_PLAY); CHECK(eng_play, "PLAY");
      tm = find(T_TIME, 0);
      e = out_edges(tm, 0, 1379); printf("TIME at 120 BPM: %u steps in 4 s\n", e);
      CHECK(e >= 31 && e <= 33, "TIME 120 BPM: %u steps in 4 s (32 expected)", e);
      time_rate_txt(b, &devs[tm]); printf("RATE shows '%s'\n", b); CHECK(!strcmp(b, "120.0 BPM"), "BPM text");
      devs[tm].p[2] = 1; time_rate_txt(b, &devs[tm]); CHECK(!strcmp(b, "8.00 HZ"), "HZ text '%s'", b);
      devs[tm].p[2] = 0; time_rate_txt(b, &devs[tm]); CHECK(!strcmp(b, "125.0 MS"), "MS text '%s'", b);
      devs[tm].p[2] = 2; time_rate_step(&devs[tm], 1, 0); time_rate_txt(b, &devs[tm]); CHECK(!strcmp(b, "121.0 BPM"), "BPM +1 '%s'", b);
      time_rate_step(&devs[tm], -1, 0);
      open_dev((uint32_t)tm, 0); ui.step = 2; turn(2, 4); CHECK(devs[tm].step[1][2] == 8, "RATIO x2");
      shot(dir, "40-time-steps");
      turn(3, 1); CHECK(devs[tm].step[1][2] == 4, "EVEN");
      press(BTN_EDIT); shot(dir, "41-time-clock");
      ui_buttons(1u << BTN_SEL, 0); turn(3, 1); ui_buttons(0, 1u << BTN_SEL);
      time_rate_txt(b, &devs[tm]); CHECK(!strcmp(b, "120.1 BPM"), "SEL held: fine (%s)", b);
      time_rate_step(&devs[tm], -1, 1);
      run(100); ui_buttons(1u << BTN_SEL, 0); ui_buttons(1u << BTN_PLAY, 0); ui_buttons(0, 1u << BTN_PLAY); ui_buttons(0, 1u << BTN_SEL);
      run(1); CHECK(devs[tm].at == 0 && eng_play, "SEL + PLAY: from the top (at %u)", devs[tm].at); }

    /* SEL tap on PULSES: a step on / off */
    { int ps = find(T_PULSES, 0); int16_t was; open_dev((uint32_t)ps, 0); ui.step = 1; was = devs[ps].step[0][1];
      press(BTN_SEL); CHECK(devs[ps].step[0][1] == !was, "SEL didn't switch the step"); press(BTN_SEL); }

    /* MIDI clock in: TIME SYNC MIDI follows 24 clocks a beat; Start / Stop; then the clock out and SYNC OUT */
    { int tm = find(T_TIME, 0), k; uint32_t e = 0, f8 = 0, st = 0, sp = 0, pulses = 0; float last = 0;
      eng_play = 0; devs[tm].p[TP_SYNC] = 1; devs[tm].p[TP_DIV] = 1;   /* 1/16 */
      devs[tm].p[TP_RATE] = 40000;                                     /* (its own rate: slow, 37.5 BPM) */
      midi_in_put(0xFA, 2);
      for (k = 0; k < 2000; k++) {                                     /* 140 BPM: a clock every 17.86 ms = 6.07 blocks */
          uint32_t i;
          if (k % 6 == 0 || k % 85 == 0) midi_in_put(0xF8, 2);         /* (~24.3 clocks a beat: near enough) */
          bench_render(L, R, HALF_FRAMES);
          for (i = 0; i < HALF_FRAMES; i++) { float v = OBUF(tm, 0)[i]; e += v > 0.5f && last <= 0.5f; last = v; }
      }
      printf("MIDI clock in (TRS), TIME SYNC MIDI 1/16: %u steps in 5.8 s, est %.0f samples/clock\n", e, clk_est);
      CHECK(eng_play, "MIDI Start didn't start PLAY");
      CHECK(e >= 57 && e <= 62, "TIME didn't follow the MIDI clock (%u steps, 60 expected)", e);
      midi_in_put(0xFC, 1); run(2); CHECK(!eng_play, "MIDI Stop");
      set_clkin = 2; midi_in_put(0xFA, 2); run(2); CHECK(!eng_play, "CLOCK IN = USB took a TRS Start");
      set_clkin = 3;
      /* clock out: internal, 120 BPM: 48 clocks in 2 s */
      for (k = 0; k < 400; k++) run(1);                                /* (the incoming clock dies away) */
      devs[tm].p[TP_SYNC] = 0; devs[tm].p[TP_RATE] = TIME_RATE_DEF;
      set_sync = 2; mout_n = 0; press(BTN_PLAY);
      { float ls = 0.0f; for (k = 0; k < 690; k++) { uint32_t i; int sy; bench_render(L, R, HALF_FRAMES); sy = bench_sync_out(L, R, HALF_FRAMES); for (i = 0; i < HALF_FRAMES; i++) { pulses += sy && R[i] > 0.5f && ls <= 0.5f; ls = R[i]; } } }
      for (k = 0; k < (int)mout_n; k++) { uint32_t b = (mout[k] >> 8) & 0xFF; f8 += b == 0xF8; st += b == 0xFA; sp += b == 0xFC; }
      printf("clock out at 120 BPM in 2 s (96 expected): %u clocks, start %u; SYNC OUT 2 PPQN: %u pulses\n", f8, st, pulses);
      CHECK(f8 >= 94 && f8 <= 97 && st == 1, "clock out: %u clocks (96 expected), %u starts", f8, st);
      CHECK(pulses >= 7 && pulses <= 9, "SYNC OUT 2 PPQN: %u pulses in 2 s", pulses);
      press(BTN_PLAY); run(2); for (k = 0; k < (int)mout_n; k++) sp += ((mout[k] >> 8) & 0xFF) == 0xFC; CHECK(sp == 1, "clock out: Stop");
      set_sync = 0; }

    /* ENVELOPE AR: held at the top while the gate is high, then released; its page shows ATTACK + RELEASE only */
    { int ev; patch_reset_devs(); ev = dev_add(T_IMP); { int kb = dev_add(T_KEYS); cab_add(kb, 0, ev, 0); }
      devs[ev].p[5] = 3; devs[ev].p[0] = 5; devs[ev].p[3] = 100; route_build();
      ui_keys(1, 0); run(100); CHECK(OBUF(ev, 0)[0] > 0.99f, "AR: not held at the top (%.3f)", OBUF(ev, 0)[0]);
      ui_keys(0, -1); run(30); CHECK(OBUF(ev, 0)[0] < 0.5f, "AR: no release");
      { sect_t tmp; const sect_t *sc = dev_sect(&devs[ev], 0, &tmp); CHECK(sc->n == 2 && sc->item[1] == 3, "AR section"); }
      open_dev((uint32_t)ev, 0); shot(dir, "42-env-ar");
      devs[ev].p[5] = 0; { sect_t tmp; CHECK(dev_sect(&devs[ev], 0, &tmp)->item[1] == 1, "AD section"); } }

    /* ECHO and REVERB types, ROTARY: stressed, never over -1 dB, never NaN */
    { int t, k;
      for (t = 0; t < 4; t++) for (k = 0; k < 4; k++) {
        int g, x, n, kb; char w[48];
        patch_reset_devs(); g = dev_add(T_GEN); n = dev_add(T_NOISE); x = dev_add(k == 0 ? T_ECHO : k == 1 ? T_REV : T_ROT); kb = dev_add(T_KEYS);
        devs[g].p[3] = 2; cab_add(g, 0, x, 0); cab_add(n, 0, x, 0);
        if (k == 0) { devs[x].p[6] = t; devs[x].p[1] = 110; devs[x].p[0] = 40; devs[x].p[4] = 100; cab_add(x, 2, (int)D_OUT, 0); cab_add(x, 3, (int)D_OUT, 1); }
        else if (k == 1) { devs[x].p[5] = t; devs[x].p[1] = 99; devs[x].p[2] = 0; devs[x].p[3] = 100; devs[x].p[4] = 6; cab_add(x, 0, (int)D_OUT, 0); cab_add(x, 1, (int)D_OUT, 1); }
        else { devs[x].p[0] = t < 3 ? t : 1; devs[x].p[3] = 100; devs[x].p[4] = 100; devs[x].p[5] = 6; cab_add(kb, 1, x, 2); cab_add(x, 0, (int)D_OUT, 0); cab_add(x, 1, (int)D_OUT, 1); }
        if (k == 3) break;
        devs[D_OUT].p[0] = 0; route_build(); run(1500);
        snprintf(w, sizeof w, "%s %s", TYPES[devs[x].type].name, k == 0 ? ECHO_TYPES[t] : k == 1 ? REV_TYPES[t] : ROT_SPEEDS[t < 3 ? t : 1]);
        report(w); CHECK(last_rms > 0.01, "%s: silent", w);
        if (t == 1) { open_dev((uint32_t)x, 0); { char nm[32]; snprintf(nm, sizeof nm, "43-%s", TYPES[devs[x].type].name); shot(dir, nm); } } }
      /* ping-pong: L and R take turns */
      { int g, x, e; double l = 0, r = 0; uint32_t i, b;
        patch_reset_devs(); g = dev_add(T_GEN); e = dev_add(T_IMP); x = dev_add(T_ECHO); { int p = dev_add(T_PULSE); cab_add(p, 0, e, 0); devs[p].p[0] = 5; }
        devs[e].p[1] = 30; { int a = dev_add(T_AMP); devs[a].p[0] = 0; cab_add(g, 0, a, 0); cab_add(e, 0, a, 1); cab_add(a, 0, x, 0); }
        devs[x].p[6] = 3; devs[x].p[3] = 100; devs[x].p[0] = 300; cab_add(x, 2, (int)D_OUT, 0); cab_add(x, 3, (int)D_OUT, 1); devs[D_OUT].p[3] = 0; route_build();
        for (b = 0; b < 600; b++) { bench_render(L, R, HALF_FRAMES); for (i = 0; i < HALF_FRAMES; i++) { l += L[i] * L[i]; r += R[i] * R[i]; } }
        printf("PING-PONG: L %.2f R %.2f\n", l, r); CHECK(l > 1 && r > 1, "ping-pong: one side silent"); } }

    /* MIXER OUT 1..4 into the OUTPUT's 3 and 4 */
    { int g, m; double s3 = 0; uint32_t i, b; patch_reset_devs(); g = dev_add(T_GEN); m = dev_add(T_MIX);
      cab_add(g, 0, m, 2); cab_add(m, 4, (int)D_OUT, 2); cab_add(m, 0, (int)D_OUT, 0); route_build();
      for (b = 0; b < 50; b++) { bench_render(L, R, HALF_FRAMES); for (i = 0; i < HALF_FRAMES; i++) s3 += eng_out3[i] * eng_out3[i]; }
      CHECK(s3 > 0.1, "OUTPUT 3 silent with MIXER OUT 3 into it");
      { static int32_t q[2 * HALF_FRAMES]; int32_t mx = 0; bench_out34(q, HALF_FRAMES, 8388607.0f * 0.5f); for (i = 0; i < 2 * HALF_FRAMES; i++) if (q[i] > mx) mx = q[i]; CHECK(mx > 100000, "USB 3 / 4 words"); }
      open_dev((uint32_t)m, 3); shot(dir, "44-mixer-outs"); open_dev(D_OUT, 1); shot(dir, "45-output-in"); }

    /* a v0.8 patch: loads, its TIME keeps its rhythm (MS steps -> ratios), the LFO on the OUTPUT's LEVEL stays there */
    { int tm, c, lv = 0; uint32_t i;
      CHECK(patch_unpack(V08_PATCH, sizeof V08_PATCH) == 0, "v0.8 patch didn't load");
      tm = find(T_TIME, 0);
      printf("v0.8 TIME: rate %d (10 us), ratios", devs[tm].p[TP_RATE]); for (i = 0; i < 8u; i++) printf(" %d", devs[tm].step[1][i]); printf("\n");
      CHECK(devs[tm].p[TP_RATE] == 25000 && devs[tm].step[1][3] == 8 && devs[tm].step[1][1] == 2, "v0.8 TIME rhythm");
      for (c = 0; c < (int)ncab; c++) { if (cabs[c].dd == (int)D_OUT && cabs[c].di == (int8_t)OUT_NIN) lv |= 1; if (cabs[c].dd == (int)D_OUT && (cabs[c].di == 2 || cabs[c].di == 3)) lv |= 2; }
      lv = lv == 1;                                   /* (v0.8's input 2, LEVEL, is v0.9's 4; nothing lands on 3 or 4) */
      if (!lv || devs[D_OUT].amt[OUT_NIN] != -40) dump("v0.8 patch");
      CHECK(lv && devs[D_OUT].amt[OUT_NIN] == -40, "v0.8 OUTPUT LEVEL cable %d / amount %d", lv, devs[D_OUT].amt[OUT_NIN]);
      press(BTN_PLAY); if (!eng_play) press(BTN_PLAY); run(1000); report("v0.8 patch in v0.9"); CHECK(last_rms > 0.01, "v0.8 patch silent"); }

    /* SysEx: FX sends the slot, the bytes come back, the card, SEL loads it: the same patch */
    { static uint8_t sent[PB_MAX]; uint32_t l0, l1, i, st = 0, parts = 0;
      patch_default(); add_type(T_XY); press(BTN_SEL); l0 = patch_pack(sent, PB_MAX);
      press(BTN_SAVE); ui.sproj = 1; ui.spat = 0; ui.sover = 1; press(BTN_SEL);   /* saved in project 2, patch 1 */
      host_sx_n = 0; press(BTN_FX); printf("FX on SAVE: %s, %u SysEx bytes\n", ui.toast, host_sx_n);
      patch_default(); press(BTN_HOME);
      for (i = 0; i < host_sx_n; i++) if (host_sx_out[i] == 0xF0) st = i + 1; else if (host_sx_out[i] == 0xF7) { parts++; sysex_frame(host_sx_out + st, i - st); }
      CHECK(parts >= 2 && ui.rx, "SysEx: %u parts, card %d", parts, ui.rx);
      shot(dir, "46-usb-patch-card");
      press(BTN_SEL); l1 = patch_pack(pb_buf, PB_MAX);
      CHECK(l0 == l1 && !memcmp(sent, pb_buf, l0), "SysEx round trip differs (%u vs %u)", l0, l1);
      { uint8_t req[5] = {0x7D, 0x42, 0x4E, 0x02, 127}; host_sx_n = 0; sysex_frame(req, 5); CHECK(host_sx_n > 100, "request: no reply"); } }

    /* WERK: every factory patch builds, plays (PLAY + a key), stays under -1 dB, saves */
    { uint32_t w; press(BTN_SAVE); ui.sproj = WERK_P; ui.ssect = 1; shot(dir, "47-save-werk");
      for (w = 0; w < WERK_N; w++) { uint32_t l; char nm[48];
        ui.spat = (uint8_t)w; press(BTN_SEL); CHECK(dev_count() > 0, "WERK %u empty", w);
        l = patch_pack(pb_buf, PB_MAX); eng_play = 0; press(BTN_PLAY); ui_keys(1u << 12, 12); run(400); ui_keys(0, -1); ui_keys(1u << 16, 16); run(800); ui_keys(0, -1);
        snprintf(nm, sizeof nm, "WERK %u %s (%u B)", w + 1, WERK_NAME[w], l); report(nm); CHECK(last_rms > 0.01, "%s: too quiet", nm);
        press(BTN_SAVE); }
      press(BTN_SAVE); ui.sproj = 0; ui.ssect = 1; press(BTN_GLO); printf("name roll: '%s'\n", pat_name[ui.spat]); shot(dir, "48-save-name-roll");
      CHECK(pat_name[ui.spat][0] && strlen(pat_name[ui.spat]) <= NAME_N, "name roll"); press(BTN_HOME); }

    /* ADD after the selected device: a MIXER on OSC 2 takes both OSCs and goes into the FILTER */
    { int o1, o2, fl, mx, ok1 = 0, ok2 = 0, okf = 0; uint32_t c;
      patch_default(); ui.autop = 1; o2 = find(T_GEN, 1); o1 = find(T_GEN, 0); fl = find(T_FILT, 0);
      cab_add(o2, 0, fl, 0); route_build();
      open_dev((uint32_t)o2, 0); press(BTN_ARP); CHECK(ui.actx == o2, "ADD: no context");
      for (c = 0; c < NFAM; c++) { uint32_t i; for (i = 0; i < FAM_N[c]; i++) if (FAM_TYPES[c][i] == T_MIX) { ui.afam = (uint8_t)c; ui.asel = (uint8_t)i; } }
      shot(dir, "49-add-after-osc2"); press(BTN_SEL); shot(dir, "50-connect-mixer"); CHECK(cn.on, "no CONNECT? card");
      press(BTN_SEL); mx = find(T_MIX, 0); dump("mixer after OSC 2");
      for (c = 0; c < ncab; c++) { if (cabs[c].sd == o1 && cabs[c].dd == mx) ok1 = 1; if (cabs[c].sd == o2 && cabs[c].dd == mx) ok2 = 1; if (cabs[c].sd == mx && cabs[c].dd == fl && cabs[c].di == 0) okf = 1; }
      for (c = 0; c < ncab; c++) CHECK(!(cabs[c].dd == fl && cabs[c].di == 0 && (cabs[c].sd == o1 || cabs[c].sd == o2)), "an OSC still goes straight into the FILTER");
      CHECK(ok1 && ok2 && okf, "MIXER after OSC 2: %d %d %d", ok1, ok2, okf);
      /* ALGO = family, PRESET = device */
      press(BTN_ARP); ui.afam = 0; ui.asel = 0; turn(1, 1); turn(6, 2); CHECK(ui.afam == 1 && ui.asel == 2, "ALGO / PRESET in ADD (%u %u)", ui.afam, ui.asel); press(BTN_HOME); }

    /* SETTINGS: both groups, kept after a reboot */
    { hold(BTN_GLO); press(BTN_GLO); CHECK(ui.page == PG_SET, "SETTINGS"); shot(dir, "51-settings-panel");
      press(BTN_EDIT); turn(4, 2); turn(2, -1); turn(5, 1); shot(dir, "52-settings-clock-usb");
      CHECK(set_sync == 2 && set_clkin == 2 && ui.usbq == 1, "settings knobs");
      press(BTN_GLO); set_sync = 0; set_clkin = 3; ui.usbq = 0;
      memset(bs_sec, 0, sizeof bs_sec); bs_scan(); settings_load();
      CHECK(set_sync == 2 && set_clkin == 2 && ui.usbq == 1, "settings after a reboot: sync %u in %u usb %u", set_sync, set_clkin, ui.usbq);
      set_sync = 0; set_clkin = 3; ui.usbq = 0; }

    /* ===================================================================== v0.10 */
    /* TIME offers to clock what has no clock */
    { int ps, vs, tm, c, okp = 0, okv = 0;
      patch_reset_devs(); ps = dev_add(T_PULSES); vs = dev_add(T_VOLT); route_build();
      add_type(T_TIME); shot(dir, "60-connect-time"); CHECK(cn.on, "TIME: no CONNECT? card"); press(BTN_SEL);
      tm = find(T_TIME, 0);
      for (c = 0; c < (int)ncab; c++) { if (cabs[c].sd == tm && cabs[c].dd == ps) okp++; if (cabs[c].sd == tm && cabs[c].dd == vs) okv++; }
      CHECK(okp == 2 && okv == 1, "TIME didn't clock PULSES (%d) / VOLTAGE (%d)", okp, okv); }

    /* XFADE: A at 0 %, B at 100 %, INV the opposite */
    { int a, b, x; uint32_t i; double ra = 0, rb = 0, ri = 0;
      patch_reset_devs(); a = dev_add(T_GEN); b = dev_add(T_NOISE); x = dev_add(T_XF);
      cab_add(a, 0, x, 0); cab_add(b, 0, x, 1); cab_add(x, 0, (int)D_OUT, 0); devs[x].p[0] = 0; route_build(); run(20);
      for (i = 0; i < HALF_FRAMES; i++) { double d0 = OBUF(x, 0)[i] - OBUF(a, 0)[i]; ra += d0 * d0; ri += OBUF(x, 1)[i] * OBUF(x, 1)[i] - OBUF(b, 0)[i] * OBUF(b, 0)[i]; }
      CHECK(ra < 1e-3 && fabs(ri) < 0.5, "XFADE at 0 %%: OUT is not A (%.4f), INV not B (%.4f)", ra, ri);
      devs[x].p[0] = 100; run(40);
      for (i = 0; i < HALF_FRAMES; i++) { double d0 = OBUF(x, 0)[i] - OBUF(b, 0)[i]; rb += d0 * d0; }
      CHECK(rb < 1e-3, "XFADE at 100 %%: OUT is not B (%.4f)", rb);
      devs[x].p[0] = 62; run(40); open_dev((uint32_t)x, 0); shot(dir, "61-xfade"); report("XFADE"); }

    /* SWITCH: 8 > 1 steps through its inputs on CLOCK; 1 > 8 sends IN 1 round its outputs; RESET */
    { int sw, pl, k; uint32_t i;
      patch_reset_devs(); sw = dev_add(T_SW); pl = dev_add(T_PULSE);
      devs[pl].p[0] = 100;                              /* 10 Hz */
      for (k = 0; k < 4; k++) { int g = dev_add(T_GEN); devs[g].p[0] = 1000 * (k + 1); cab_add(g, 0, sw, k); }
      cab_add(pl, 0, sw, 8); cab_add(sw, 0, (int)D_OUT, 0); devs[sw].p[1] = 4; devs[sw].p[3] = 0; route_build();
      { int seen[8] = {0}, n = 0; for (k = 0; k < 400; k++) { run(1); if (!seen[devs[sw].at & 7]) { seen[devs[sw].at & 7] = 1; n++; } }
        CHECK(n == 4, "SWITCH 8 > 1 over 4 steps: %d positions", n); }
      { int at = devs[sw].at, g = find(T_GEN, at); double e = 0;
        run(1); for (i = 0; i < HALF_FRAMES; i++) { double d0 = OBUF(sw, 0)[i] - OBUF(g, 0)[i]; e += d0 * d0; }
        printf("SWITCH at %d: OUT vs its input: %.5f\n", at + 1, e); }
      open_dev((uint32_t)sw, 0); shot(dir, "62-switch");
      devs[sw].p[0] = 1; { int k2, any[9] = {0}; for (k2 = 0; k2 < 400; k2++) { run(1); for (i = 1; i <= 4; i++) if (fabs(OBUF(sw, i)[HALF_FRAMES / 2]) > 0.01) any[i] = 1; }
        CHECK(any[1] && any[2] && any[3] && any[4], "SWITCH 1 > 8: not every output got IN 1"); }
      { int r = dev_add(T_KEYS); cab_add(r, 1, sw, 9); route_build(); ui_keys(1, 0); run(3); CHECK(devs[sw].at == 0, "SWITCH RESET (at %u)", devs[sw].at); ui_keys(0, -1); } }

    /* OCT- / OCT+ move the keyboard; PRESET steps through the devices */
    { int kb, o; float p0, p1;
      patch_default(); kb = find(T_KEYS, 0); keys_oct = 0;
      ui_keys(1u << 12, 12); run(4); p0 = OBUF(kb, 2)[0];
      press(BTN_OCTP); run(4); p1 = OBUF(kb, 2)[0];
      CHECK(fabsf(p1 - p0 - 0.2f) < 0.002f, "OCT+: pitch %.3f -> %.3f (one octave = 0.2)", p0, p1);
      press(BTN_OCTP); press(BTN_OCTP); press(BTN_OCTP); CHECK(keys_oct == 3, "OCT +3 limit (%d)", (int)keys_oct);
      press(BTN_OCTM); press(BTN_OCTM); press(BTN_OCTM); press(BTN_OCTM); press(BTN_OCTM); press(BTN_OCTM); press(BTN_OCTM);
      CHECK(keys_oct == -3, "OCT -3 limit"); keys_oct = 0; ui_keys(0, -1);
      o = find(T_GEN, 0); open_dev((uint32_t)o, 0); turn(6, 1); CHECK(ui.page == PG_DEV && ui.cur != (uint32_t)o, "PRESET didn't step to the next device");
      turn(6, -1); CHECK(ui.cur == (uint32_t)o, "PRESET back"); }

    /* THEME: LIGHT, a colour by R G B, defaults; kept after a reboot */
    { press(BTN_HOME); hold(BTN_GLO); press(BTN_GLO); ui.setg = 0; press(BTN_EDIT); press(BTN_EDIT); CHECK(ui.page == PG_SET && ui.setg == 2, "THEME group");
      shot(dir, "63-theme-dark"); turn(1, 1); CHECK(th_mode == 1, "LIGHT");
      turn(2, 1); turn(3, -1); CHECK(th_rgb[1][1][0] == 0x5A - 4, "AUDIO red -4 (%u)", th_rgb[1][1][0]);
      shot(dir, "64-theme-light");
      press(BTN_GLO); press(BTN_GLO);                   /* (MANUAL, back: the settings are kept) */
      th_mode = 0; memset(bs_sec, 0, sizeof bs_sec); bs_scan(); settings_load();
      CHECK(th_mode == 1 && th_rgb[1][1][0] == 0x5A - 4, "theme after a reboot");
      { int f = find(T_FILT, 0); if (f >= 0) { open_dev((uint32_t)f, 0); shot(dir, "65-light-filter"); } }
      press(BTN_HOME); shot(dir, "66-light-home");
      hold(BTN_GLO); press(BTN_GLO); ui.setg = 0; press(BTN_EDIT); press(BTN_EDIT); turn(1, -1); press(BTN_SEL);
      CHECK(th_mode == 0 && th_rgb[0][0][0] == 0xE0, "back to DARK defaults"); press(BTN_GLO); press(BTN_GLO); }

    /* MANUAL: scrolls, chapters */
    { uint32_t ch = 0; hold(BTN_GLO); press(BTN_GLO); press(BTN_GLO); CHECK(ui.page == PG_MAN, "MANUAL");
      printf("MANUAL: %u lines\n", man_n);
      shot(dir, "67-manual"); turn(1, 30); shot(dir, "68-manual-scrolled");
      man_top = 0; while (ch < 10) { uint32_t t = man_top; press(BTN_EDIT); if (man_top <= t) break; ch++; }
      printf("MANUAL: %u lines, %u chapters after the first\n", man_n, ch); CHECK(ch >= 4 && man_top == 0, "MANUAL chapters: %u, then the top (%u)", ch, man_top);
      press(BTN_GLO); CHECK(ui.page != PG_MAN, "GLO: out of the MANUAL"); }

    /* AS LEFT: kept while stopped, back after a reboot (stopped), * while it differs from its slot */
    { static uint8_t want[PB_MAX]; uint32_t lw, lg, w;
      patch_default(); press(BTN_SAVE); ui.sproj = 2; ui.ssect = 1; ui.spat = 4; ui.sover = 1; press(BTN_SEL); press(BTN_HOME);
      CHECK(ui.lastslot == 20 && !ui.pdirty, "saved: slot 20, clean");
      devs[find(T_FILT, 0)].p[0] += 3000; eng_play = 0;
      for (w = 0; w < 8; w++) { fm1_ms += 2100; ui_tick(); }
      CHECK(ui.pdirty, "a change: no *"); shot(dir, "69-home-star");
      lw = patch_pack(want, PB_MAX);
      patch_default(); memset(bs_sec, 0, sizeof bs_sec); bs_scan(); resume_load();
      lg = patch_pack(pb_buf, PB_MAX);
      CHECK(lw == lg && !memcmp(want, pb_buf, lw) && !eng_play, "power-on: not the patch as left");
      CHECK(ui.lastslot == 20, "power-on: its slot");
      auto_tick = 0; ui_tick(); CHECK(ui.pdirty, "power-on: still *"); }

    /* ===================================================================== v0.11 */
    /* REC, stopped: the keys fill the steps of the VOLTAGE on screen, in turn, and play its notes */
    { int vs, tm, i; char b[16];
      patch_reset_devs(); tm = dev_add(T_TIME); vs = dev_add(T_VOLT); cab_add(tm, 1, vs, 0); route_build();
      eng_play = 0; keys_oct = 0; open_dev((uint32_t)vs, 0); ui.step = 0;
      press(BTN_REC); CHECK(ui.rec && ui.rec_seq == vs, "REC didn't arm on the VOLTAGE");
      shot(dir, "70-rec-armed");
      ui_keys(0, 24); ui_keys(0, 19); ui_keys(0, 12); ui_keys(0, 7);
      CHECK(vseq_semis(&devs[vs], devs[vs].step[0][0]) == 12 && vseq_semis(&devs[vs], devs[vs].step[0][1]) == 7 &&
            vseq_semis(&devs[vs], devs[vs].step[0][2]) == 0 && vseq_semis(&devs[vs], devs[vs].step[0][3]) == -5,
            "step record: %d %d %d %d", vseq_semis(&devs[vs], devs[vs].step[0][0]), vseq_semis(&devs[vs], devs[vs].step[0][1]),
            vseq_semis(&devs[vs], devs[vs].step[0][2]), vseq_semis(&devs[vs], devs[vs].step[0][3]));
      CHECK(devs[vs].p[5] == 1 && ui.step == 4 && ui.rec_pos == 4, "QUANT %d, cursor %u", devs[vs].p[5], ui.step);
      shot(dir, "71-rec-steps");
      set_recadv = 2; ui_keys(0, 12); CHECK(ui.rec_pos == 6, "STEP ADVANCE 2"); set_recadv = 1;
      for (i = 0; i < 4; i++) ui_keys(0, 12);
      CHECK(ui.rec_pos == 2, "step record wraps at LENGTH (pos %u)", ui.rec_pos);
      press(BTN_REC); CHECK(!ui.rec, "REC off"); (void)b; }

    /* REC, playing: a knob turned goes into the step playing (a lock); the knob itself stays; the lock plays */
    { int tm, vs, f, nl; int32_t base;
      patch_reset_devs(); tm = dev_add(T_TIME); vs = dev_add(T_VOLT); f = dev_add(T_FILT); cab_add(tm, 1, vs, 0); route_build();
      devs[tm].p[0] = 4; devs[vs].p[0] = 4;
      open_dev((uint32_t)vs, 0); press(BTN_REC); CHECK(ui.rec && ui.rec_seq == vs, "REC on the VOLTAGE");
      eng_play = 1; run(3);
      open_dev((uint32_t)f, 0); ui.sect = 0; base = devs[f].p[0];
      { uint32_t at = devs[vs].at; turn(2, 5); turn(2, 5);
        CHECK(nlocks == 1 && locks[0].dev == f && locks[0].seq == vs && locks[0].step == at, "a lock on step %u (n %u)", at, nlocks);
        CHECK(devs[f].p[0] == base && locks[0].val != base, "the knob changed (%d -> %d), lock %d", base, devs[f].p[0], locks[0].val); }
      shot(dir, "72-rec-playing");
      /* the lock plays on its step only: watch the ISR's view through a probe */
      { int32_t seen_lock = 0, seen_base = 0, k; for (k = 0; k < 200; k++) { run(1); if (devs[f].p[0] != base) seen_lock++; else seen_base++; }
        CHECK(seen_lock == 0, "the knob's own value was left changed after a block"); }
      nl = (int)nlocks;
      { static uint8_t pb2[PB_MAX]; uint32_t l = patch_pack(pb2, PB_MAX); patch_reset_devs(); CHECK(nlocks == 0, "locks after a reset");
        CHECK(patch_unpack(pb2, l) == 0 && (int)nlocks == nl, "locks after save / load: %u of %d", nlocks, nl); }
      f = find(T_FILT, 0); open_dev((uint32_t)f, 0); hold(BTN_REC); printf("REC held: %s\n", ui.toast);
      CHECK(nlocks == 0, "hold REC didn't clear the FILTER's knobs");
      eng_play = 0; ui.rec = 0; }

    /* the lock is what the device plays: a FILTER's cutoff on step 2 only, measured through its output */
    { int tm, vs, n, f, a, b2; double ea = 0, eb = 0; uint32_t i, k;
      patch_reset_devs(); tm = dev_add(T_TIME); vs = dev_add(T_VOLT); n = dev_add(T_NOISE); f = dev_add(T_FILT);
      cab_add(tm, 1, vs, 0); cab_add(n, 0, f, 0); route_build(); devs[tm].p[0] = 2; devs[vs].p[0] = 2;
      a = 0; b2 = 0; lock_set((uint32_t)f, 0, (uint32_t)vs, 1, 20000); devs[f].p[2] = 2;
      devs[n].p[0] = 0; lock_set((uint32_t)f, 0, (uint32_t)vs, 1, 150000);
      eng_play = 1;
      for (k = 0; k < 600; k++) { run(1); for (i = 0; i < HALF_FRAMES; i++) { double v = OBUF(f, 0)[i]; if (devs[vs].at == 1) { ea += v * v; a++; } else { eb += v * v; b2++; } } }
      printf("FILTER with a lock on step 2: %.4f vs %.4f (rms^2)\n", a ? ea / a : 0, b2 ? eb / b2 : 0);
      CHECK(a && b2 && ea / a > 1.5 * (eb / b2), "the lock didn't open the filter on its step");
      eng_play = 0; }

    /* SETTINGS, REC: the mode and the advance are kept */
    { press(BTN_HOME); hold(BTN_GLO); press(BTN_GLO); ui.setg = 0; press(BTN_EDIT); press(BTN_EDIT); press(BTN_EDIT);
      CHECK(ui.page == PG_SET && ui.setg == 3, "REC group"); turn(2, -1); turn(3, 2); shot(dir, "73-settings-rec");
      CHECK(set_recm == 1 && set_recadv == 3, "REC settings %u %u", set_recm, set_recadv);
      press(BTN_GLO); press(BTN_GLO);
      set_recm = 2; set_recadv = 1; memset(bs_sec, 0, sizeof bs_sec); bs_scan(); settings_load();
      CHECK(set_recm == 1 && set_recadv == 3, "REC settings after a reboot"); set_recm = 2; set_recadv = 1; ui.set_dirty = 1; settings_save(); }

    /* a whole backup out and back: the Librarian's messages, the store wiped between */
    { static uint8_t frames[60000]; uint32_t fn = 0, i, st = 0, slots[3] = {3, 10, 63}, k, nrec = 0;
      static uint8_t keep[3][PB_MAX]; uint32_t kl[3];
      for (k = 0; k < 3; k++) { patch_default(); devs[find(T_FILT, 0)].p[0] = 1000 + (int32_t)k * 500;
        ui.sproj = (uint8_t)(slots[k] / 8); ui.spat = (uint8_t)(slots[k] % 8); ui.sover = 1; save_patch();
        g_put(pat_name[slots[k]], k == 0 ? "ALPHA" : k == 1 ? "BRAVO" : "ZULU"); names_dirty = 1; kl[k] = 0; bs_read(slots[k], keep[k], &kl[k]); }
      g_put(proj_name[1], "BACKUPS"); names_dirty = 1;
      for (k = 0; k < 66; k++) { uint8_t req[5] = {0x7D, 0x42, 0x4E, 0x02, (uint8_t)k}; host_sx_n = 0; sysex_frame(req, 5);
        if (host_sx_n > 20 && host_sx_out[7] == k) { memcpy(frames + fn, host_sx_out, host_sx_n); fn += host_sx_n; nrec++; } }
      printf("backup: %u records, %u bytes\n", nrec, fn);
      CHECK(nrec == 66, "backup: %u records (64 patches, names, settings)", nrec);
      memset(nor + BS_BASE, 0xFF, BS_NSEC * 0x1000u); memset(bs_sec, 0, sizeof bs_sec); bs_scan(); names_load();
      CHECK(!pat_saved(3) && !pat_saved(63), "wiped");
      { uint8_t m[5] = {0x7D, 0x42, 0x4E, 0x03, 64}; host_sx_n = 0; sysex_frame(m, 5); }
      CHECK(ui.rx == 2, "restore: no card"); ui_draw(); shot(dir, "74-restore-ask");
      press(BTN_SEL); CHECK(rs.on && ui.rx == 3 && host_sx_n == 7 && host_sx_out[5] == 1, "restore: SEL didn't start it");
      host_sx_n = 0;
      for (i = 0; i < fn; i++) if (frames[i] == 0xF0) st = i + 1; else if (frames[i] == 0xF7) sysex_frame(frames + st, i - st);
      { uint32_t acks = 0, oks = 0; for (i = 0; i + 7 < host_sx_n; i++) if (host_sx_out[i] == 0xF0 && host_sx_out[i + 4] == 0x05) { acks++; oks += host_sx_out[i + 6]; }
        CHECK(acks == 66 && oks == 66, "restore acks %u, ok %u", acks, oks); }
      shot(dir, "75-restoring");
      { uint8_t m[4] = {0x7D, 0x42, 0x4E, 0x06}; sysex_frame(m, 4); }
      CHECK(!rs.on && !ui.rx, "restore didn't end"); printf("restore: %s\n", ui.toast);
      memset(bs_sec, 0, sizeof bs_sec); bs_scan(); names_load();
      for (k = 0; k < 3; k++) { uint32_t l = 0; CHECK(pat_saved(slots[k]) && bs_read(slots[k], pb_buf, &l) == 0 && l == kl[k] && !memcmp(pb_buf, keep[k], l), "slot %u not restored", slots[k]); }
      CHECK(!strcmp(pat_name[10], "BRAVO") && !strcmp(proj_name[1], "BACKUPS"), "names: '%s' '%s'", pat_name[10], proj_name[1]);
      /* no: HOME on the card */
      { uint8_t m[5] = {0x7D, 0x42, 0x4E, 0x03, 1}; host_sx_n = 0; sysex_frame(m, 5); press(BTN_HOME);
        CHECK(!rs.on && host_sx_n == 7 && host_sx_out[5] == 0, "restore: HOME should say no"); } }

    /* the manual: names in green, VT323 20; light theme too */
    { hold(BTN_GLO); press(BTN_GLO); press(BTN_GLO); man_top = 0; shot(dir, "76-manual"); man_chapter(); man_chapter(); man_chapter();
      shot(dir, "77-manual-devices"); man_scroll(40); shot(dir, "78-manual-xy");
      while (man_top < man_n - 1 && MAN_TEXT[man_para[man_top]][1] != '7') man_top++;
      man_scroll(0); shot(dir, "79-manual-thanks");
      th_mode = 1; theme_apply(); man_top = 0; man_chapter(); man_chapter(); man_chapter(); shot(dir, "80-manual-light"); th_mode = 0; theme_apply();
      press(BTN_GLO); }

    /* ===================================================================== v0.12 */
    /* each cable its own amount: two VOLTAGEs into COMPUTER A at 50 % and 100 % */
    { int v1, v2, cm, tm, c1, c2; float sum;
      patch_reset_devs(); tm = dev_add(T_TIME); v1 = dev_add(T_VOLT); v2 = dev_add(T_VOLT); cm = dev_add(T_CMP);
      devs[v1].p[0] = 1; devs[v2].p[0] = 1; devs[v1].step[0][0] = 50; devs[v2].step[0][0] = 30;
      c1 = cab_add(v1, 0, cm, 0); c2 = cab_add(v2, 0, cm, 0); route_build(); run(4);
      { float a = OBUF(v1, 0)[0], b = OBUF(v2, 0)[0]; sum = OBUF(cm, 0)[0];
        CHECK(fabsf(sum - (a + b)) < 1e-4f, "two cables at 100 %%: %.4f vs %.4f", sum, a + b);
        cab_amt_change((uint32_t)c1, -10); run(2); sum = OBUF(cm, 0)[0];
        CHECK(cabs[c1].am == 50 && cabs[c2].am == 100, "amounts %d %d", cabs[c1].am, cabs[c2].am);
        CHECK(fabsf(sum - (0.5f * a + b)) < 1e-4f, "50 %% + 100 %%: %.4f vs %.4f", sum, 0.5f * a + b); }
      { static uint8_t pb2[PB_MAX]; uint32_t l = patch_pack(pb2, PB_MAX); int k, ca = -1, cb = -1;
        patch_unpack(pb2, l);
        for (k = 0; k < (int)ncab; k++) { if (cabs[k].sd == v1) ca = k; if (cabs[k].sd == v2) cb = k; }
        CHECK(ca >= 0 && cb >= 0 && cabs[ca].am == 50 && cabs[cb].am == 100, "after save / load: %d %d", ca >= 0 ? cabs[ca].am : -999, cb >= 0 ? cabs[cb].am : -999);
        /* a v0.11 patch (no 'C'): every cable gets its input's amount */
        l = patch_pack(pb2, PB_MAX); while (l > 4 && pb2[l - 3 - ncab] != 'C') l--; l = l - 3 - ncab;
        patch_unpack(pb2, l);
        for (k = 0; k < (int)ncab; k++) CHECK(cabs[k].am == devs[cm].amt[0], "old patch: cable %d at %d, input %d", k, cabs[k].am, devs[cm].amt[0]); }
      open_dev((uint32_t)cm, 0); { uint8_t kd[12]; uint32_t ns = dev_nsect(&devs[cm], kd), q; for (q = 0; q < ns; q++) if (kd[q] == SK_IN) ui.sect = (uint8_t)q; }
      cab_amt_change(0, -10); shot(dir, "81-cable-amounts"); (void)tm; }

    /* MIDI notes play KEYS (any channel), and the MIDI device: notes, velocity, CCs, LEARN, its channel */
    { int kb, md, k; 
#define MIDI_CH(st, d1, d2, src) do { midi_in_q[mi_w % MQ] = ((st) >> 4) | (uint32_t)(st) << 8 | (uint32_t)(d1) << 16 | (uint32_t)(d2) << 24; midi_in_source[mi_w % MQ] = (src); mi_w++; } while (0)
      patch_reset_devs(); kb = dev_add(T_KEYS); md = dev_add(T_MIDI); route_build(); set_midich = 0; run(2);
      MIDI_CH(0x92, 72, 100, 1); run(2);
      CHECK(OBUF(kb, 0)[0] == 1.0f && fabsf(OBUF(kb, 2)[HALF_FRAMES - 1] - 0.2f) < 0.002f, "KEYS from MIDI: gate %.1f pitch %.3f", OBUF(kb, 0)[0], OBUF(kb, 2)[HALF_FRAMES - 1]);
      CHECK(OBUF(md, 0)[0] == 1.0f && fabsf(OBUF(md, 3)[0] - 100.0f / 127.0f) < 1e-4f && fabsf(OBUF(md, 2)[0] - 0.2f) < 1e-4f, "MIDI: gate %.1f vel %.3f pitch %.3f", OBUF(md, 0)[0], OBUF(md, 3)[0], OBUF(md, 2)[0]);
      MIDI_CH(0x92, 67, 90, 2); run(2); CHECK(fabsf(OBUF(md, 2)[0] - 7.0f / 60.0f) < 1e-4f, "MIDI: last note wins");
      MIDI_CH(0x82, 67, 0, 2); run(2); CHECK(fabsf(OBUF(md, 2)[0] - 0.2f) < 1e-4f && OBUF(md, 0)[0] == 1.0f, "MIDI: legato back to the held note");
      MIDI_CH(0x82, 72, 0, 1); run(2); CHECK(OBUF(md, 0)[0] == 0.0f && OBUF(kb, 0)[0] == 0.0f, "MIDI: notes off: gates down");
      MIDI_CH(0xB0, 74, 64, 1); run(1); CHECK(fabsf(OBUF(md, 6)[0] - 64.0f / 127.0f) < 1e-4f, "CC B (74): %.3f", OBUF(md, 6)[0]);
      MIDI_CH(0xE0, 0, 127, 1); run(1); CHECK(OBUF(md, 4)[0] > 0.98f, "BEND up: %.3f", OBUF(md, 4)[0]);
      devs[md].p[4] = -1; MIDI_CH(0xB5, 20, 99, 1); run(1); ui_tick();
      CHECK(devs[md].p[4] == 20, "LEARN: CC C is %d", devs[md].p[4]); printf("LEARN: %s\n", ui.toast);
      CHECK(fabsf(OBUF(md, 7)[0] - 0.0f) < 1e-4f, "(the CC learned plays from the next block)"); run(1);
      CHECK(fabsf(OBUF(md, 7)[0] - 99.0f / 127.0f) < 1e-4f, "CC C after LEARN: %.3f", OBUF(md, 7)[0]);
      devs[md].p[0] = 4; MIDI_CH(0x90, 60, 100, 1); run(1); CHECK(OBUF(md, 0)[0] == 0.0f, "MIDI CH 4 heard channel 1");
      MIDI_CH(0x93, 60, 100, 1); run(1); CHECK(OBUF(md, 0)[0] == 1.0f, "MIDI CH 4 missed channel 4");
      set_midich = 2; MIDI_CH(0x80, 60, 0, 1); MIDI_CH(0x83, 60, 0, 1); run(1); MIDI_CH(0x90, 64, 100, 1); run(1);
      CHECK(OBUF(kb, 0)[0] == 0.0f, "KEYS on channel 2 played a channel 1 note"); MIDI_CH(0x80, 64, 0, 1);
      set_midich = 0; ui_keys(1u << 12, 12); run(2); CHECK(fabsf(OBUF(kb, 2)[HALF_FRAMES - 1]) < 0.002f, "the panel after MIDI: %.3f", OBUF(kb, 2)[HALF_FRAMES - 1]); ui_keys(0, -1);
      open_dev((uint32_t)md, 0); shot(dir, "82-midi"); ui.sect = 1; shot(dir, "83-midi-cc");
      for (k = 0; k < 4; k++) (void)k; }

    /* LFO SYNC: 1/4 at 120 BPM = 2 Hz; 1 BAR = 0.5 Hz; with MIDI clock, its tempo */
    { int lf, tm; long zc = 0; uint32_t i, b; float prv = 0;
      patch_reset_devs(); tm = dev_add(T_TIME); lf = dev_add(T_TIEF); route_build(); devs[lf].p[4] = 5; eng_play = 1; run(10);
      for (b = 0; b < 3446; b++) { run(1); for (i = 0; i < HALF_FRAMES; i++) { float v = OBUF(lf, 1)[i]; if ((v > 0) != (prv > 0)) zc++; prv = v; } }
      printf("LFO SYNC 1/4 at 120 BPM: %.2f Hz\n", zc / 2.0 / (3446.0 * HALF_FRAMES / FS_F));
      CHECK(fabs(zc / 2.0 / (3446.0 * HALF_FRAMES / FS_F) - 2.0) < 0.1, "LFO SYNC 1/4: %ld crossings", zc);
      devs[tm].p[TP_RATE] = 25000; zc = 0; run(10);
      for (b = 0; b < 3446; b++) { run(1); for (i = 0; i < HALF_FRAMES; i++) { float v = OBUF(lf, 1)[i]; if ((v > 0) != (prv > 0)) zc++; prv = v; } }
      printf("LFO SYNC 1/4 at 60 BPM: %.2f Hz\n", zc / 2.0 / (3446.0 * HALF_FRAMES / FS_F));
      CHECK(fabs(zc / 2.0 / (3446.0 * HALF_FRAMES / FS_F) - 1.0) < 0.08, "LFO SYNC at 60 BPM: %.2f Hz", zc / 2.0 / (3446.0 * HALF_FRAMES / FS_F));
      open_dev((uint32_t)lf, 0); ui.sect = 1; shot(dir, "84-lfo-sync"); eng_play = 0; }

    /* SETTINGS: REC + MIDI */
    { press(BTN_HOME); hold(BTN_GLO); press(BTN_GLO); ui.setg = 3; turn(4, 3); CHECK(set_midich == 3, "MIDI KEYS channel");
      shot(dir, "85-settings-midi"); press(BTN_GLO); press(BTN_GLO);
      set_midich = 0; memset(bs_sec, 0, sizeof bs_sec); bs_scan(); settings_load(); CHECK(set_midich == 3, "MIDI channel after a reboot");
      set_midich = 0; ui.set_dirty = 1; settings_save(); }

    /* ===================================================================== v1.0.0 */
    /* CHAOS listens one block a half; a heavy try is thrown away and the next one is lighter; 6 heavy: a plain VOICE;
     * a listen too slow on the FM-1 (aud_abort) fails without the mute; OVERLOAD: a card, not kept, gone on a change */
    { int w, n0;
      press(BTN_HOME); if (ui.page != PG_HOME) press(BTN_HOME);
      press(BTN_GLO); ui.gtype = GT_CHAOS;
      listens = 0; heavy_n = 1; press(BTN_SEL); n0 = 0;
      for (w = 0; w < 60 && ui.chaos; w++) { run(30); ui_tick(); n0 += 30; }
      CHECK(!ui.chaos && listens >= 2, "CHAOS after one heavy try: %d listens", listens);
      CHECK(strstr(ui.card_l[2], "LEVEL SET") != NULL, "CHAOS after a heavy try: %s", ui.card_l[2]);
      printf("CHAOS, first try heavy: %d listens, %s, %u devices\n", listens, ui.card_l[2], dev_count());
      listens = 0; heavy_n = 99; press(BTN_SEL);
      for (w = 0; w < 60 && ui.chaos; w++) { run(30); ui_tick(); }
      CHECK(!ui.chaos && listens == 6, "CHAOS all heavy: %d listens", listens);
      CHECK(strstr(ui.card_l[2], "PLAIN VOICE") != NULL, "CHAOS all heavy: %s", ui.card_l[2]);
      CHECK(!aud_on && eng_overload == 0, "CHAOS all heavy: still listening or muted");
      printf("CHAOS, all heavy: %s / %s, %u devices\n", ui.card_l[0], ui.card_l[2], dev_count());
      heavy_n = 0;
      listens = 0; press(BTN_SEL); run(20); CHECK(aud_on, "listening"); aud_abort(); CHECK(!aud_on && aud_done, "aud_abort");
      CHECK(eng_aud == 0, "aud_abort left the engine listening");
      for (w = 0; w < 60 && ui.chaos; w++) { run(30); ui_tick(); }
      CHECK(!ui.chaos && listens >= 2, "CHAOS after an abort: %d listens", listens);
      press(BTN_GLO);
      /* one listen = AUD_BLOCKS halves (0.44 s) */
      listens = 0; press(BTN_GLO); press(BTN_SEL); w = 0; while (aud_on && w < 1000) { run(1); w++; }
      CHECK(w == (int)AUD_BLOCKS, "a listen took %d halves", w); for (w = 0; w < 60 && ui.chaos; w++) { run(30); ui_tick(); } press(BTN_GLO);
      /* OVERLOAD */
      { uint32_t lm = auto_ms; uint16_t ac;
        eng_overload = 1; ui.card = 0; ui_tick();
        CHECK(ovl_ms == fm1_ms, "no OVERLOAD box");
        shot(dir, "86-overload");
        devs[D_OUT].p[0] -= 1; ac = auto_crc; eng_play = 0;
        for (w = 0; w < 4; w++) { fm1_ms += 11000; ui_tick(); }
        CHECK(auto_crc == ac, "an overloaded patch was kept for the next power-on"); (void)lm;
        route_build(); CHECK(eng_overload == 0, "OVERLOAD stayed after the patch changed"); ui_tick(); } }

    /* render cost per device type (the computer's, as a guide: relative to OSC) */
    { int t; double base = 0;
      for (t = 1; t < T_COUNT; t++) { clock_t c0; int d, k; if (t == T_OUT || t == T_SCOPE) continue;
        patch_reset_devs(); d = dev_add((uint32_t)t); route_build(); c0 = clock(); for (k = 0; k < 4000; k++) bench_render(L, R, HALF_FRAMES);
        { double us = (double)(clock() - c0) / CLOCKS_PER_SEC * 1e6 / 4000; if (t == T_GEN) base = us; if (base > 0) printf("  %-10s %5.2f x OSC\n", TYPES[t].name, us / base); }
        (void)d; } }
    printf("%s: %d failures\n", fails ? "FAILED" : "OK", fails);
    return fails != 0;
}
