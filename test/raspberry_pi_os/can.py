#!/usr/bin/env python3
"""Run two Raspberry Pi OS cards twice in one athrill3 per run. No network or login needed.

python3 test/raspberry_pi_os/can.py build/athrill3 ../athrill-device/build/athrill_device_bus.so pi/card.img
The image is read only. Each machine starts its own copy with a shell as init.
SPDX-License-Identifier: MIT
"""
import argparse
import json
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "raspberry_pi_os"))
import boot


def commands(number):
    if number is None:
        code = """import socket,struct,time,subprocess
s=socket.socket(socket.AF_CAN,socket.SOCK_RAW,socket.CAN_RAW)
s.bind(('can0',))
s.send(struct.pack('=IB3x8s',0x123,3,b'CAN'))
time.sleep(1)
link=subprocess.check_output(['ip','-details','link','show','can0'],text=True)
print(link)
assert 'can state ERROR-PASSIVE' in link
print('CAN OK alone')
"""
    else:
        # Send from both machines at the same guest uptime.
        code = f"""import socket,struct,time
s=socket.socket(socket.AF_CAN,socket.SOCK_RAW,socket.CAN_RAW)
s.bind(('can0',))
s.settimeout(10)
n={number}
def send(i):
    s.send(struct.pack('=IB3x8s',0x100+n,2,bytes([n,i])))
def receive(i):
    packet=s.recv(16)
    ident,size,data=struct.unpack('=IB3x8s',packet)
    assert (ident,size,data[:2])==(0x101-n,2,bytes([1-n,i])),packet
    print('CAN RX',hex(ident),data[:size].hex())
time.sleep(max(0,20-time.monotonic()))
send(0)
receive(0)
if n==0:
    send(1)
    receive(1)
else:
    receive(1)
    send(1)
time.sleep(1)
print('CAN OK',n)
"""
    return ("modprobe mcp251x; "
            "ip link set can0 up type can bitrate 500000 && "
            f"python3 -c {shlex.quote('exec(' + repr(code) + ')')}; exec sleep 60\n")


def machine(work, image, number):
    work.mkdir()
    card = work / "card.img"
    shutil.copyfile(image, card)
    with boot.card.BootPartition(card) as partition:
        program = boot.make_program(partition, can=True, serial_init="/bin/sh")
    (work / "system.elf").write_bytes(program)
    board = boot.Devicetree((Path(boot.BOARD) / "board.dtb").read_bytes())
    boot.add_can(board, "can1" if number is not None else None)
    (work / "board.dtb").write_bytes(board.to_bytes())
    (work / "input").write_text(commands(number))
    (work / "device.txt").write_text(
        f"DEVICE_CPU_FREQ {boot.CPU_MHZ}\nDEBUG_FUNC_ENABLE_SKIP_CLOCK 1\n"
        "DEVICE_CONFIG_ARMV8A_JIT 1\n"
        f"DEVICE_CONFIG_DEVICE_TREE {work / 'board.dtb'}\nDEVICE_CONFIG_SDCARD_IMAGE {card}\n"
        f"DEVICE_CONFIG_PL011_RX_FILE {work / 'input'}\nDEVICE_CONFIG_PL011_RX_PROMPT #%20\n")
    return ["--machine", "-c4", "-m", str(Path(boot.BOARD) / "memory.txt"), "-d", str(work / "device.txt"),
            "--console-log", str(work / "console"), "--log", str(work / "log"),
            "-t", str(25 * boot.CPU_MHZ * 1000000), str(work / "system.elf")]


def alone(args, directory):
    work = directory / "alone"
    command = [str(args.athrill), *machine(work, args.image, None)]
    result = subprocess.run(command, cwd=directory, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                            text=True, errors="replace", timeout=180)
    console = (work / "console").read_text(errors="replace")
    if result.returncode or "CAN OK alone" not in console:
        raise RuntimeError(console[-2000:] + result.stderr[-2000:])
    print("Single node at 500 kbit/s reached ERROR-PASSIVE")


def run(args, directory):
    config = directory / "buses.json"
    config.write_text(json.dumps({"buses": [{"name": "can1", "type": "can", "cycle_us": 40, "delay_us": 0}]}))
    command = [str(args.athrill), "--device-bus", str(args.bus), "--bus-config", str(config), "--max-delay-usec", "40"]
    works = [directory / str(n) for n in range(2)]
    for n, work in enumerate(works):
        command += machine(work, args.image, n)
    result = subprocess.run(command, cwd=directory, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                            text=True, errors="replace", timeout=300)
    if result.returncode:
        raise RuntimeError(result.stderr[-2000:])
    record = []
    for n, work in enumerate(works):
        console = (work / "console").read_text(errors="replace")
        if f"CAN OK {n}" not in console:
            raise RuntimeError(console[-2000:] + result.stderr[-2000:])
        record.extend(line for line in console.splitlines() if line.startswith("CAN RX "))
    record.extend(line for line in result.stderr.splitlines() if "device bus: bus can1," in line)
    if len(record) != 6 or any("sent 2, received 2" not in line for line in record[4:]):
        raise RuntimeError(result.stderr[-2000:])
    return record


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("athrill", "bus", "image"):
        parser.add_argument(name, type=lambda value: Path(value).resolve())
    parser.add_argument("--alone", action="store_true", help="only the unacknowledged transmission test")
    args = parser.parse_args()
    if args.alone:
        with tempfile.TemporaryDirectory() as directory:
            alone(args, Path(directory))
        return
    with tempfile.TemporaryDirectory() as directory:
        record = run(args, Path(directory))
        print(*record, sep="\n")
    with tempfile.TemporaryDirectory() as directory:
        if run(args, Path(directory)) != record:
            raise RuntimeError("the CAN records differ")
    print("Same CAN record twice")
    with tempfile.TemporaryDirectory() as directory:
        alone(args, Path(directory))


if __name__ == "__main__":
    main()
