#!/bin/sh
set -eu
project_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
node=${1:-}
case "$node" in 1|2|3) ;; *) echo "Usage: $0 1|2|3 [STLINK_SERIAL]" >&2; exit 2;; esac
case "${TX_ON_INPUT:-}" in
  ''|speed) ;;
  *) echo "TX_ON_INPUT=${TX_ON_INPUT} was removed; node 1 has one build. Run: sh scripts/flash_stm32.sh 1" >&2; exit 2;;
esac
make -C "$project_dir/firmware/stm32" NODE="$node" CMSIS_INCLUDE="$project_dir/.deps/cmsis/include"
firmware="$project_dir/build/stm32-node$node.elf"
if [ ! -f "$firmware" ]; then echo "Build first: $firmware" >&2; exit 1; fi
if [ "${2:-}" ]; then
  case "$2" in *[!A-Za-z0-9_-]*) echo 'Invalid ST-LINK serial.' >&2; exit 2;; esac
  exec openocd -f interface/stlink.cfg -c "adapter serial $2" \
    -f target/stm32f1x.cfg -c "program {$firmware} verify reset exit"
else
  echo "Connect only NUCLEO node $node; programming $firmware"
  exec openocd -f interface/stlink.cfg -f target/stm32f1x.cfg \
    -c "program {$firmware} verify reset exit"
fi
