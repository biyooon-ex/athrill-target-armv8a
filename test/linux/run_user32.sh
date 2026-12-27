#!/bin/sh
# Boots Linux with 32-bit programs on Athrill's Raspberry Pi Zero 2 W, four cores:
#   test/linux/run_user32.sh <athrill3> [threads]
# From the shell's first prompt on the output has to be QEMU's (user32.expected, by build_user32.sh).
# threads: a thread for each core. With ATHRILL_TEST_JIT=<n> it runs with the JIT, which translates
# 64-bit code after n visits.
set -e
athrill="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
dir="$(cd "$(dirname "$0")" && pwd)"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
cd "$work"
cp "$dir/device.txt" .
cp "$dir/commands-user32.txt" commands.txt
cp "$dir/../raspizero2w/memory.txt" "$dir/../raspizero2w/board.dtb" .
echo "DEVICE_CONFIG_ARMV8A_AARCH32_EL0 1" >> device.txt
[ "$2" != threads ] || echo "DEBUG_FUNC_PARALLEL_CORES 1" >> device.txt
[ -z "$ATHRILL_TEST_JIT" ] || printf 'DEVICE_CONFIG_ARMV8A_JIT 1\nDEVICE_CONFIG_ARMV8A_JIT_THRESHOLD %s\n' "$ATHRILL_TEST_JIT" >> device.txt
# Athrill's result at the end of its time (-t) is 1.
"$athrill" -c4 -m memory.txt -d device.txt -t 12000000000 "$dir/build/linux-user32.elf" > all.txt 2> error.txt || true
tr -d '\r' < all.txt | awk '{ if (match($0, /\[ *[0-9]+\.[0-9]+\] hrtimer: interrupt took [0-9]+ ns$/)) printf "%s", substr($0, 1, RSTART - 1); else print }' \
  | sed -n '/^athrill# /,$p' | sed -e 's/EXIT for timeout.*//' -e '/^ARMV8A: core/d' > output.txt
diff "$dir/user32.expected" output.txt || { echo "linux-user32: not QEMU's output"; tail -5 all.txt; exit 1; }
if [ "$2" = threads ] && ! grep -q '^INFO: 4 cores in threads' error.txt; then
  echo "linux-user32: the cores did not run in threads"
  exit 1
fi
if [ -n "$ATHRILL_TEST_JIT" ] && ! grep '^INFO: JIT: [1-9]' error.txt; then
  echo "linux-user32: the JIT did not run"
  exit 1
fi
echo "linux-user32: $(wc -l < output.txt) lines as QEMU"
grep '^ARMV8A: core' all.txt
