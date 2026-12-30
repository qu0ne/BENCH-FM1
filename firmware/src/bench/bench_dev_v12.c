/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the M-VAVE FM-1. Copyright (C) 2026 Stephen (BENCH).
 * bench_dev_v12.c: MIDI (MIDI-Eingang), MIDI to voltages. Included by bench_engine.c.
 *
 * A MIDI keyboard or controller (USB or the TRS jack) as patchable outputs: GATE (a key held), TRIG (each new note),
 * PITCH (1/60 a semitone, C4 = 60 = 0, the bend added), VELOCITY (0 .. 1), BEND (-1 .. 1) and four controllers (0 .. 1),
 * each on the CC number its knob sets. LEARN: the next controller moved is taken (the main loop, bench_ui.c). CHANNEL:
 * ALL or 1 .. 16. One voice: the last note held. Patch a CC into any knob's own input to play that knob from MIDI. */
static const char *const MIDI_OUT[9] = {"GATE", "TRIG", "PITCH", "VELOCITY", "BEND", "CC A", "CC B", "CC C", "CC D"};
static const uint8_t MIDI_OK[9] = {K_PULSE, K_PULSE, K_MOD, K_MOD, K_MOD, K_MOD, K_MOD, K_MOD, K_MOD};
static const char *const MIDI_CHS[17] = {"ALL", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14",
                                         "15", "16"};
static const par_t MIDI_PAR[6] = {
    {"CHANNEL", F_ENUM, 0, 16, 0, MIDI_CHS, PF_NOMOD}, {"BEND", F_ST, 0, 24, 2, 0, PF_NOMOD},
    {"CC A", F_CC, -1, 127, 1, 0, PF_NOMOD}, {"CC B", F_CC, -1, 127, 74, 0, PF_NOMOD},
    {"CC C", F_CC, -1, 127, 71, 0, PF_NOMOD}, {"CC D", F_CC, -1, 127, 7, 0, PF_NOMOD}};
static const sect_t MIDI_SECT[2] = {{"NOTES", 2, {0, 1}}, {"CC", 4, {2, 3, 4, 5}}};

static void midi_render(bdev_t *d, const float *const *in, float *const *out, uint32_t n)
{
    const mch_t *m = &mch[d->p[0] > 0 ? (uint32_t)d->p[0] - 1u : 16u];
    float g = m->gate ? 1.0f : 0.0f, tr = d->st[1], bend = (float)m->bend * (1.0f / 8192.0f);
    float pitch = ((float)m->note - 60.0f + bend * (float)d->p[1]) * (1.0f / 60.0f), vel = (float)m->vel * (1.0f / 127.0f);
    float cc[4];
    uint32_t i, k;
    (void)in;
    if (d->st[2] == 0.0f) {                         /* (the first block: no trigger for notes before it) */
        d->st[0] = (float)m->trig;
        d->st[2] = 1.0f;
    }
    if ((float)m->trig != d->st[0]) {
        d->st[0] = (float)m->trig;
        tr = MS_SAMPLES(2);
    }
    for (k = 0; k < 4u; k++)
        cc[k] = d->p[2u + k] >= 0 ? (float)m->cc[d->p[2u + k] & 0x7F] * (1.0f / 127.0f) : 0.0f;
    if (!m->gate && !m->nh && m->trig == 0u)
        pitch = 0.0f;                               /* (no note yet: the knob's own pitch) */
    for (i = 0; i < n; i++) {
        out[0][i] = g;
        out[1][i] = tr > 0.0f ? 1.0f : 0.0f;
        out[2][i] = pitch;
        out[3][i] = vel;
        out[4][i] = bend;
        for (k = 0; k < 4u; k++)
            out[5u + k][i] = cc[k];
        if (tr > 0.0f)
            tr -= 1.0f;
    }
    d->st[1] = tr;
    d->at = (uint8_t)(m->gate ? m->note : 0u);
}
