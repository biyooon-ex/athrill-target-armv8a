# Save a machine and go on from there

`athrill3` can save a whole running computer: the cores, the memory, the devices and the changes to the SD card. Any
number of runs can then start at that moment, instead of booting again.

**It works for part of the Raspberry Pi Zero 2 W, and the file format can change.** The options, the rules and what a
snapshot contains are in Athrill's [Snapshots](https://github.com/toppers/athrill/blob/master/docs/snapshot.md).

## Try it

The released `athrill3` is built without it. Build with `-DATHRILL_ENABLE_MULTI_INSTANCE=ON`:

```sh
cmake -S . -B build-multi -DCMAKE_BUILD_TYPE=Release -DATHRILL_ENABLE_MULTI_INSTANCE=ON
cmake --build build-multi -j4
```

The example is a small program on four cores, with locks, timers and interrupts. No Linux image is needed:

```sh
athrill3=$PWD/build-multi/athrill3
test=$PWD/test/snapshot
mkdir ../snapshot-work && cd ../snapshot-work
cp "$test"/guest.elf "$test"/memory.txt "$test"/board.dtb .
printf 'DEVICE_CPU_FREQ 100\nDEVICE_CONFIG_DEVICE_TREE board.dtb\n' > device.txt
```

Save at 3 ms, and at 6 ms to compare. Then go on from 3 ms, save at 6 ms again and compare:

```sh
$athrill3 --save 3ms:ready --save 6ms:first --machine -c4 -m memory.txt -d device.txt -t 700000 guest.elf
$athrill3 --restore ready --save 6ms:second --machine -c4 -m memory.txt -d device.txt -t 700000 guest.elf
diff -r first second && echo same
```

The last command prints `same`.

## What can be saved

| | |
| --- | --- |
| Can be saved | one to four cores, A64 and 32-bit programs, with the interpreter or the JIT; on a Zero 2 W the SD card, the serial consoles, GPIO, SPI, I2C, PWM, the W5500 (Ethernet) and the MCP2515 (CAN); several machines, also with a serial or CAN bus between them |
| Refused for now | a board with **USB, Wi-Fi, Bluetooth** or virtio Ethernet, the Raspberry Pi 4 boards, cores in threads of their own (`DEBUG_FUNC_PARALLEL_CORES`) |

A save that is refused names each device in the way, and the run goes on. It is the Devicetree that counts, not whether
the program uses the device. **So the full Zero 2 W board of `tools/raspberry_pi_os/boot.py` is refused:** it always has
USB and the Wi-Fi chip. `test/raspizero2w_snapshot/board.dtb` is the same board without them, and
[`test/raspberry_pi_os/snapshot.py`](testing.md#saving-and-restoring) starts Raspberry Pi OS on it.

## Good to know

- **Compare with a run that also has `--save`.** `--save` and `--restore` stop the cores at every `--max-delay-usec`, 1 ms
  by default, so a run without them can differ.
- The JIT has to be on or off as in the run that saved.
- A snapshot holds the memory and the changes to the SD card, with keys and passwords in them. Look at what is in it
  before you give it away.
- Keep the image of the SD card unchanged as long as you need the snapshot.
