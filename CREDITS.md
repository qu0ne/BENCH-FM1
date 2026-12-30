# Credits

## BENCH

BENCH for the M-VAVE FM-1, © 2026 qu0ne (r0dian / qu0ne). GPL-3.0-only (`LICENSE`).

Everything in `firmware/src/bench/`, `web/`, `docs/`, `tools/bench_preview.c` and `tools/gen_bench_fonts.py` is BENCH's own.

## The firmwares BENCH is built on

BENCH keeps the FM-1's low-level drivers (screen, audio, keys, USB, flash storage, start guard) and the update loader
from the open FM-1 firmwares before it. All are GPL-3.0-only, and every file keeps its original copyright header.

- **Kitten Rack** by Black Kitten Devices: <https://github.com/BlackKittenDevices/kitten-rack>.
  BENCH started from commit `40cc0f68ebf7b28609de290c704ed8277b57c17d` and keeps its drivers and build script.
- **Matryoshka** by michael glaviano: <https://github.com/glvno/matryoshka>
- **Modular-1** by WiggisModular / morgulbrut: <https://github.com/WiggisModular/Modular-1>
- **Felucca** by Leo Kuroshita (@kurogedelic), Hügelton Instruments: <https://github.com/hugelton/Felucca>.
  The hardware layer (`firmware/hal/`), the update loader (`firmware/loader/`), `firmware/crt0.S`, `firmware/app.ld`
  and `tools/build.py`, `tools/fm1_install.py`, `tools/fm1pkg_make.py`, `tools/lz4blk.py`, `tools/get_toolchain.sh`
  come from Felucca.

Files BENCH changed carry a note in their header saying what changed (`firmware/src/modular.c`, `firmware/src/usb.c`,
`tools/build.py`).

## Inspiration

- The WDR Studio for Electronic Music, Cologne, and its Siemens and Berna equipment.
- *Berna 3* by Giorgio Sancristoforo.
- **XY SEQ** is based on the **Make Noise René**; **MATRIX** is based on the **TipTop Audio Z8000**. Thank you to
  Make Noise and TipTop Audio, and to everyone who has built the Eurorack scene: the makers, the players and the people
  who share what they know.
- Joakim Eriksson's FM-1 emulator (<https://github.com/joakimeriksson/fm1-emu>), which BENCH was tested in before
  every flash.

## Fonts

The screen uses two fonts, turned into bitmaps by `tools/gen_bench_fonts.py`. The bitmaps stay under the SIL Open
Font License 1.1.

- **Silkscreen**, © 2001 The Silkscreen Project Authors: `LICENSES/OFL-Silkscreen.txt`
- **VT323**, © 2011 The VT323 Project Authors (Peter Hull): `LICENSES/OFL-VT323.txt`

The Librarian and the website load the same two fonts from jsDelivr (Fontsource).

## JieLi SDK files

Every firmware package (`.fwsc`) embeds three files of the JieLi AC79 SDK (`uboot.boot`, `cfg_tool.bin`,
`cfg/eq_cfg_hw.bin`), under the Apache License 2.0 (`LICENSES/Apache-2.0.txt`). They are not in this repository:
`build.sh` downloads them from JieLi's SDK (AC79NN_SDK_V1.2.1_2023-12-13).

## M-VAVE

M-VAVE and FM-1 are M-VAVE's names. BENCH is not made by or affiliated with M-VAVE.
