#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
if [ -n "${ATHRILL_INSTRUCTIONS_JSON:-}" ]; then
  python3 -B tools/generate_aarch32.py --check --common "${ATHRILL_ARM_COMMON_DIR:-../athrill-arm-common}" "$ATHRILL_INSTRUCTIONS_JSON"
fi
docker run --pull never --rm -v "$PWD/test:/work" -w /work/aarch32 athrill-armv8a-toolchain sh -eu -c '
  python3 -B system_cases.py > /tmp/system_cases.inc
  python3 -B vfp_cases.py > /tmp/vfp_pools.inc
  python3 -B neon_cases.py > /tmp/neon_pools.inc
  for image in aarch32 insn system tasks32 vfp neon; do
    source=$image.S
    if [ "$image" = aarch32 ]; then source=probe.S; fi
    aarch64-linux-gnu-gcc -mcpu=cortex-a53 -ffreestanding -nostdlib -fno-pic -static \
      -I/tmp -Wl,--build-id=none -Wl,-x -T link.ld -o "$image.elf" "$source"
    timeout 60 qemu-system-aarch64 -M virt,secure=off,virtualization=on -cpu cortex-a53 \
      -nic none -kernel "$image.elf" -display none -serial "file:/tmp/$image.out" -monitor none &
    qemu=$!
    while kill -0 "$qemu" 2>/dev/null && ! tail -c 8 "/tmp/$image.out" 2>/dev/null | grep -q "^end"; do
      sleep 0.05
    done
    kill "$qemu" 2>/dev/null || true
    wait "$qemu" 2>/dev/null || true
    tr -d "\r" < "/tmp/$image.out" > "/tmp/$image.qemu"
    grep -qx end "/tmp/$image.qemu"
  done
  test "$(wc -l < /tmp/insn.qemu)" -eq "$(($(grep -c "^CASE(" insn_cases.inc) + 1))"
  cases=$(grep -c "^.word " /tmp/system_cases.inc)
  irqs=$(grep -c " IRQ " /tmp/system_cases.inc)
  test "$(wc -l < /tmp/system.qemu)" -eq "$((cases + irqs + 1))"
  grep -qx "at least 1200 switches" /tmp/tasks32.qemu
  grep -qx "errors 0" /tmp/tasks32.qemu
  test "$(wc -l < /tmp/tasks32.qemu)" -eq 3
  cp /tmp/insn.qemu insn.expected
  # QEMU keeps the IT bits after some register reads: at the SVC that follows, the block has ended
  sed "/ 44000000 /s/ 480a0830 / 480a0030 /" /tmp/system.qemu > system.expected
  cp /tmp/tasks32.qemu tasks32.expected
  cases=$(grep -c "^.word 0x.00000.., " vfp_cases.inc)
  sweeps=$(grep -c "^.word 0x.00000.., [1-4]," vfp_cases.inc)
  test "$(wc -l < /tmp/vfp.qemu)" -eq "$((cases + 31 * sweeps + 1))"
  test "$(wc -c < /tmp/vfp.qemu)" -lt 1000000
  cp /tmp/vfp.qemu vfp.expected
  cases=$(grep -c "^.word 0x.00000.., " neon_cases.inc)
  test "$(wc -l < /tmp/neon.qemu)" -eq "$((cases + 1))"
  test "$(wc -c < /tmp/neon.qemu)" -lt 1000000
  cp /tmp/neon.qemu neon.expected
  sed "s/ e2000012 / e0000012 /" /tmp/aarch32.qemu | diff -u aarch32.expected -
'
