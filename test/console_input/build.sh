#!/bin/sh
# Use the same board and startup as test/uart.
set -e
cd "$(dirname "$0")"
aarch64-linux-gnu-gcc -mcpu=cortex-a72 -mgeneral-regs-only -mstrict-align -O2 -Wall -Wextra -Werror \
  -ffreestanding -nostdlib -fno-pic -static -Wl,--build-id=none -Wl,-x -T ../interrupt/link.ld -o echo.elf \
  ../interrupt/firmware.S ../uart/start.S echo.c
