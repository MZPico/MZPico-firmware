#!/bin/bash
# src/core_stack.c (paint, high-water mark, canary, borrowed stack) run as
# Thumb-1 code on QEMU's Cortex-M3 board. Needs arm-none-eabi-gcc and
# qemu-system-arm; skipped when either is missing.
set -e
cd "$(dirname "$0")"
if ! command -v arm-none-eabi-gcc >/dev/null || ! command -v qemu-system-arm >/dev/null; then
    echo "core_stack: skipped (needs arm-none-eabi-gcc and qemu-system-arm)"; exit 0
fi
OUT=${TMPDIR:-/tmp}/core_stack_test.elf
arm-none-eabi-gcc -mcpu=cortex-m0plus -mthumb -O2 -g -Wall -Wextra -ffreestanding \
    -I stubs -I ../../src test.c ../../src/core_stack.c \
    -nostartfiles -T link.ld --specs=nano.specs --specs=nosys.specs -o "$OUT" 2> >(grep -v "is not implemented and will always fail\|the same warning\|in function" >&2)
timeout 20 qemu-system-arm -M mps2-an385 -cpu cortex-m3 -nographic -monitor none -serial none \
    -semihosting-config enable=on,target=native -kernel "$OUT"
