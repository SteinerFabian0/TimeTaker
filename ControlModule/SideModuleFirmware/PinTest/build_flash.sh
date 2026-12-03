#!/usr/bin/env bash
# Build and flash the control-module pin test. Reflash the real firmware after.
set -euo pipefail
cd "$(dirname "$0")"
B=~/.local/share/stm32cube/bundles
GCC=$(ls -d $B/gnu-tools-for-stm32/*/bin | tail -1)
P=$(ls $B/programmer/*/bin/STM32_Programmer_CLI | tail -1)
mkdir -p build
"$GCC/arm-none-eabi-gcc" -mcpu=cortex-m33 -mthumb -Os -Wall -Wextra -ffreestanding \
    -nostdlib -T pin_test.ld -Wl,--gc-sections -o build/pin_test.elf pin_test.c
"$GCC/arm-none-eabi-size" build/pin_test.elf
# 480 kHz: the first board's SWD fails at 1 MHz and above.
[ "${1:-}" = "--build-only" ] || \
    "$P" -c port=SWD mode=UR freq=480 reset=HWrst -w build/pin_test.elf -v -rst
