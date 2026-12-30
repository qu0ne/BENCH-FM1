# BENCH: an electronic music studio for the M-VAVE FM-1

<img src="docs/img/splash.png" width="240" align="right" alt="BENCH start screen">

**BENCH** is custom firmware for the M-VAVE FM-1. It turns the FM-1 into a 1950s electronic music studio, after the
WDR studio in Cologne and its Siemens and Berna machines: a bench of separate devices, nothing wired until you patch
it. A sound is what you connect.

- **33 devices**: oscillators, noise, a Geiger counter, envelopes, LFOs, sample and hold, filters, a third-octave
  filterbank, ring modulator, frequency shifter, tone bursts, tape echo, reverb chambers, a rotary speaker, logic,
  counters, an analog computer, a quantizer, a step switch, a crossfader, a mixer and MIDI input.
- **Four kinds of sequencer**: TIME (the clock and each step's length), PULSES (gates and ratchets), VOLTAGE (a
  voltage per step), XY SEQ (after the Make Noise René) and MATRIX (after the TipTop Audio Z8000).
- **Patch anything to anything.** Every knob has its own input. Several cables into one input add up, each with its
  own amount.
- **GLO makes a patch for you**: VOICE, COMPLEX, CHAOS (BENCH listens to it first) or an empty INIT.
- **MIDI**: a MIDI keyboard plays the KEYS (USB or the TRS jack), the MIDI device turns notes and CCs into voltages,
  MIDI clock in and out, sync pulses for analog gear.
- **REC** records keys and knob moves into the sequencers.
- **USB audio** in stereo or four outputs, 8 projects of 8 patches, 8 factory patches (WERK), dark and light themes,
  and a manual on the unit (hold GLO).
- **BENCH Librarian**: back up and restore every patch over USB from a web page.

The sequencers are stopped at power-on: PLAY starts them.

| | | |
|---|---|---|
| ![HOME](docs/img/home.png) | ![GLO](docs/img/glo.png) | ![PATCH](docs/img/patch.png) |
| ![XY SEQ](docs/img/xy.png) | ![MATRIX](docs/img/matrix.png) | ![MIDI](docs/img/midi.png) |

**Play it in your browser:** <https://qu0ne.github.io/bench-fm1/play/> (no FM-1 needed)

**Manual and Librarian:** <https://qu0ne.github.io/bench-fm1/>

## Install

1. Download `bench-fm1-vX.Y.Z.fwsc` from the latest [release](https://github.com/qu0ne/bench-fm1/releases/latest).
2. Put it on the FM-1 the way you install any FM-1 firmware: with M-VAVE's M-FLASHER, or from
   [The Firmware Hub](https://thefirmwarehub.com).
3. Before any update, or before trying another firmware, back up your patches with the
   [Librarian](https://qu0ne.github.io/bench-fm1/librarian.html). RESTORE ALL puts them back.

Works on FM-1s with either flash chip.

## The way back

- **Hold OCT- and OCT+ while switching on**: update mode, ready for any firmware (M-VAVE's own V15/V16 included).
- **Two failed starts in a row** go to update mode by themselves.
- **Hold REC while switching on**: the FM-1's own download mode for M-FLASHER.

## Build it yourself

You need an x86-64 Linux, or Windows with WSL's Ubuntu.

- **Windows:** double-click `BUILD FIRMWARE (Windows).bat`.
- **Linux:** `./build.sh`

The first run downloads the JieLi toolchain and three files of the JieLi AC79 SDK. The firmware
appears in `output/`. Its identity is `FM-1_6236` followed by the version's three digits (1.0.0 = `FM-1_6236100`),
set from the file `VERSION`.

Where things are:

- `firmware/src/bench/`: BENCH itself (devices, engine, interface, manual, patch storage, SysEx).
- `firmware/src/`, `firmware/hal/`, `firmware/loader/`: the FM-1 drivers and the update loader BENCH keeps from the
  firmwares before it (see [CREDITS.md](CREDITS.md)).
- `tools/build.py`: the build; `tools/bench_preview.c`: BENCH's test bench and screen renderer on a computer.
- `web/`: BENCH in the browser. `sh web/build_web.sh` (needs only clang and wasm-ld) compiles the same BENCH code to
  `docs/play/bench.wasm`; `docs/play/` is the page around it.

## Credits and licence

BENCH is by qu0ne (r0dian / qu0ne). It stands on the open FM-1 firmwares before it: Felucca, Modular-1, Matryoshka
and Kitten Rack. Thank you to Make Noise and TipTop Audio, whose René and Z8000 shaped two of BENCH's sequencers, and
to everyone who has built the Eurorack scene. Full credits: [CREDITS.md](CREDITS.md).

BENCH is free software under the [GNU General Public License v3.0](LICENSE). It is not made by or affiliated with
M-VAVE.
