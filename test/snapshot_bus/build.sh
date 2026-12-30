#!/bin/sh
# Builds the guests with the toolchain image (docker/Dockerfile).
set -e
cd "$(dirname "$0")"
for node in 0 1; do
  docker run --rm --network none -v "$PWD:/work" -w /work athrill-armv8a-toolchain aarch64-linux-gnu-gcc \
    -mcpu=cortex-a53 -nostdlib -static -Wl,--build-id=none -Wl,--no-warn-rwx-segments -Wl,-z,max-page-size=4096 -T link.ld \
    -DNODE=$node -o uart$node.elf uart.S
done
