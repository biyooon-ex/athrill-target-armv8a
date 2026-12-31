#!/bin/sh
# Builds the guest with the toolchain image (docker/Dockerfile).
set -e
cd "$(dirname "$0")"
docker run --rm -v "$PWD:/work" -w /work athrill-armv8a-toolchain aarch64-linux-gnu-gcc -mcpu=cortex-a53 \
  -nostdlib -static -Wl,--build-id=none -Wl,--no-warn-rwx-segments -T link.ld -o guest.elf guest.S
