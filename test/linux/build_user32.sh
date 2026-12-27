#!/bin/sh
# Builds build/linux-user32.elf after build.sh, whose sources and programs it uses:
#   docker build -t athrill-armv8a-toolchain32 docker/aarch32
#   test/linux/build_user32.sh
# It has the kernel with 32-bit programs, and user32.cc twice: /root/arm (A32, static)
# and /root/thumb (T32, with shared libraries). QEMU's output is the expected one, user32.expected.
set -e
cd "$(dirname "$0")"
docker run --pull never --rm --network none -v "$PWD:/test:ro" -v "$PWD/../interrupt:/interrupt:ro" -v "$PWD/build:/out" \
  -v athrill-armv8a-linux:/b:ro --tmpfs /w:exec,size=2g -w /w athrill-armv8a-toolchain32 sh /test/user32_in_image.sh
docker run --pull never --rm --network none -v "$PWD:/test:ro" -v "$PWD/build:/out" athrill-armv8a-toolchain \
  python3 /test/console.py "athrill# " /test/commands-user32.txt /out/user32.txt 90 \
  qemu-system-aarch64 -M raspi3ap -nic none -display none -monitor none -serial stdio -kernel /out/linux-user32.elf
tr -d '\r' < build/user32.txt | sed -n '/^athrill# /,$p' > user32.expected
echo >> user32.expected
echo "QEMU: $(wc -l < user32.expected) lines"
