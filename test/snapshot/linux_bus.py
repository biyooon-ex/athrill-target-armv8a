"""Two Raspberry Pi 4 with Linux on an Ethernet bus ping each other. Saves on the way, and goes on from each snapshot in a
new process: the next snapshot has to be the same as that of the run that was not interrupted, in every byte of every
file, and so have the consoles.

    linux_bus.py <athrill3> <athrill_device_bus.so> <directory with linux-raspi4-smp.elf> <first ms> <last ms> <restores>
"""
import argparse
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

from run import first_difference

TEST = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TEST.parent / "tools" / "raspberry_pi_os"))
from devicetree import Devicetree

CYCLE = 50		# us, of the bus
CLOCKS = 100		# in a microsecond
COMMANDS = """ifconfig eth0 192.168.77.{own} netmask 255.255.255.0 up
until ping -c 1 -W 1 192.168.77.{other} > /dev/null; do :; done
ping -c 100000 -i 0.01 -s 1400 192.168.77.{other}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("athrill3", "bus", "images"):
        parser.add_argument(name, type=lambda value: Path(value).resolve())
    for name in ("first", "last", "restores"):
        parser.add_argument(name, type=int)
    options = parser.parse_args()
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory).resolve()
        for n in range(2):
            board = Devicetree((TEST / "raspi4" / "board.dtb").read_bytes())
            card = board.node("/ethernet@fd580000")
            card.set_text("athrill,bus", "line")
            card.properties["local-mac-address"] = bytes([2, 0, 0, 0, 0, 1 + n])
            (work / f"board{n}.dtb").write_bytes(board.to_bytes())
            (work / f"commands{n}.txt").write_text(COMMANDS.format(own=1 + n, other=2 - n))
            (work / f"device{n}.txt").write_text(
                f"DEVICE_CPU_FREQ {CLOCKS}\nDEBUG_FUNC_ENABLE_SKIP_CLOCK 1\nDEVICE_CONFIG_CONSOLE_STDIN 0\nDEVICE_CONFIG_ARMV8A_JIT 1\n"
                f"DEVICE_CONFIG_DEVICE_TREE board{n}.dtb\nDEVICE_CONFIG_PL011_RX_FILE commands{n}.txt\n"
                "DEVICE_CONFIG_PL011_RX_PROMPT athrill%23%20\n")
        (work / "buses.json").write_text(json.dumps(
            {"buses": [{"name": "line", "type": "ethernet", "speed_mbps": 100, "cycle_us": CYCLE, "delay_us": CYCLE}]}))

        def run(end, saves, name, restore=()):
            command = [options.athrill3, "--device-bus", options.bus, "--bus-config", "buses.json", "--max-delay-usec", CYCLE, *restore]
            for time, path in saves:
                command += ["--save", f"{time}us:{path}"]
            for n in range(2):
                command += ["--machine", "-c4", "-m", TEST / "raspi4" / "memory.txt", "-d", f"device{n}.txt", "-t", end * CLOCKS,
                            "--log", f"log{n}", "--console-log", f"{name}{n}", options.images / "linux-raspi4-smp.elf"]
            result = subprocess.run([str(word) for word in command], cwd=work, capture_output=True)
            if result.returncode:
                raise SystemExit(f"exit status {result.returncode}: {result.stderr.decode(errors='replace')[-2000:]}")
            return [(work / f"{name}{n}").read_bytes() for n in range(2)]

        step = (options.last - options.first) * 1000 // options.restores // CYCLE * CYCLE
        times = [options.first * 1000 + i * step for i in range(options.restores + 1)]
        saves = [(time, work / f"at-{time}") for time in times]
        whole = run(times[-1] + CYCLE, saves, "whole")
        failed = 0
        for (time, source), (following, expected) in zip(saves, saves[1:]):
            output = work / "restored"
            rest = run(following + CYCLE, [(following, output)], "rest", ("--restore", source))
            difference = first_difference(expected, output)
            if not difference and any(b not in a for a, b in zip(whole, rest)):
                difference = "a console"
            if difference:
                failed += 1
                print(f"{time / 1000} ms: {difference}", flush=True)
            shutil.rmtree(output)
            shutil.rmtree(source)
        answers = [len(re.findall(rb"1408 bytes from 192", console)) for console in whole]
        print(f"two Raspberry Pi 4 on Ethernet: {options.restores} restores, {failed} differences, answers to pings: {answers}")
        if min(answers) < 10:
            raise SystemExit("the machines did not talk as they should")
        raise SystemExit(1 if failed else 0)


if __name__ == "__main__":
    main()
