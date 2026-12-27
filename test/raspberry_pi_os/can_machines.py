#!/usr/bin/env python3
"""Two bare-metal Zero 2 W machines. Needs clang and llvm-objcopy on PATH.

python3 test/raspberry_pi_os/can_machines.py build/athrill3 ../athrill-device/build/athrill_device_bus.so
SPDX-License-Identifier: MIT
"""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

import can


def program(work, n):
    source = Path(__file__).with_name("can.S")
    obj = work / f"code{n}.o"
    code = work / f"code{n}.bin"
    subprocess.run(["clang", "-target", "aarch64-none-elf", "-c", f"-DNODE={n}", source, "-o", obj], check=True)
    subprocess.run(["llvm-objcopy", "-O", "binary", "-j", ".text", obj, code], check=True)
    elf = work / f"machine{n}.elf"
    elf.write_bytes(can.boot.elf([(0x200000, code.read_bytes())]))
    return elf


def run(work, cycle, programs):
    config = work / "buses.json"
    config.write_text(json.dumps({"buses": [{"name": "can1", "type": "can", "cycle_us": cycle, "delay_us": 0}]}))
    command = [str(Path(sys.argv[1]).resolve()), "--device-bus", str(Path(sys.argv[2]).resolve()),
               "--bus-config", str(config), "--max-delay-usec", str(cycle)]
    for n, elf in enumerate(programs):
        command += ["--machine", "-c1", "-m", str(Path(can.boot.BOARD) / "memory.txt"),
                    "-d", "device.txt", "-t", "500000", "--console-log", f"console{n}", "--log", f"log{n}", str(elf)]
    result = subprocess.run(command, cwd=work, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                            text=True, timeout=30, check=True)
    record = [line for line in result.stderr.splitlines() if "device bus: bus can1," in line]
    consoles = [(work / f"console{n}").read_text() for n in range(2)]
    if consoles != ["B\n", "A\n"] or len(record) != 2 or any("sent 1, received 1" not in s for s in record):
        raise RuntimeError(f"consoles {consoles!r}\n{result.stderr[-2000:]}")
    if "arbitration lost 0" not in record[0] or "arbitration lost 1" not in record[1]:
        raise RuntimeError(record)
    return consoles + record


def main():
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        board = can.boot.Devicetree((Path(can.boot.BOARD) / "board.dtb").read_bytes())
        can.boot.add_can(board, "can1")
        (work / "board.dtb").write_bytes(board.to_bytes())
        (work / "device.txt").write_text("DEVICE_CONFIG_DEVICE_TREE board.dtb\nDEVICE_CPU_FREQ 300\n"
                                          "DEBUG_FUNC_ENABLE_SKIP_CLOCK 1\n")
        programs = [program(work, n) for n in range(2)]
        for cycle in (40, 1000):
            record = run(work, cycle, programs)
            if record != run(work, cycle, programs):
                raise RuntimeError("the CAN records differ")
            print(f"Cycle {cycle} us, same record twice")
            print(*record[2:], sep="\n")


if __name__ == "__main__":
    main()
