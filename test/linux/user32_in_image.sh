#!/bin/sh
# The part of build_user32.sh that runs in the toolchain image. The shared sources in /b are only read.
set -e
CROSS=aarch64-linux-gnu-
LIBRARIES=/usr/arm-linux-gnueabihf/lib
export KBUILD_BUILD_TIMESTAMP="2026-01-01 00:00:00 UTC" KBUILD_BUILD_USER=athrill KBUILD_BUILD_HOST=athrill
export KBUILD_BUILD_VERSION=1 SOURCE_DATE_EPOCH=1767225600

build_linux() {
  make="make -C /b/linux O=/w/o ARCH=arm64 CROSS_COMPILE=$CROSS HOSTCC=${CROSS}gcc CROSS_COMPILE_COMPAT=arm-linux-gnueabihf-"
  cat /test/linux.config /test/user32.config > all.config
  $make KCONFIG_ALLCONFIG=/w/all.config allnoconfig
  # Every line of the two files has to be in the result.
  grep -E "^CONFIG_|^# CONFIG_.* is not set" all.config | while read -r line; do
    grep -qxF "$line" o/.config || { echo "not accepted: $line"; exit 1; }
  done
  $make -j"$(nproc)" Image
}

mkdir o
build_linux > linux.log 2>&1 || { tail -30 linux.log; exit 1; }
cp o/arch/arm64/boot/Image Image

compile="arm-linux-gnueabihf-g++ -O2 -Wall -Wextra -Werror -pthread -mfpu=neon-vfpv4 -Wl,--build-id=none"
$compile -marm -static -o arm /test/user32.cc
$compile -mthumb -o thumb /test/user32.cc
arm-linux-gnueabihf-strip arm thumb
{ cat /test/root.list
  echo "dir /lib 0755 0 0"
  for file in ld-linux-armhf.so.3 libc.so.6 libm.so.6 libstdc++.so.6 libgcc_s.so.1; do
    echo "file /lib/$file $(readlink -f $LIBRARIES/$file) 0755 0 0"
  done
  echo "file /root/arm /w/arm 0755 0 0"
  echo "file /root/thumb /w/thumb 0755 0 0"; } > root.list
o/usr/gen_init_cpio -t "$SOURCE_DATE_EPOCH" root.list > rootfs.cpio
${CROSS}gcc -E -nostdinc -undef -D__DTS__ -x assembler-with-cpp -I /b/linux/scripts/dtc/include-prefixes \
  -DROOTFS_START=0x8000000 -DROOTFS_END="$(printf "0x%x" $((0x8000000 + $(stat -c %s rootfs.cpio))))" \
  /test/raspizero2w.dts > board.dts
o/scripts/dtc/dtc -q -I dts -O dtb -o board.dtb board.dts
${CROSS}gcc -DNO_GIC -nostdlib -static -Wl,--build-id=none -Wl,--defsym=RAM=0 -DDEVICETREE='"board.dtb"' -DROOTFS='"rootfs.cpio"' \
  -DUART=0x3f201000 -Wl,--no-warn-rwx-segments -T /test/boot.ld -o /out/linux-user32.elf /interrupt/firmware.S /test/boot.S
grep -h "warning:" linux.log | sort | uniq -c || true
