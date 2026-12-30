#!/usr/bin/env python3
"""Starts Raspberry Pi OS, saves on the way, and goes on from each snapshot in a new process: the next snapshot has to be
the same as that of the run that was not interrupted, in every byte of every file, and so has the console.

python3 test/raspberry_pi_os/restore.py build/athrill3 pi/card.img --board pi4 --login

The card has to have been started before, as its first start ends in a restart. It is read only: a copy is used.
With --login the system has to come to its login prompt before the last restore.
SPDX-License-Identifier: MIT
"""
import argparse
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "snapshot"))
from linux import BOARD, TEST, fit
from run import first_difference, look
import boards
import boot

DELAY = 100		# us


class System:
    def __init__(self, options, work):
        self.options, self.work = options, work
        self.model = boards.BOARDS[options.board]
        card = work / "card.img"
        boot.card.copy_image(str(options.image), str(card), options.image.stat().st_size)
        with boot.card.BootPartition(card) as partition:
            program = boot.make_program(partition, seed="1", model=self.model)
        board = self.model.directory
        if self.model is boards.ZERO2W:		# the board without Wi-Fi and USB
            program, board = fit(program), BOARD.directory
        (work / "system.elf").write_bytes(program)
        (work / "device.txt").write_text(
            f"DEVICE_CPU_FREQ {boot.CPU_MHZ}\nDEBUG_FUNC_ENABLE_SKIP_CLOCK 1\nDEVICE_CONFIG_ARMV8A_JIT 1\n"
            "DEVICE_CONFIG_CONSOLE_STDIN 0\nDEVICE_CONFIG_ARMV8A_AARCH32_EL0 1\n"
            f"DEVICE_CONFIG_DEVICE_TREE {TEST / board / 'board.dtb'}\nDEVICE_CONFIG_SDCARD_IMAGE card.img\n")

    def run(self, end, saves, console, restore=None):
        """Up to a time in us; the console"""
        command = [self.options.athrill, "--max-delay-usec", DELAY]
        if restore:
            command += ["--restore", restore]
        for time, path in saves:
            command += ["--save", f"{time}us:{path}"]
        command += ["--machine", "-c4", "-m", TEST / self.model.directory / "memory.txt", "-d", "device.txt", "-t", end * boot.CPU_MHZ,
                    "--log", "log.txt", "--console-log", console, "system.elf"]
        result = subprocess.run([str(word) for word in command], cwd=self.work, capture_output=True)
        if result.returncode:
            raise SystemExit(f"exit status {result.returncode}: {result.stderr.decode(errors='replace')[-2000:]}")
        return (self.work / console).read_bytes()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("athrill", "image"):
        parser.add_argument(name, type=lambda value: Path(value).resolve())
    parser.add_argument("--board", choices=boards.BOARDS, default="zero2w")
    parser.add_argument("--first", type=int, default=4000, help="ms of the first save")
    parser.add_argument("--last", type=int, default=124000, help="ms of the last one, which is only compared")
    parser.add_argument("--restores", type=int, default=12)
    parser.add_argument("--login", action="store_true")
    parser.add_argument("--directory", type=Path, help="where the files are while it runs")
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(dir=options.directory) as directory:
        work = Path(directory).resolve()
        system = System(options, work)
        step = (options.last - options.first) * 1000 // options.restores // DELAY * DELAY
        times = [options.first * 1000 + i * step for i in range(options.restores + 1)]
        saves = [(time, work / f"at-{time}") for time in times]
        whole = system.run(times[-1] + DELAY, saves, "whole.txt")
        if options.login and b" login:" not in whole:
            raise SystemExit(f"no login prompt: {whole[-1000:].decode(errors='replace')}")
        seen, failed = set(), 0
        for (time, source), (following, expected) in zip(saves, saves[1:]):
            look(source, 4, seen)
            output = work / "restored"
            rest = system.run(following + DELAY, [(following, output)], "rest.txt", source)
            difference = first_difference(expected, output)
            if not difference and rest not in whole:
                difference = "the console"
            if difference:
                failed += 1
            print(f"{time / 1e6:.1f} s: {difference or 'the same'}", flush=True)
            shutil.rmtree(output)
            shutil.rmtree(source)
        print(f"{system.model.title}: {options.restores} restores, {failed} differences, {len(whole)} characters, "
              f"{'with' if b' login:' in whole else 'without'} the login prompt, met: {' '.join(sorted(seen))}")
        raise SystemExit(1 if failed else 0)


if __name__ == "__main__":
    main()
