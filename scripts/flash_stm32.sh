#!/bin/sh
set -eu
project_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
node=${1:-}
case "$node" in 1|2|3) ;; *) echo "Usage: $0 1|2|3 [STLINK_SERIAL]" >&2; exit 2;; esac
firmware="$project_dir/build/stm32-node$node.elf"
if [ "${TX_ON_INPUT:-0}" = 1 ] || [ "${TX_ON_INPUT:-0}" = draw ] || [ "${TX_ON_INPUT:-0}" = speed ]; then
  if [ "$node" != 1 ]; then
    echo 'Input-triggered transmission is supported only for node 1.' >&2
    exit 2
  fi
  make -C "$project_dir/firmware/stm32" NODE=1 TX_ON_INPUT="$TX_ON_INPUT"
  if [ "$TX_ON_INPUT" = draw ]; then
    firmware="$project_dir/build/stm32-node1-draw-tx.elf"
  elif [ "$TX_ON_INPUT" = speed ]; then
    firmware="$project_dir/build/stm32-node1-speed-tx.elf"
  else
    firmware="$project_dir/build/stm32-node1-input-tx.elf"
  fi
fi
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
