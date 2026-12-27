#!/bin/sh
# Boots build/linux.elf on QEMU's Cortex-A72, one core that starts at EL2 as on
# the Raspberry Pi 4, and types commands.txt into its shell:
#   test/linux/run_qemu.sh [smp|raspizero2w|raspizero2w-smp]
# The output is build/qemu.txt, and without the kernel's times qemu.expected.
# smp: build/linux-smp.elf on four cores, with commands-smp.txt too, for
# qemu-smp.expected. They start at EL3 there, because QEMU keeps the others off
# without it; the file does what the firmware does at EL3 (test/interrupt/firmware.S).
# raspizero2w: build/linux-raspizero2w.elf on the Raspberry Pi 3A+, which has the same BCM2837
# and as much memory, for qemu-raspizero2w.expected; with -smp on its four cores
set -e
cd "$(dirname "$0")"
cpu="-cpu cortex-a72 -m 256M"
case "$1" in raspizero2w*)
  machine=raspi3ap cpu= name=qemu-$1 elf=linux-$1.elf more=
  [ "$1" = raspizero2w ] || more=commands-smp.txt
  cat commands.txt $more > build/commands-qemu.txt ;;
smp)
  machine="virt,gic-version=2,secure=on,virtualization=on -smp 4"
  name=qemu-smp elf=linux-smp.elf
  cat commands.txt commands-smp.txt > build/commands-qemu.txt ;;
*)
  machine="virt,gic-version=2,virtualization=on -smp 1"
  name=qemu elf=linux.elf
  cp commands.txt build/commands-qemu.txt ;;
esac
docker run --rm -v "$PWD:/test:ro" -v "$PWD/build:/out" athrill-armv8a-toolchain \
  python3 /test/console.py "athrill# " /out/commands-qemu.txt /out/$name.txt 90 \
  qemu-system-aarch64 -M $machine $cpu -nic none \
  -display none -monitor none -serial stdio -kernel /out/$elf
tr -d '\r' < build/$name.txt | sed -E 's/^\[ *[0-9]+\.[0-9]+\] //' > $name.expected
echo >> $name.expected
echo "QEMU: $(wc -l < $name.expected) lines"
