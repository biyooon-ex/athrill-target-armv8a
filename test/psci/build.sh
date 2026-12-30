#!/bin/sh
# Build the guest and let QEMU's firmware answer the same SMCs as Athrill's.
set -e
cd "$(dirname "$0")"
docker run --rm -v "$(dirname "$PWD"):/work" -w /work/psci athrill-armv8a-toolchain sh -c '
  set -e
  aarch64-linux-gnu-gcc -mcpu=cortex-a72 -mgeneral-regs-only -mstrict-align -O2 -Wall -Wextra -Werror \
    -ffreestanding -nostdlib -fno-pic -static -Wl,--build-id=none -Wl,-x -T link.ld -o psci.elf start.S psci.c
  timeout 60 qemu-system-aarch64 -M virt,virtualization=on,gic-version=2 -cpu cortex-a72 -smp 4 \
    -nic none -kernel psci.elf -display none -serial file:/tmp/qemu.out -monitor none
  tr -d "\r" < /tmp/qemu.out > psci.expected
  grep -qx end psci.expected || { echo "QEMU did not reach the end"; tail -3 psci.expected; exit 1; }
  echo "QEMU: $(wc -l < psci.expected) lines"'
