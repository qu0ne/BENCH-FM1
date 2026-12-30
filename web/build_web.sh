#!/bin/sh
# BENCH in the browser: builds docs/play/bench.wasm from the firmware's BENCH code (web/bench_web.c).
# Needs clang and wasm-ld (LLVM 15 or later), nothing else:  sh web/build_web.sh
set -e
cd "$(dirname "$0")/.."
VERSION="v$(tr -d ' \r\n' < VERSION)"
clang --target=wasm32 -O2 -std=gnu99 -ffreestanding -nostdlib -fno-builtin -fno-exceptions \
  -Wall -Wno-unused-function -Wno-unused-variable -Wno-unused-but-set-variable \
  -Ifirmware/src -DFELUCCA_VERSION="\"$VERSION\"" \
  -Wl,--no-entry -Wl,--export-dynamic -Wl,--initial-memory=8388608 -Wl,-z,stack-size=262144 -Wl,--strip-all \
  -o docs/play/bench.wasm web/bench_web.c
ls -l docs/play/bench.wasm
