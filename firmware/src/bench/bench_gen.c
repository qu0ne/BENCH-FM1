/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the M-VAVE FM-1. Copyright (C) 2026 Stephen (BENCH).
 * bench_gen.c (v0.9): new patches from nothing, and the factory patches (WERK). Included by bench_ui.c.
 *  GLO's pop-up builds a whole patch of a kind:
 *   VOICE    a classic two-oscillator synth: two OSC into a low-pass FILTER and an AMP, an ADSR on both, maybe an LFO
 *            and an echo or reverb
 *   COMPLEX  West Coast: a modulator OSC frequency-modulating a carrier, its depth swept by the envelope, through a
 *            low-pass gate (FILTER + AMP opened together by a short envelope), random voltages from S&H, spring reverb
 *   CHAOS    v0.8's DICE on the whole patch (anything, still safe)
 *   INIT     an empty patch: only the OUTPUT
 *  and how it is played: KEYS (the keys play it), SEQ (TIME, PULSES and VOLTAGE play it: press PLAY), BOTH.
 *  The keys: key 12 (F4) is the oscillators' own frequency, so an OSC at 349.2 Hz plays in tune. */
#define F4 3492                                         /* 349.2 Hz: key 12 plays the OSC's own pitch */
static void gc(int sd, int so, int dd, int di)          /* a cable (both ends must exist) */
{
    if (sd >= 0 && dd >= 0 && !cab_exists(sd, so, dd, di, -1))
        cab_add(sd, so, dd, di);
}
static void gamt(int d, uint32_t in, int32_t a)
{
    if (d >= 0)
        in_amt_set((uint32_t)d, in, a);                 /* (v0.12: its cables too) */
}
#define KNOB_IN(d, k) (TYPES[devs[d].type].nin + (k))   /* a knob's own input */

/* the players: the keys, and / or TIME -> PULSES (gates) + VOLTAGE (notes, in a scale). Returns the gate source */
static void gen_players(uint32_t play, int env, int osc1, int osc2, int slow, int16_t scale)
{
    if (play != GP_SEQ) {
        int kb = dev_add(T_KEYS);
        gc(kb, 0, env, 0);                              /* GATE -> the envelope */
        gc(kb, 2, osc1, 0);                             /* PITCH -> the oscillators */
        gc(kb, 2, osc2, 0);
    }
    if (play != GP_KEYS) {
        int tm = dev_add(T_TIME), ps = dev_add(T_PULSES), vs = dev_add(T_VOLT);
        uint32_t i;
        if (tm < 0 || ps < 0 || vs < 0)
            return;
        devs[tm].p[TP_RATE] = slow ? rrange(15000, 25000) : rrange(9375, 15000);   /* 60..100 / 100..160 BPM */
        devs[tm].p[0] = rr(2) ? 16 : 8;
        devs[ps].p[0] = devs[tm].p[0];
        devs[vs].p[0] = rr(3) ? devs[tm].p[0] : rrange(5, 7);   /* (sometimes a phrase of another length) */
        devs[ps].p[1] = rrange(30, 75);
        devs[vs].p[5] = 2;                              /* QUANT: SCALE */
        devs[vs].p[6] = scale;
        devs[vs].p[2] = rrange(5, 60);
        for (i = 0; i < 16u; i++) {
            devs[ps].step[0][i] = (int16_t)(i == 0u || rr(100) < 62u);
            devs[ps].step[1][i] = (int16_t)(rr(100) < 12u ? rrange(2, 3) : 1);
            devs[vs].step[0][i] = (int16_t)(rr(100) < 30u ? 0 : rrange(-20, 20));
            devs[tm].step[1][i] = 4;
        }
        gc(tm, 1, ps, 0);
        gc(tm, 2, ps, 1);
        gc(tm, 1, vs, 0);
        gc(ps, 1, env, 0);                              /* GATE -> the envelope (its length is heard) */
        gc(vs, 0, osc1, 0);
        gc(vs, 0, osc2, 0);
    }
}

/* an echo or a reverb after the AMP, sometimes; returns what feeds the OUTPUT (L, and R) */
static void gen_space(int src, int pick)                /* pick: 0 none, 1 echo, 2 reverb */
{
    int fx = -1;
    if (pick == 1 && (fx = dev_add(T_ECHO)) >= 0) {
        devs[fx].p[6] = (int32_t)rr(4);                 /* TAPE BBD DIGITAL PING-PONG */
        devs[fx].p[0] = rrange(180, 480);
        devs[fx].p[1] = rrange(25, 60);
        devs[fx].p[3] = rrange(20, 40);
        gc(src, 0, fx, 0);
        gc(fx, 2, (int)D_OUT, 0);
        gc(fx, 3, (int)D_OUT, 1);
    } else if (pick == 2 && (fx = dev_add(T_REV)) >= 0) {
        devs[fx].p[5] = (int32_t)rr(4);                 /* CHAMBER PLATE SPRING HALL */
        devs[fx].p[1] = rrange(40, 80);
        devs[fx].p[3] = rrange(20, 40);
        gc(src, 0, fx, 0);
        gc(fx, 0, (int)D_OUT, 0);
        gc(fx, 1, (int)D_OUT, 1);
    } else {
        gc(src, 0, (int)D_OUT, 0);                      /* (MONO: L to both sides) */
    }
    gc(src, 0, 0, 0);                                   /* -> the SCOPE */
}

static void gen_voice(uint32_t play)
{
    static const int16_t DET[6] = {0, 0, 0, 700, -1200, 1200};   /* OSC 2: detuned, or a fifth / an octave away */
    int o1, o2, fl, ev, amp, lf;
    int32_t base = rr(3) ? F4 / 2 : F4, d = DET[rr(6)];
    patch_reset_devs();
    o1 = dev_add(T_GEN);
    o2 = dev_add(T_GEN);
    fl = dev_add(T_FILT);
    ev = dev_add(T_IMP);
    amp = dev_add(T_AMP);
    devs[o1].p[0] = base;
    devs[o1].p[3] = 2;                                  /* SAW */
    devs[o1].p[2] = rrange(5, 30);
    devs[o1].p[4] = -6;
    devs[o2].p[0] = d == 700 ? base * 3 / 2 : d == -1200 ? base / 2 : d == 1200 ? base * 2 : base;
    devs[o2].p[1] = d ? rrange(-4, 4) : (rr(2) ? 1 : -1) * rrange(5, 14);
    devs[o2].p[3] = (int32_t)(rr(3) == 0 ? 1 : rr(2) ? 2 : 3);   /* RECT, SAW, TRI */
    devs[o2].p[2] = rrange(5, 30);
    devs[o2].p[4] = rrange(-10, -5);
    devs[fl].p[2] = 2;                                  /* LOW */
    devs[fl].p[0] = rlog(5000, 22000);
    devs[fl].p[1] = rrange(8, 40);
    devs[ev].p[5] = 1;                                  /* ADSR */
    devs[ev].p[0] = rlog(2, 40);
    devs[ev].p[1] = rlog(120, 600);
    devs[ev].p[2] = rrange(30, 80);
    devs[ev].p[3] = rlog(150, 900);
    devs[amp].p[0] = 0;
    devs[amp].p[2] = -3;
    gc(o1, 0, fl, 0);
    gc(o2, 0, fl, 0);
    gc(ev, 0, fl, 1);
    gamt(fl, 1, rrange(25, 60));
    gc(fl, 0, amp, 0);
    gc(ev, 0, amp, 1);
    if (rr(2) && (lf = dev_add(T_TIEF)) >= 0) {         /* an LFO: vibrato, or the filter breathing */
        devs[lf].p[0] = rlog(3, 60);
        if (rr(2)) {
            gc(lf, 0, o1, 0);
            gc(lf, 0, o2, 0);
            gamt(o1, 0, 1);
            gamt(o2, 0, 1);
        } else {
            gc(lf, 0, fl, 1);
        }
    }
    gen_players(play, ev, o1, o2, 0, (int16_t)rr(3));
    gamt(fl, 1, devs[fl].amt[1]);
    gen_space(amp, (int)rr(5) < 2 ? (int)rr(2) + 1 : 0);
    devs[D_OUT].p[0] = -6;
}

static void gen_complex(uint32_t play)
{
    static const int16_t RAT[7] = {50, 100, 150, 200, 300, 350, 175};   /* the modulator, % of the carrier */
    int car, mod, fl, ev, amp, sh = -1, nz = -1;
    int32_t base = rr(2) ? F4 / 2 : F4, r = RAT[rr(7)];
    patch_reset_devs();
    mod = dev_add(T_GEN);
    car = dev_add(T_GEN);
    fl = dev_add(T_FILT);
    ev = dev_add(T_IMP);
    amp = dev_add(T_AMP);
    devs[car].p[0] = base;
    devs[car].p[3] = rr(3) ? 0 : 3;                     /* SIN, or TRI */
    devs[car].p[4] = -6;
    devs[mod].p[0] = base * r / 100;
    devs[mod].p[1] = rrange(-3, 3);
    devs[mod].p[3] = rr(4) ? 0 : 3;
    devs[mod].p[4] = -30;                               /* the FM depth, opened by the envelope (its LEVEL input) */
    gc(mod, 0, car, 1);                                 /* MOD -> CARRIER FM */
    gamt(car, 1, rrange(35, 90));
    gc(ev, 0, mod, KNOB_IN(mod, 4));
    gamt(mod, KNOB_IN(mod, 4), rrange(30, 50));
    devs[fl].p[2] = 2;                                  /* the low-pass gate: FILTER + AMP opened together */
    devs[fl].p[0] = rlog(2500, 9000);
    devs[fl].p[1] = rrange(6, 14);
    devs[ev].p[5] = 0;                                  /* AD, percussive */
    devs[ev].p[0] = rlog(1, 8);
    devs[ev].p[1] = rlog(150, 1400);
    devs[ev].p[4] = 1;
    devs[amp].p[0] = 0;
    devs[amp].p[2] = -2;
    gc(car, 0, fl, 0);
    gc(ev, 0, fl, 1);
    gamt(fl, 1, rrange(55, 85));
    gc(fl, 0, amp, 0);
    gc(ev, 0, amp, 1);
    if (rr(3) && (sh = dev_add(T_SH)) >= 0 && (nz = dev_add(T_NOISE)) >= 0) {   /* random voltages: the timbre wanders */
        devs[nz].p[1] = -60;                            /* (silent: only S&H hears it) */
        gc(nz, 0, sh, 0);
        gc(sh, 0, mod, 0);
        gamt(mod, 0, rrange(3, 12));
    }
    if (rr(4) == 0) {                                   /* sometimes a ring modulator in the path too */
        int rg = dev_add(T_RING);
        if (rg >= 0) {
            gc(mod, 0, rg, 0);
            gc(car, 0, rg, 1);
            gc(rg, 0, fl, 0);
            devs[rg].p[1] = -6;
        }
    }
    gen_players(play, ev, car, mod, 1, 2);              /* (pentatonic) */
    if (sh >= 0) {                                      /* S&H clocked by the gates, else by an LFO */
        int ps = find_type(T_PULSES, MAXDEV), lf = -1;
        if (ps >= 0)
            gc(ps, 0, sh, 1);
        else if ((lf = dev_add(T_TIEF)) >= 0) {
            devs[lf].p[0] = rlog(5, 40);
            devs[lf].p[1] = 4;                          /* RECT */
            gc(lf, 0, sh, 1);
        }
    }
    gen_space(amp, rr(3) ? 2 : 1);
    if (find_type(T_REV, MAXDEV) >= 0 && rr(2))
        devs[find_type(T_REV, MAXDEV)].p[5] = 2;        /* SPRING, mostly */
    devs[D_OUT].p[0] = -6;
}

/* ================================================================== WERK: the factory patches (read-only, in the
 * firmware: they take no slot). Each is built like the starter patch; SAVE copies one into a project to change it */
static void werk_seq(int tm, int ps, int vs, int32_t rate, const int8_t *on, const int8_t *nt, int32_t len)
{
    uint32_t i;
    devs[tm].p[TP_RATE] = rate;
    devs[tm].p[0] = len;
    devs[ps].p[0] = len;
    devs[vs].p[0] = len;
    devs[vs].p[5] = 2;
    for (i = 0; i < 16u; i++) {
        devs[ps].step[0][i] = on[i] ? 1 : 0;
        devs[ps].step[1][i] = on[i] > 1 ? on[i] : 1;
        devs[vs].step[0][i] = nt[i];
        devs[tm].step[1][i] = 4;
    }
    gc(tm, 1, ps, 0);
    gc(tm, 2, ps, 1);
    gc(tm, 1, vs, 0);
}

static void werk_build(uint32_t w)
{
    int a, b, c, f, e, m, k, t, p, v, x;
    patch_reset_devs();
    switch (w) {
    case 0: {                                           /* SUB BASS: saw + square an octave down, punchy filter */
        a = dev_add(T_GEN); b = dev_add(T_GEN); f = dev_add(T_FILT); e = dev_add(T_IMP); m = dev_add(T_AMP); k = dev_add(T_KEYS);
        devs[a].p[0] = F4 / 2; devs[a].p[3] = 2; devs[a].p[4] = -6; devs[a].p[2] = 10;
        devs[b].p[0] = F4 / 4; devs[b].p[3] = 1; devs[b].p[4] = -7;
        devs[f].p[2] = 2; devs[f].p[0] = 4000; devs[f].p[1] = 22;
        devs[e].p[5] = 1; devs[e].p[0] = 2; devs[e].p[1] = 220; devs[e].p[2] = 45; devs[e].p[3] = 120;
        devs[m].p[0] = 0; devs[m].p[2] = -2;
        gc(a, 0, f, 0); gc(b, 0, f, 0); gc(e, 0, f, 1); gamt(f, 1, 45); gc(f, 0, m, 0); gc(e, 0, m, 1);
        gc(k, 0, e, 0); gc(k, 2, a, 0); gc(k, 2, b, 0);
        gc(m, 0, (int)D_OUT, 0); gc(m, 0, 0, 0);
        break;
    }
    case 1: {                                           /* ZWEI OSZ: two detuned saws, slow ADSR, vibrato, plate */
        a = dev_add(T_GEN); b = dev_add(T_GEN); f = dev_add(T_FILT); e = dev_add(T_IMP); m = dev_add(T_AMP);
        k = dev_add(T_KEYS); c = dev_add(T_TIEF); x = dev_add(T_REV);
        devs[a].p[0] = F4; devs[a].p[3] = 2; devs[a].p[4] = -7; devs[a].p[2] = 25;
        devs[b].p[0] = F4; devs[b].p[1] = 9; devs[b].p[3] = 2; devs[b].p[4] = -7; devs[b].p[2] = 25;
        devs[f].p[2] = 2; devs[f].p[0] = 14000; devs[f].p[1] = 12;
        devs[e].p[5] = 1; devs[e].p[0] = 60; devs[e].p[1] = 500; devs[e].p[2] = 70; devs[e].p[3] = 700;
        devs[m].p[0] = 0; devs[m].p[2] = -3;
        devs[c].p[0] = 52;
        devs[x].p[5] = 1; devs[x].p[1] = 70; devs[x].p[3] = 30;
        gc(a, 0, f, 0); gc(b, 0, f, 0); gc(e, 0, f, 1); gamt(f, 1, 30); gc(f, 0, m, 0); gc(e, 0, m, 1);
        gc(c, 0, a, 0); gc(c, 0, b, 0); gamt(a, 0, 1); gamt(b, 0, 1);
        gc(k, 0, e, 0); gc(k, 2, a, 0); gc(k, 2, b, 0);
        gc(m, 0, x, 0); gc(x, 0, (int)D_OUT, 0); gc(x, 1, (int)D_OUT, 1); gc(m, 0, 0, 0);
        break;
    }
    case 2: {                                           /* SEQ BASS: a resonant 16-step line through a tape echo */
        static const int8_t ON[16] = {1, 0, 1, 1, 0, 1, 2, 0, 1, 0, 1, 1, 1, 0, 3, 1};
        static const int8_t NT[16] = {0, 0, 0, 20, 0, 12, 0, 0, 0, 0, 7, 0, 22, 0, 0, 12};
        a = dev_add(T_GEN); f = dev_add(T_FILT); e = dev_add(T_IMP); m = dev_add(T_AMP);
        t = dev_add(T_TIME); p = dev_add(T_PULSES); v = dev_add(T_VOLT); x = dev_add(T_ECHO);
        devs[a].p[0] = F4 / 2; devs[a].p[3] = 2; devs[a].p[4] = -6;
        devs[f].p[2] = 2; devs[f].p[0] = 3500; devs[f].p[1] = 70;
        devs[e].p[5] = 0; devs[e].p[0] = 1; devs[e].p[1] = 180;
        devs[m].p[0] = 0; devs[m].p[2] = -3;
        werk_seq(t, p, v, 11538, ON, NT, 16);           /* 130 BPM */
        devs[p].p[1] = 45; devs[v].p[6] = 1; devs[v].p[2] = 1;
        devs[x].p[6] = 0; devs[x].p[0] = 346; devs[x].p[1] = 40; devs[x].p[3] = 25;
        gc(a, 0, f, 0); gc(e, 0, f, 1); gamt(f, 1, 70); gc(f, 0, m, 0); gc(e, 0, m, 1);
        gc(p, 1, e, 0); gc(v, 0, a, 0);
        gc(m, 0, x, 0); gc(x, 2, (int)D_OUT, 0); gc(x, 3, (int)D_OUT, 1); gc(m, 0, 0, 0);
        break;
    }
    case 3:                                             /* WEST FM: a complex oscillator and a low-pass gate, keys */
    case 4: {                                           /* BONG SEQ: the same, played by a pentatonic sequence + S&H */
        static const int8_t ON[16] = {1, 0, 0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 0, 1, 0, 0};
        static const int8_t NT[16] = {0, 0, 0, 12, 0, 7, 0, 0, -5, 0, 17, 0, 0, 10, 0, 0};
        b = dev_add(T_GEN); a = dev_add(T_GEN); f = dev_add(T_FILT); e = dev_add(T_IMP); m = dev_add(T_AMP);
        x = dev_add(T_REV);
        devs[a].p[0] = w == 3 ? F4 : F4 / 2; devs[a].p[3] = 0; devs[a].p[4] = -6;
        devs[b].p[0] = (w == 3 ? F4 : F4 / 2) * 7 / 4; devs[b].p[4] = -30;
        gc(b, 0, a, 1); gamt(a, 1, 70);
        gc(e, 0, b, KNOB_IN(b, 4)); gamt(b, KNOB_IN(b, 4), 45);
        devs[f].p[2] = 2; devs[f].p[0] = 4000; devs[f].p[1] = 9;
        devs[e].p[5] = 0; devs[e].p[0] = 2; devs[e].p[1] = w == 3 ? 900 : 450; devs[e].p[4] = 1;
        devs[m].p[0] = 0; devs[m].p[2] = -2;
        devs[x].p[5] = 2; devs[x].p[1] = 65; devs[x].p[3] = 35;
        gc(a, 0, f, 0); gc(e, 0, f, 1); gamt(f, 1, 75); gc(f, 0, m, 0); gc(e, 0, m, 1);
        if (w == 3) {
            k = dev_add(T_KEYS);
            gc(k, 0, e, 0); gc(k, 2, a, 0); gc(k, 2, b, 0);
        } else {
            int sh = dev_add(T_SH), nz = dev_add(T_NOISE);
            t = dev_add(T_TIME); p = dev_add(T_PULSES); v = dev_add(T_VOLT);
            werk_seq(t, p, v, 16667, ON, NT, 16);       /* 90 BPM */
            devs[p].p[1] = 30; devs[v].p[6] = 2;
            devs[nz].p[1] = -60;
            gc(p, 1, e, 0); gc(v, 0, a, 0); gc(v, 0, b, 0);
            gc(nz, 0, sh, 0); gc(p, 0, sh, 1); gc(sh, 0, b, 0); gamt(b, 0, 8);
        }
        gc(m, 0, x, 0); gc(x, 0, (int)D_OUT, 0); gc(x, 1, (int)D_OUT, 1); gc(m, 0, 0, 0);
        break;
    }
    case 5: {                                           /* SEQ PLINK: triangle plucks, a ringing band-pass, ping-pong */
        static const int8_t ON[16] = {1, 1, 0, 1, 1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 2, 0};
        static const int8_t NT[16] = {12, 24, 0, 17, 29, 0, 20, 0, 12, 32, 0, 24, 0, 17, 29, 0};
        a = dev_add(T_GEN); f = dev_add(T_FILT); e = dev_add(T_IMP); m = dev_add(T_AMP);
        t = dev_add(T_TIME); p = dev_add(T_PULSES); v = dev_add(T_VOLT); x = dev_add(T_ECHO);
        devs[a].p[0] = F4 / 2; devs[a].p[3] = 3; devs[a].p[4] = -4;
        devs[f].p[2] = 0; devs[f].p[0] = 9000; devs[f].p[1] = 50;
        devs[e].p[5] = 0; devs[e].p[0] = 1; devs[e].p[1] = 160; devs[e].p[4] = 1;
        devs[m].p[0] = 0; devs[m].p[2] = 0;
        werk_seq(t, p, v, 10714, ON, NT, 16);           /* 140 BPM */
        devs[p].p[1] = 25; devs[v].p[6] = 0;
        devs[x].p[6] = 3; devs[x].p[0] = 321; devs[x].p[1] = 45; devs[x].p[3] = 35;
        gc(a, 0, f, 0); gc(a, 0, m, 0); gc(e, 0, f, 1); gamt(f, 1, 40); gc(f, 0, m, 0); gamt(m, 0, 60); gc(e, 0, m, 1);
        gc(p, 1, e, 0); gc(v, 0, a, 0);
        gc(m, 0, x, 0); gc(x, 2, (int)D_OUT, 0); gc(x, 3, (int)D_OUT, 1); gc(m, 0, 0, 0);
        break;
    }
    case 6: {                                           /* BAND DRONE: a fifth, drifting, slowly filtered, rotary + hall */
        a = dev_add(T_GEN); b = dev_add(T_GEN); c = dev_add(T_TIEF); f = dev_add(T_FILT); x = dev_add(T_ROT);
        k = dev_add(T_REV); e = dev_add(T_TIEF);
        devs[a].p[0] = F4 / 4; devs[a].p[3] = 2; devs[a].p[2] = 60; devs[a].p[4] = -8;
        devs[b].p[0] = F4 * 3 / 8; devs[b].p[3] = 1; devs[b].p[2] = 60; devs[b].p[4] = -10;
        devs[c].p[0] = 1; devs[e].p[0] = 3; devs[e].p[1] = 1;
        devs[f].p[2] = 2; devs[f].p[0] = 6000; devs[f].p[1] = 30;
        devs[x].p[0] = 0; devs[x].p[3] = 30;
        devs[k].p[5] = 3; devs[k].p[1] = 85; devs[k].p[3] = 35;
        gc(a, 0, f, 0); gc(b, 0, f, 0); gc(c, 0, f, 1); gamt(f, 1, 45); gc(e, 0, b, 1); gamt(b, 1, 3);
        gc(f, 0, x, 0); gc(x, 0, k, 0); gc(k, 0, (int)D_OUT, 0); gc(k, 1, (int)D_OUT, 1); gc(f, 0, 0, 0);
        devs[D_OUT].p[0] = -9;
        break;
    }
    default: {                                          /* GEIGER WDR: radiation clicks ringing a filterbank, ring mod, echo */
        a = dev_add(T_GEI); b = dev_add(T_GEN); c = dev_add(T_RING); f = dev_add(T_FBANK); x = dev_add(T_ECHO);
        e = dev_add(T_TIEF);
        devs[a].p[0] = 120; devs[a].p[1] = 60; devs[a].p[2] = 0;
        devs[f].p[8] = 140; devs[f].p[9] = 12;          /* (a high Q: each click rings the bands) */
        devs[b].p[0] = 4400; devs[b].p[3] = 0; devs[b].p[4] = -3;
        devs[e].p[0] = 2; gc(e, 0, b, 0); gamt(b, 0, 15);
        devs[x].p[6] = 1; devs[x].p[0] = 410; devs[x].p[1] = 62; devs[x].p[3] = 40;
        gc(a, 0, c, 0); gc(b, 0, c, 1); gc(c, 0, f, 0); gc(a, 0, f, 0);
        gc(f, 0, x, 0); gc(x, 2, (int)D_OUT, 0); gc(x, 3, (int)D_OUT, 1); gc(f, 0, 0, 0);
        break;
    }
    }
    eng_play = 0;                                       /* PLAY starts it */
    route_build();
}

/* GLO's pop-up: build the kind of patch picked */
static void gen_patch(uint32_t type, uint32_t play)
{
    if (type == GT_VOICE)
        gen_voice(play);
    else if (type == GT_COMPLEX)
        gen_complex(play);
    else
        patch_reset_devs();                             /* INIT (CHAOS rolls through glo_roll) */
    cab_cleanup();
    route_build();
}
