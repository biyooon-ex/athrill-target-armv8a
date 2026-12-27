# Raspberry Pi OS from your SD card

`tools/raspberry_pi_os/boot.py` starts the Raspberry Pi OS of an SD card on Athrill's
Raspberry Pi Zero 2 W: with the kernel, the Devicetree and the settings that are on the
card. The card is not changed. You give the tool an image of it, and the system works on a
copy of the image.

It is for macOS and Linux. On Windows it has not been tried.

## 1. Build

You need git, CMake, a C and C++ compiler, Python 3.8 or newer and libyaml (`brew install
libyaml`, `apt install libyaml-dev`). In an empty directory:

```bash
git clone https://github.com/toppers/athrill.git
git clone https://github.com/hakoniwalab/athrill-arm-common.git
git clone https://github.com/hakoniwalab/athrill-device.git
git clone https://github.com/hakoniwalab/athrill-target-armv8a.git
git clone https://github.com/zherczeg/sljit.git
git -C sljit checkout 23d64b7
cd athrill-target-armv8a
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DATHRILL_ENABLE_JIT=ON
cmake --build build -j4
```

The next commands are for this directory, `athrill-target-armv8a`.

## 2. The image of a card

The system has to be the 64-bit Raspberry Pi OS. On a running Raspberry Pi, `uname -m` says
`aarch64` then. Take one of these:

### Your own card

Shut the Raspberry Pi down, put the card into the computer's reader and find its name:

```bash
diskutil list external		# macOS
lsblk				# Linux
```

It is the one with the size of the card, such as `/dev/disk4` or `/dev/sdb`. Read it into a
file. `if=` is what is read and `of=` is what is written: **with the card behind `of=`,
everything on it would be lost.** The file gets as large as the card.

```bash
# macOS, for /dev/disk4; the r makes it faster
diskutil unmountDisk /dev/disk4
sudo dd if=/dev/rdisk4 of=my-card.img bs=4m

# Linux, for /dev/sdb
sudo umount /dev/sdb?
sudo dd if=/dev/sdb of=my-card.img bs=4M status=progress
sudo chown $USER my-card.img
```

The image has what the card has, passwords and keys too. Keep it as you keep the card.

### A new system

Download a 64-bit image from <https://www.raspberrypi.com/software/operating-systems/>, such
as Raspberry Pi OS Lite. It can stay an `.img.xz`. As nobody has a login on it yet, add
`--user` and a name in the next step; the tool asks for a password and turns ssh on.

## 3. Start

```bash
python3 tools/raspberry_pi_os/boot.py my-card.img
```

or for a new system

```bash
python3 tools/raspberry_pi_os/boot.py 2026-12-20-raspios-bookworm-arm64-lite.img.xz --user me
```

The terminal is the serial console: the kernel's messages come, and half a minute to a
minute later `raspberrypi login:`. A new system restarts by itself once, because it first
makes its file system as large as the card.

From another terminal:

```bash
ssh -p 2222 me@127.0.0.1
scp -P 2222 my-program me@127.0.0.1:
```

ssh says `Connection reset` or `Connection closed` until the system is up. With your own
card, ssh has to be on there (`sudo raspi-config`, or `sudo systemctl enable --now ssh` on the
serial console).

The machine reaches the internet through the computer, so `sudo apt update` works there.

### With a screen

```bash
python3 tools/raspberry_pi_os/boot.py my-card.img --screen
```

gives the machine a display of 1280 x 720, a USB keyboard and a USB mouse. Connect a VNC viewer
to `127.0.0.1:5901`; there is no password, and only programs on this computer reach the port.
`--screen 5902` takes another port. The keyboard sends what a US keyboard sends. Raspberry Pi OS
expects a British one until you change it (`sudo raspi-config`, "Localisation Options").

Drawing takes time, so the system is a little slower with a screen.

### The same run again

```bash
python3 tools/raspberry_pi_os/boot.py my-card.img --fresh --no-network --seed 7
```

With the same number and the same state of the card (`--fresh`), the system runs the same again,
in any directory, to the last random number and with the same time of day. **Give each of several
machines a number of its own:** the random numbers and the Ethernet, Wi-Fi and Bluetooth addresses come from it alone, so
two machines with one number have the same ones. A key that you
press, the network's cable and a screen's viewer come in real time and end that. Machines in one
`athrill3` on a bus of athrill-device (`--device-bus`) share a virtual time, so they run the same
again together. **Never make keys or passwords in a machine that was started with `--seed`**: who knows
the number can make them again, and what it has stored on the card came from it too.

## 4. End

```bash
sudo poweroff		# on the machine
```

ends Athrill too, and `sudo reboot` starts the system again. Ctrl+C does not go to the
machine: it ends Athrill at once, as if the power was cut.

What you did stays in the copy, `raspberry-pi/card.img`. Go on with it, without an image:

```bash
python3 tools/raspberry_pi_os/boot.py
```

`--fresh` with the image makes a new copy, and what was done on the old one is lost. `--dir`
has another directory for another system, `--ssh-port` another port than 2222, so that two run
at the same time. `--help` shows the rest.

## Wi-Fi

On the host, start a new card with Wi-Fi. For an existing copy, omit the image and `--user`.

```bash
python3 tools/raspberry_pi_os/boot.py --wifi --user me my-card.img
```

At the guest console, set your Wi-Fi country once (here Japan). This switches Wi-Fi on.

```bash
sudo raspi-config nonint do_wifi_country JP
```

A few seconds later the access point `athrill` is in the list. Then join it.

```bash
nmcli dev wifi list
```

```bash
sudo nmcli dev wifi connect athrill
```

NetworkManager saves the connection and makes it again at each start. Then ssh works from the
host:

```bash
ssh -p 2222 me@127.0.0.1
```

The stock driver sees one open 2.4 GHz access point. The model supports station mode
only, with no WPA or 5 GHz. Signal and speed are fixed because there is no radio.

With `--wifi`, the network program serves Wi-Fi and forwards SSH. Use `--wifi-port` to
choose its cable port. Ethernet is disconnected unless you give `--cable-port` for a
separate program such as `ethernet_tap.py`. With `--wifi --no-network` the access point
is still there. Add `--wifi-port 7700` to connect your own program to `127.0.0.1:7700`.
Remove `dtoverlay=disable-wifi` from the card configuration before using `--wifi`.

## What is there

| | |
| --- | --- |
| There | four cores (one after the other, in one thread of the host), 448 MB of memory, the SD card, the serial console, GPIO, SPI 0, the three I2C controllers, PWM 0, the watchdog, Ethernet, `vcgencmd` (temperature, clocks and voltages, which never change); with `--screen` a display, a USB keyboard and a USB mouse; with `--bluetooth` Bluetooth LE; with `--wifi` Wi-Fi to one open access point; 32-bit programs (`armhf`), slower than 64-bit ones |
| Not there | WPA and 5 GHz Wi-Fi, Classic Bluetooth, other USB devices, the camera, sound, the GPU and what draws with it, and the 32-bit system |

A Zero 2 W has no Ethernet. Here it has a WIZnet W5500 on SPI 0 with chip select 0 (GPIO 8)
and interrupt GPIO 25, a chip that can be bought and that Raspberry Pi OS has the driver for.

`--can` adds the card's `mcp2515-can1` overlay with `oscillator=16000000,interrupt=24`. The chip is on SPI0
CE1 (GPIO 7). With `--can --no-network` the Ethernet cable is disconnected unless you give `--cable-port`.
In the guest, use `sudo ip link set can0 up type can bitrate 500000`. For two machines see
[the CAN tests](testing.md#can-on-the-zero-2-w).

`--bluetooth` switches the board's Bluetooth on. As on the real board, it has the large UART then, and the serial
console is `ttyS0` on the small one. The card must not have `disable-bt` or `miniuart-bt` in its `config.txt`.
`bluetoothctl` works with Bluetooth LE. A machine alone hears nobody: for two machines see
[the Bluetooth tests](testing.md#bluetooth-on-the-zero-2-w). What the model can do is in `docs/bluetooth.md` of
athrill-device.

The I2C buses have no sensors attached.

The tool reads `config.txt` as the firmware does, `[pi02]`, `include`, `dtparam` and `dtoverlay`
too, and says which settings it leaves out. It adds the overlays `w5500` and, without `--bluetooth`,
`disable-bt`, both from the card, and turns off what the board does not have. The files on the card stay as they
are.

These messages of the kernel come from what is missing, and are no fault:

| Message | Why |
| --- | --- |
| `bcm2835_vchiq 3f00b840.mailbox: failed to set channelbase` | no GPU |
| `mmc0: host does not support reading read-only switch` | nor does the real board |

## If it does not work

| What you see | What it is |
| --- | --- |
| `ERROR: ... 32-bit ...` | the card has the 32-bit system |
| `ERROR: the network does not start` | another program, or another machine of this tool, has the port 2222: `--ssh-port 2223` |
| `Athrill ended with the status 1` | the lines before it say why; all are in `raspberry-pi/athrill.log` |
| no `login:` for minutes | the last kernel messages say what it waits for, often a mount in `/etc/fstab` that is not there |

Tried with Raspberry Pi OS Lite, Debian 12 (bookworm), 64-bit, kernel 6.12. How the tool itself
is tested is in [testing.md](testing.md).
