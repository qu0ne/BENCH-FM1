/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the M-VAVE FM-1. Copyright (C) 2026 Stephen (BENCH).
 * bench_midi.h (v0.12): MIDI notes and controllers, from USB and the TRS jack (any channel; MIDI clock stays in
 * bench_clock.c). The audio ISR reads them (clock_midi_in) and keeps one voice per channel: the last note held wins,
 * and letting it go falls back to the one still held (legato, no new trigger); the controllers' last values; the pitch
 * bend. mch[16] is all channels together. KEYS plays from MIDI KEYS' channel (SETTINGS > REC + MIDI), the MIDI device
 * from its own CHANNEL. Included by bench_engine.c before the devices. */
#define MCH 17u
typedef struct { uint8_t held[8], nh, note, vel, gate; uint32_t trig; int16_t bend; uint8_t cc[128]; } mch_t;
static mch_t mch[MCH] BENCH_POOL;
static volatile uint8_t set_midich;              /* MIDI KEYS: 0 ALL, 1 .. 16 (settings) */
static volatile uint8_t keys_from_midi;          /* KEYS follows MIDI (a note came) or the panel (a key was pressed) */
static volatile uint32_t midi_cc_n;              /* controllers moved (CC LEARN, main loop) */
static volatile uint8_t midi_cc_num;
static float clk_beat_smp = FS_F * 0.5f;         /* samples a beat (bench_clock.c): LFO SYNC */
static volatile uint32_t clk_starts;             /* PLAY / Start: a synced LFO begins its cycle */

static void mch_note(mch_t *m, uint32_t note, uint32_t vel)
{
    uint32_t i, k = 0;
    for (i = 0; i < m->nh; i++)
        if (m->held[i] != note)
            m->held[k++] = m->held[i];
    m->nh = (uint8_t)k;
    if (vel) {
        if (m->nh >= 8u) {
            for (i = 1; i < 8u; i++)
                m->held[i - 1u] = m->held[i];
            m->nh = 7;
        }
        m->held[m->nh++] = (uint8_t)note;
        m->note = (uint8_t)note;
        m->vel = (uint8_t)vel;
        m->gate = 1;
        m->trig++;
    } else if (m->nh) {
        m->note = m->held[m->nh - 1u];
    } else {
        m->gate = 0;
    }
}
static void midi_chan(uint32_t st, uint32_t d1, uint32_t d2)   /* a channel message (the audio ISR) */
{
    uint32_t c = st & 0x0Fu, ty = st & 0xF0u, k;
    mch_t *ms[2];
    ms[0] = &mch[c];
    ms[1] = &mch[16];
    for (k = 0; k < 2u; k++) {
        mch_t *m = ms[k];
        if (ty == 0x90u || ty == 0x80u) {
            mch_note(m, d1, ty == 0x90u ? d2 : 0u);
        } else if (ty == 0xB0u) {
            m->cc[d1 & 0x7Fu] = (uint8_t)d2;
            if (d1 == 120u || d1 == 123u) {             /* all sound / all notes off */
                m->nh = 0;
                m->gate = 0;
            }
        } else if (ty == 0xE0u) {
            m->bend = (int16_t)((int32_t)(d1 | d2 << 7) - 8192);
        }
    }
    if (ty == 0x90u && d2 && (!set_midich || c + 1u == set_midich))
        keys_from_midi = 1;
    if (ty == 0xB0u && d1 < 120u) {
        midi_cc_num = (uint8_t)d1;
        midi_cc_n++;
    }
}
