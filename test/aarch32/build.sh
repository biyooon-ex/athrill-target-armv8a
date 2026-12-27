#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
if [ -n "${ATHRILL_INSTRUCTIONS_JSON:-}" ]; then
  python3 -B tools/generate_aarch32.py --check --common "${ATHRILL_ARM_COMMON_DIR:-../arm-common}" "$ATHRILL_INSTRUCTIONS_JSON"
fi
docker run --pull never --rm -v "$PWD/test:/work" -w /work/aarch32 athrill-armv8a-toolchain sh -eu -c '
  for image in aarch32 insn; do
    source=probe.S
    if [ "$image" = insn ]; then source=insn.S; fi
    aarch64-linux-gnu-gcc -mcpu=cortex-a53 -ffreestanding -nostdlib -fno-pic -static \
      -Wl,--build-id=none -Wl,-x -T link.ld -o "$image.elf" "$source"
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
  cp /tmp/insn.qemu insn.expected
  sed "s/ e2000012 / e0000012 /" /tmp/aarch32.qemu | diff -u aarch32.expected -
'
