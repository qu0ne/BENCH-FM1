#!/usr/bin/env bash
# BENCH for the M-VAVE FM-1 - build.sh: builds the firmware from this repository.
# Needs an x86-64 Linux (or WSL's Ubuntu on Windows: "BUILD FIRMWARE (Windows).bat" runs this). Downloads the JieLi
# toolchain and three files of the JieLi AC79 SDK once, into ./cache, then makes output/bench-fm1-vX.Y.Z.fwsc.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"
C="${BENCH_CACHE:-$ROOT/cache}"
SDK_URL="https://gitee.com/Jieli-Tech/fw-AC79_AIoT_SDK.git"
SDK_TAG="AC79NN_SDK_V1.2.1_2023-12-13"
VERSION="$(tr -d ' \r\n' < "$ROOT/VERSION")"
OUT_NAME="bench-fm1-v$VERSION.fwsc"

step() { echo; echo "--- $*"; }
mkdir -p "$C" "$ROOT/output"
if [ "$(uname -m)" != x86_64 ]; then echo "This needs an x86-64 (Intel/AMD) Linux: $(uname -m) found."; exit 1; fi
echo "BENCH v$VERSION"

step "1/4 Linux packages"
if command -v dpkg >/dev/null; then
  missing=""
  for p in git python3 curl xz-utils ca-certificates; do dpkg -s "$p" >/dev/null 2>&1 || missing="$missing $p"; done
  if [ -n "$missing" ]; then
    if [ "$(id -u)" = 0 ]; then apt-get update -y && apt-get install -y $missing
    else echo "Please install:$missing"; exit 1; fi
  fi
fi
echo "python $(python3 --version | cut -d' ' -f2)"

step "2/4 JieLi toolchain"
TC="$C/jieli/toolchain"
if [ ! -x "$TC/pi32v2/bin/clang" ]; then
  mkdir -p "$C/jieli"
  sh "$ROOT/tools/get_toolchain.sh" "$C/jieli"
fi

step "3/4 JieLi AC79 SDK files"
SDK="$C/ac79-sdk"
if [ ! -d "$SDK/cpu/wl82/tools" ]; then
  rm -rf "$SDK"
  git clone --filter=blob:none --no-checkout --depth 1 --branch "$SDK_TAG" "$SDK_URL" "$SDK"
  git -C "$SDK" sparse-checkout set cpu/wl82/tools
  git -C "$SDK" checkout -q
fi

step "4/4 Firmware"
cd "$ROOT"
export JIELI_TOOLCHAIN="$TC" AC79_SDK="$SDK"
mkdir -p build
python3 tools/build.py 2>&1 | tee build/build.log
[ -f build/matryoshka.fwsc ] || { echo "No firmware file was made."; exit 1; }
cp build/matryoshka.fwsc "output/$OUT_NAME"
grep -E "RAM .data|pool [0-9]+ B of|soft-double" build/build.log || true
echo
echo "Firmware: output/$OUT_NAME"
