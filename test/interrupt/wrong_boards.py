#!/usr/bin/env python3
"""A Devicetree whose interrupts do not fit the board's interrupt controller is refused at the start.

python3 test/interrupt/wrong_boards.py build/athrill3
SPDX-License-Identifier: MIT
"""
from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "tools"))
import generate_test_dtb as boards

DEVICE = "serial@a100000"
GIC = "interrupt-controller@8000000"
BANKS = "interrupt-controller@3f00b200"
CORES = "interrupt-controller@40000000"


def gic_board(interrupts, cells=3):
    board = dict(boards.BOARDS["interrupt"])
    board[GIC] = {**board[GIC], "#interrupt-cells": [cells]}
    board[DEVICE] = {**board[DEVICE], "interrupts": interrupts}
    return board


def banks_board(interrupts, cells=2):
    """The same with the controllers of the BCM2837"""
    board = gic_board(interrupts)
    del board[GIC], board["timer"]
    controllers = boards.raspizero2w_board()
    board[CORES] = controllers[CORES]
    board[BANKS] = {**controllers[BANKS], "#interrupt-cells": [cells]}
    return board


def both(board, other, *names):
    return {**board, **{name: {**other[name], "phandle": [90 + i]} for i, name in enumerate(names)}}


GOOD = {
    "GIC": gic_board([0, 48, 4]), "GIC, the last one": gic_board([0, 223, 4]),
    "bank 0": banks_board([0, 7]), "bank 2": banks_board([2, 31]),
}
BAD = {
    "GIC, 2 cells": gic_board([0, 5], 2), "GIC, a PPI": gic_board([1, 5, 4]), "GIC, behind the last one": gic_board([0, 224, 4]),
    "banks, 3 cells": banks_board([0, 64, 4], 3), "bank 0, behind the last one": banks_board([0, 8]), "bank 3": banks_board([3, 0]),
    "bank 2, behind the last one": banks_board([2, 32]), "a bank whose lines are over 32 bits": banks_board([0x08000000, 1]),
    "GIC, and the BCM2837's for the cores": both(gic_board([0, 48, 4]), banks_board([0, 7]), CORES),
    "GIC, and the BCM2837's for the devices": both(gic_board([0, 48, 4]), banks_board([0, 7]), BANKS),
}


def starts(athrill, board):
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        (work / "board.dtb").write_bytes(boards.blob(board))
        (work / "device.txt").write_text("DEVICE_CONFIG_DEVICE_TREE board.dtb\n")
        run = subprocess.run([athrill, "-c1", "-m", HERE / "memory.txt", "-d", "device.txt", "-t", "1000", HERE / "interrupt.elf"],
                             cwd=work, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
    refused = b"ERROR: DEVICE_CONFIG_DEVICE_TREE: " in run.stdout
    if not refused and b"EXIT for timeout(1000)" not in run.stdout:
        print(run.stdout.decode(errors="replace")[-2000:])
        raise SystemExit(f"it ended with {run.returncode}")
    return not refused


def main():
    athrill = Path(sys.argv[1]).resolve()
    failed = 0
    for group, expected in ((GOOD, True), (BAD, False)):
        for name, board in group.items():
            if starts(athrill, board) != expected:
                print(f"{name}: {'refused' if expected else 'taken'}")
                failed += 1
    print(f"{len(GOOD) + len(BAD)} boards, {failed} failed")
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
