#!/bin/sh
set -eu
project_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$project_dir"
if ! command -v arm-none-eabi-gcc >/dev/null 2>&1; then
  echo 'Missing arm-none-eabi-gcc. See docs/BUILD_RUN.md.' >&2
  exit 1
fi
if ! command -v avr-gcc >/dev/null 2>&1; then
  for candidate in "$HOME"/Library/Arduino15/packages/arduino/tools/avr-gcc/*/bin \
                   "$HOME"/.arduino15/packages/arduino/tools/avr-gcc/*/bin; do
    if [ -x "$candidate/avr-gcc" ]; then PATH="$candidate:$PATH"; export PATH; break; fi
  done
fi
if ! command -v avr-gcc >/dev/null 2>&1; then
  echo 'Missing avr-gcc. Add the AVR toolchain bin folder to PATH; see docs/BUILD_RUN.md.' >&2
  exit 1
fi
if [ ! -f .deps/cmsis/manifest.json ]; then python3 scripts/fetch_cmsis.py; fi
for node in 1 2 3; do
  make -C firmware/stm32 NODE="$node" CMSIS_INCLUDE="$project_dir/.deps/cmsis/include"
done
make -C firmware/uno
echo 'Built all four board images. No board has been flashed.'
