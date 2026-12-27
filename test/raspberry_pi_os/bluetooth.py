#!/usr/bin/env python3
"""Two Raspberry Pi OS cards in one athrill3 find each other by Bluetooth LE and exchange values. No login needed.

python3 test/raspberry_pi_os/bluetooth.py build/athrill3 ../athrill-device/build/athrill_device_bus.so pi/card.img
The image is only read. Each machine starts its own copy with a script instead of systemd.
SPDX-License-Identifier: MIT
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "raspberry_pi_os"))
import boot

SECONDS = 54
SERVICE = "12345678-1234-5678-1234-56789abcde00"
VALUE = "12345678-1234-5678-1234-56789abcde01"
OFFERED = bytes(range(0x30, 0x30 + 60))
WRITTEN = b"WORLD" + bytes(range(1, 32))

# The kernel gives what is after -- to init.
INIT = '/bin/sh -- -c "mount -t devtmpfs d /dev; mount -t vfat -o ro /dev/mmcblk0p1 /mnt; . /mnt/bt.sh"'
START = """export PATH=/usr/sbin:/usr/bin:/sbin:/bin TERM=dumb HOME=/root
mount -t proc p /proc; mount -t sysfs s /sys; mount -t tmpfs r /run; mount -t tmpfs t /tmp
mount -o remount,rw /
modprobe hci_uart
mkdir -p /run/dbus; dbus-uuidgen --ensure; dbus-daemon --system --fork
/usr/libexec/bluetooth/bluetoothd -n > /tmp/bluetoothd 2>&1 &
for i in $(seq 100); do [ -e /sys/class/bluetooth/hci0 ] && break; sleep 0.1; done
sleep 2
for f in /sys/class/rfkill/*/soft; do echo 0 > $f; done
sleep 1
"""


def text(data):
    return " ".join(f"0x{byte:02x}" for byte in data)


def talk(*lines):
    """bluetoothctl with these lines; a number is a time to wait"""
    says = "; ".join(f"sleep {line}" if isinstance(line, (int, float)) else f"echo '{line}'" for line in lines)
    return f"({says}; echo quit) | bluetoothctl > /tmp/out 2>&1; cat /tmp/out\n"


GUESTS = (
    talk("menu gatt", f"register-service {SERVICE}", 0.5, "yes", 0.5,
         f"register-characteristic {VALUE} read,write,notify", 0.5, text(OFFERED), 0.5, "register-application", 1, "back",
         "advertise.name athrill-one", "advertise on", 18, "menu gatt", f"select-attribute local {VALUE}", 0.5,
         f'write "{text(OFFERED[::-1])}"', 7),
    "sleep 4\n" + talk("scan on", 4, "scan off", 1) +
    "A=$(bluetoothctl devices | grep athrill-one | cut -d' ' -f2)\n" +
    talk("connect '$A'", 5, "menu gatt", f"select-attribute {VALUE}", 0.5, "read", 1, f'write "{text(WRITTEN)}"', 1,
         "notify on", 8, "notify off", 1, "back", "disconnect '$A'", 4))


def machine(work, image, number):
    work.mkdir()
    card = work / "card.img"
    boot.card.copy_image(str(image), str(card), 0)
    with boot.card.BootPartition(card, writable=True) as partition:
        partition.add_file("bt.sh", (START + GUESTS[number] + "echo BT-END; exec sleep 1000\n").encode())
    board = boot.Devicetree(boot.board_blob(True))
    with boot.card.BootPartition(card) as partition:
        program = boot.make_program(partition, serial_init=INIT, seed=number + 1, bluetooth=True, board=board)
    board.node("/serial@3f201000/bluetooth").set_text("athrill,bus", "air")
    (work / "system.elf").write_bytes(program)
    (work / "board.dtb").write_bytes(board.to_bytes())
    (work / "device.txt").write_text(
        f"DEVICE_CPU_FREQ {boot.CPU_MHZ}\nDEBUG_FUNC_ENABLE_SKIP_CLOCK 1\nDEVICE_CONFIG_ARMV8A_JIT 1\n"
        f"DEVICE_CONFIG_DEVICE_TREE {work / 'board.dtb'}\nDEVICE_CONFIG_SDCARD_IMAGE {card}\n")
    return ["--machine", "-c4", "-m", str(Path(boot.BOARD) / "memory.txt"), "-d", str(work / "device.txt"),
            "--console-log", str(work / "console"), "--log", str(work / "log"),
            "-t", str(SECONDS * boot.CPU_MHZ * 1000000), str(work / "system.elf")]


def values(console):
    """The bytes that bluetoothctl shows: lines of up to 16 with their characters"""
    found = re.findall(r"^  ((?:[0-9a-f]{2} ){1,16}) ", console, re.M)
    return bytes.fromhex("".join(found))


def run(args, directory):
    config = directory / "buses.json"
    config.write_text(json.dumps({"buses": [{"name": "air", "type": "radio"}]}))
    command = [str(args.athrill), "--device-bus", str(args.bus), "--bus-config", str(config), "--max-delay-usec", "1000"]
    works = [directory / str(n) for n in range(2)]
    for n, work in enumerate(works):
        command += machine(work, args.image, n)
    result = subprocess.run(command, cwd=directory, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                            text=True, errors="replace", timeout=900)
    record = [(work / "console").read_bytes() for work in works]
    plain = [re.sub(r"\x1b\[[0-9;?]*[a-zA-Z]|[\x01\x02]", "", console.decode(errors="replace")).replace("\r", "\n")
             for console in record]
    counts = [line for line in result.stderr.splitlines() if "device bus: bus air," in line]
    checks = {
        "exit status": result.returncode == 0,
        "connected": "Connection successful" in plain[1],
        "read and notified": OFFERED in values(plain[1]) and OFFERED[::-1] in values(plain[1]),
        "written": WRITTEN in values(plain[0]),
        "disconnected": "disconnected with reason" in plain[0] and "disconnected with reason" in plain[1],
        "to the end": all("BT-END" in console for console in plain),
        "both on the air": len(counts) == 2,
    }
    failed = [name for name, passed in checks.items() if not passed]
    if failed:
        raise RuntimeError("\n".join([*(console[-5000:] for console in plain), result.stderr[-2000:], f"not {failed}"]))
    return record, counts


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("athrill", "bus", "image"):
        parser.add_argument(name, type=lambda value: Path(value).resolve())
    parser.add_argument("--runs", type=int, default=2, help="how often (%(default)s)")
    args = parser.parse_args()
    first = None
    for number in range(args.runs):
        with tempfile.TemporaryDirectory() as directory:
            record = run(args, Path(directory).resolve())
        first = first or record
        if record != first:
            raise RuntimeError(f"run {number + 1} is not the same as the first")
        print(f"Run {number + 1}: found, connected, read, written, notified, disconnected", flush=True)
    print(*first[1], sep="\n")
    print("Record", hashlib.sha256(b"".join(first[0]) + "\n".join(first[1]).encode()).hexdigest()[:16])


if __name__ == "__main__":
    main()
