/* SPDX-License-Identifier: GPL-3.0-only
 * BENCH for the M-VAVE FM-1. Copyright (C) 2026 Stephen (BENCH).
 * bench_manual.c (v0.10; v0.11: VT323 20, names in green, credits): the short manual on the unit. GLO held: PATCH, SETTINGS, MANUAL. One page that scrolls: ALGO
 * (or PRESET) scrolls, EDIT jumps to the next chapter, GLO or HOME goes back. Included by bench_ui.c.
 * The text is wrapped once, the first time the page opens. A line starting with '#' is a chapter's title. */
static const char *const MAN_TEXT[] = {
    "#1 · WHAT BENCH IS",
    "AN ELECTRONIC MUSIC STUDIO OF THE 1950s IN YOUR HANDS, AFTER THE WDR STUDIO IN COLOGNE AND ITS SIEMENS AND "
    "BERNA MACHINES.",
    "THE STUDIO IS A BENCH OF SEPARATE DEVICES. NOTHING IS WIRED UNTIL YOU PATCH IT: A SOUND IS WHAT YOU CONNECT.",
    "SIGNALS COME IN THREE KINDS, BY COLOUR: AUDIO (CREAM), MODULATION (GREEN), PULSES (RED). ANY OUTPUT CAN GO TO "
    "ANY INPUT; CABLES INTO ONE INPUT ADD UP, EACH THROUGH ITS OWN AMOUNT.",
    "THE SEQUENCERS ARE STOPPED AT POWER-ON. PLAY STARTS THEM.",
    "#2 · THE BUTTONS",
    "ARP: ADD A DEVICE. ALGO PICKS THE FAMILY, PRESET THE DEVICE, SEL ADDS IT. IT IS PATCHED AROUND THE DEVICE YOU WERE ON.",
    "EDIT: THE NEXT SECTION OF A DEVICE: ITS KNOBS, OUT, IN.",
    "SEL: CONFIRM. HELD: THE KNOBS MOVE IN FINE STEPS. TAPPED ON A STEP: ON / OFF.",
    "HOME: THE DEVICES AND THE SCOPE. AGAIN: THE NEXT VIEW. HELD: UNDO A ROLL.",
    "GLO: A NEW PATCH (VOICE, COMPLEX, CHAOS, INIT), OR ROLL THE DEVICE YOU ARE ON. SEL ROLLS, GLO CLOSES. CHAOS: WILD "
    "MODULATION ON SENSIBLE SOUNDS; BENCH LISTENS FIRST (A MOMENT OF SILENCE), TRIES AGAIN IF IT IS SILENT, ONE-SIDED OR "
    "ALL NOISE OR TOO HEAVY, AND SETS ITS LEVEL.",
    "GLO HELD: PATCH, THEN SETTINGS, THEN THIS MANUAL.",
    "LFO ENV FX SEQ: JUMP TO A DEVICE OF THAT FAMILY; AGAIN: THE NEXT ONE.",
    "SAVE: PROJECTS AND PATCHES. GLO ROLLS A NAME, FX SENDS THE PATCH OVER USB. WERK: THE FACTORY PATCHES.",
    "PLAY: RUN FROM THE TOP, STOP. SEL + PLAY: EVERY SEQUENCER BACK TO STEP 1.",
    "OCT- OCT+: THE KEYBOARD AN OCTAVE DOWN / UP (-3 .. +3). THE OCT LIGHTS SHOW IT.",
    "PRESET: THE PREVIOUS / NEXT DEVICE. ALGO SCROLLS. K1 .. K4 SET WHAT THE STRIP SHOWS.",
    "REC: RECORD INTO A PULSES OR VOLTAGE (THE ONE ON SCREEN, OR THE FIRST). STOPPED, KEYS FILL THE STEPS IN TURN. "
    "PLAYING, KEYS AND KNOB MOVES GO INTO THE STEP PLAYING. REC AGAIN: OFF. HELD: CLEAR THE KNOBS RECORDED ON THIS "
    "DEVICE. SETTINGS, REC + MIDI: KEYS, KNOBS OR BOTH.",
    "#3 · PATCHING",
    "ON A DEVICE, EDIT TO OUT: PICK AN OUTPUT, SEL, THEN WHERE IT GOES. EDIT TO IN: WHAT COMES IN, AND HOW MUCH: A ROW "
    "PER CABLE, EACH WITH ITS OWN AMOUNT (K2).",
    "EVERY KNOB HAS ITS OWN INPUT: MODULATE ANYTHING. MODULATION HAS AN AMOUNT FROM -100 TO +100 %.",
    "GLO HELD: PATCH SHOWS EVERY CABLE BY FAMILY. THE OUTPUT IS ALWAYS LAST AND ALWAYS LIMITED AT -1 DB.",
    "#4 · THE DEVICES",
    "OSC: AN OSCILLATOR: SINE, RECT, SAW, TRI, CLICK. FM, AM, SYNC, DRIFT.",
    "NOISE: WHITE TO DARK NOISE.",
    "KEYS: THE KEYBOARD: GATE, TRIG, PITCH, AND THREE ZONES. A MIDI KEYBOARD PLAYS IT TOO (USB OR THE TRS JACK; "
    "SETTINGS, REC + MIDI: ITS CHANNEL). C4 IS THE MIDDLE KEY.",
    "MIDI: A MIDI KEYBOARD OR CONTROLLER AS VOLTAGES: GATE, TRIG, PITCH, VELOCITY, BEND AND FOUR CCS. EACH CC KNOB PICKS "
    "A CONTROLLER NUMBER; AT LEARN IT TAKES THE NEXT ONE YOU MOVE. PATCH A CC INTO ANY KNOB'S INPUT TO PLAY THAT KNOB.",
    "GEIGER: RANDOM CLICKS, LIKE A RADIATION COUNTER.",
    "ENVELOPE: AD, AR, ADSR OR LOOP, FROM A GATE.",
    "LFO: A SLOW OSCILLATOR FOR MODULATION. SYNC: FREE (ITS FREQ), OR A NOTE LENGTH ON BENCH'S CLOCK: THE FIRST TIME, "
    "OR MIDI CLOCK COMING IN.",
    "PULSE: A STEADY PULSE: A CLOCK.",
    "S&H: SAMPLES A SIGNAL ON EACH PULSE: RANDOM STEPS.",
    "FOLLOWER: A SOUND'S LOUDNESS AS A VOLTAGE.",
    "FILTER: LOW, HIGH, BAND, OCTAVE.",
    "AMP: A VCA: THE LOUDNESS, OPENED BY A VOLTAGE.",
    "XFADE: CROSSFADES TWO SIGNALS; INV GIVES THE OPPOSITE.",
    "RING MOD: MULTIPLIES TWO SIGNALS: BELLS, METAL.",
    "SHIFTER: MOVES EVERY FREQUENCY BY THE SAME AMOUNT.",
    "BURST: A SHORT TONE BURST ON EACH PULSE.",
    "GATE: LETS SOUND THROUGH WHILE A GATE IS HIGH.",
    "ECHO: TAPE, BBD, DIGITAL OR PING-PONG. ONE A PATCH.",
    "FILTERBANK: EIGHT BANDS, LIKE THE STUDIO'S THIRD-OCTAVE FILTERS.",
    "REVERB: CHAMBER, PLATE, SPRING OR HALL. ONE A PATCH.",
    "ROTARY: A TURNING SPEAKER: SLOW, FAST, BRAKE. ONE A PATCH.",
    "LOGIC: AND, OR, XOR OF PULSES.",
    "COUNTER: DIVIDES PULSES.",
    "COMPUTER: ADDS, SUBTRACTS, MULTIPLIES VOLTAGES.",
    "QUANTIZER: ROUNDS A VOLTAGE TO A SCALE.",
    "SWITCH: UP TO 8 POSITIONS, MOVED BY CLOCK: 8 TO 1, OR 1 TO 8. ANY SIGNAL.",
    "TIME: THE CLOCK OF THE SEQUENCERS: ONE RATE (BPM, HZ, MS), A RATIO PER STEP, OR A MIDI CLOCK.",
    "PULSES: GATES PER STEP, WITH RATCHETS.",
    "VOLTAGE: A VOLTAGE PER STEP, IN A SCALE.",
    "XY SEQ: A 4 X 4 GRID WALKED BY TWO CLOCKS. BASED ON THE MAKE NOISE RENÉ.",
    "MATRIX: A GRID OF VOLTAGES, ROWS AND COLUMNS. BASED ON THE TIPTOP AUDIO Z8000.",
    "MIXER: FOUR CHANNELS TO STEREO, AND EACH ALONE (OUT 1 .. 4).",
    "OUTPUT: L, R (AND 3, 4 FOR USB), LEVEL, WIDTH, LIMIT.",
    "#5 · CLOCK, USB, SAVING",
    "SETTINGS, CLOCK + USB: MIDI CLOCK IN ON THE TRS JACK OR USB; CLOCK OUT OVER USB; SYNC OUT PULSES ON THE RIGHT "
    "CHANNEL FOR ANALOG GEAR; USB AUDIO STEREO OR 4 OUTS (AT THE NEXT POWER-ON).",
    "SETTINGS, REC + MIDI: WHAT REC RECORDS, HOW FAR A KEY STEPS, AND THE MIDI KEYBOARD'S CHANNEL (ALL OR 1 .. 16).",
    "SETTINGS, THEME: DARK OR LIGHT. K1 PICKS A COLOUR, K2 K3 K4 SET ITS RED, GREEN, BLUE. SEL: DEFAULTS.",
    "BENCH COMES BACK AS YOU LEFT IT (KEPT WHEN THE SEQUENCERS ARE STOPPED). A * ON HOME: THE PATCH DIFFERS FROM ITS SAVED SLOT.",
    "OVERLOAD (TOP OF HOME): THE PATCH NEEDS MORE THAN THE FM-1 HAS, SO THE SOUND STOPS. REMOVE A DEVICE OR LOAD ANOTHER "
    "PATCH AND IT COMES BACK. AN OVERLOADED PATCH IS NOT KEPT FOR THE NEXT POWER-ON.",
    "SAVE: 8 PROJECTS OF 8 PATCHES. BENCH LIBRARIAN, A WEB PAGE, BACKS THEM ALL UP IN ONE .SYX FILE OVER USB AND "
    "PUTS THEM BACK (THE FM-1 ASKS FIRST).",
    "#6 · THE WAY BACK",
    "OCT- AND OCT+ HELD AT POWER-ON: UPDATE MODE, FOR A NEW FIRMWARE. TWO FAILED STARTS IN A ROW GO THERE TOO.",
    "#7 · THANKS",
    "THANK YOU TO MAKE NOISE AND TIPTOP AUDIO: THE RENÉ AND THE Z8000 SHAPED TWO OF BENCH'S SEQUENCERS. AND THANK YOU "
    "TO EVERYONE WHO HAS BUILT THE EURORACK SCENE: THE MAKERS, THE PLAYERS AND THE PEOPLE WHO SHARE WHAT THEY KNOW.",
    "BENCH STANDS ON THE FM-1 FIRMWARES BEFORE IT: FELUCCA (HÜGELTON INSTRUMENTS), MODULAR-1, MATRYOSHKA AND KITTEN "
    "RACK. FONTS: SILKSCREEN AND VT323 (SIL OFL).",
    "BENCH: STEPHEN · QU.ONE/R0DIAN. GPL-3.0.",
};
#define MAN_N (sizeof MAN_TEXT / sizeof MAN_TEXT[0])
#define MAN_LINES 400u
#define MAN_W 216
#define MAN_LH 19                                       /* v0.11: VT323 20, easier to read */
#define MAN_VIS 9
static uint16_t man_para[MAN_LINES] BENCH_POOL;        /* each wrapped line: its paragraph, */
static uint16_t man_off[MAN_LINES] BENCH_POOL;         /* where it starts, */
static uint8_t man_len[MAN_LINES] BENCH_POOL;          /* and how many letters */
static uint32_t man_n, man_top;

static void man_wrap(void)
{
    uint32_t p;
    man_n = 0;
    for (p = 0; p < MAN_N && man_n < MAN_LINES; p++) {
        const char *s = MAN_TEXT[p];
        uint32_t at = 0, len = 0;
        while (s[len])
            len++;
        while (at < len && man_n < MAN_LINES) {
            uint32_t end = at, best = 0;
            char b[64];
            while (end < len && end - at < 60u) {
                uint32_t k, e2 = end;
                while (e2 < len && s[e2] != ' ')
                    e2++;
                for (k = 0; k < e2 - at && k < 63u; k++)
                    b[k] = s[at + k];
                b[k] = 0;
                if (g_text_w(&BF_VT20, b) > MAN_W && best)
                    break;
                best = e2 - at;
                end = e2 < len ? e2 + 1u : e2;
            }
            if (!best)
                best = len - at < 60u ? len - at : 60u;
            man_para[man_n] = (uint16_t)p;
            man_off[man_n] = (uint16_t)at;
            man_len[man_n] = (uint8_t)best;
            man_n++;
            at += best;
            while (at < len && s[at] == ' ')
                at++;
        }
    }
}

static void draw_manual(void)
{
    uint32_t i, ch = 0, nch = 0, p;
    char r[24], b[64];
    if (!man_n)
        man_wrap();
    for (p = 0; p < MAN_N; p++)                         /* the chapter at the top */
        if (MAN_TEXT[p][0] == '#') {
            nch++;
            if (p <= man_para[man_top])
                ch = nch;
        }
    g_put(g_int(g_put(g_int(r, (int32_t)ch), " / "), (int32_t)nch), "");
    g_topbar("MANUAL", r);
    for (i = 0; i < MAN_VIS && man_top + i < man_n; i++) {
        uint32_t l = man_top + i, k;
        const char *s = MAN_TEXT[man_para[l]] + man_off[l];
        int head = MAN_TEXT[man_para[l]][0] == '#';
        for (k = 0; k < man_len[l] && k < 63u; k++)
            b[k] = s[k];
        b[k] = 0;
        if (head) {
            g_text(&BF_SS8, 8, BODY_Y + 6 + (int32_t)i * MAN_LH, b + (man_off[l] == 0u ? 1 : 0), C_SIGNAL);
        } else {                                        /* v0.11: a paragraph's name (up to its colon) in green */
            int32_t y = BODY_Y + 1 + (int32_t)i * MAN_LH, x = 8;
            uint32_t c = 0;
            if (man_off[l] == 0u)
                while (c < k && c < 26u && b[c] != ':' && b[c] != '.')
                    c++;
            if (man_off[l] == 0u && c < k && b[c] == ':') {
                char t = b[c + 1];
                b[c + 1] = 0;
                x += g_text(&BF_VT20, x, y, b, th_mode ? RGB(0x1C, 0x7A, 0x32) : RGB(0x5C, 0xD6, 0x6E));
                b[c + 1] = t;
                g_text(&BF_VT20, x, y, b + c + 1, C_WHITE);
            } else {
                g_text(&BF_VT20, x, y, b, C_WHITE);
            }
        }
    }
    if (man_n > MAN_VIS) {                              /* the scroll bar */
        int32_t h = 172, bh = h * MAN_VIS / (int32_t)man_n, by = (h - bh) * (int32_t)man_top / (int32_t)(man_n - MAN_VIS);
        g_fill(232, BODY_Y + 2, 3, h, C_RULE);
        g_fill(232, BODY_Y + 2 + by, 3, bh < 8 ? 8 : bh, C_SIGNAL);
    }
    {
        const char *klab[4] = {"ALGO", "EDIT", "GLO", "HOME"}, *v[4] = {"SCROLL", "NEXT", "BACK", "BACK"};
        g_strip(klab, v, -1);
    }
}
static void man_scroll(int32_t c)
{
    int32_t t = (int32_t)man_top + c, mx = man_n > MAN_VIS ? (int32_t)(man_n - MAN_VIS) : 0;
    man_top = (uint32_t)clampi(t, 0, mx);
}
static void man_chapter(void)                           /* EDIT: the next chapter (after the last: the top) */
{
    uint32_t l, was = man_top;
    for (l = man_top + 1u; l < man_n; l++)
        if (MAN_TEXT[man_para[l]][0] == '#' && man_off[l] == 0u) {
            man_top = l;
            man_scroll(0);                              /* (the last chapters: as far down as the page goes) */
            if (man_top != was)
                return;
        }
    man_top = 0;
}
