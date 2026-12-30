"""Boots Linux on the Raspberry Pi Zero 2 W as far as it can be saved, or on the Raspberry Pi 4 or 5, saves on the way, and goes on from each
snapshot in a new process: the next snapshot has to be the same as that of the run that was not interrupted, in every
byte of every file, and so has the console.

    linux.py <athrill3> <directory with linux-raspizero2w.elf and linux-raspizero2w-smp.elf> <cores> <off|0|default>
             <first ms> <last ms> <restores> [--board pi4|pi5]

For the Zero 2 W the kernel's Devicetree is changed in the program: what the board does not have is off. The Raspberry Pi 4
has linux-raspi4.elf and linux-raspi4-smp.elf, and the whole board of the other tests. On one core its shell uses GPIO, SPI,
I2C and PWM too. The Raspberry Pi 5 has linux-raspi5.elf and linux-raspi5-smp.elf.
"""
import argparse
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import types

from run import first_difference, look

TEST = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TEST.parent / "tools" / "raspberry_pi_os"))
import boards
import boot
from devicetree import Devicetree, MAGIC

BOARD = types.SimpleNamespace(directory="raspizero2w_snapshot", missing=boards.ZERO2W.missing)


def fit(program, parameters=()):
    """The program with a Devicetree for the board, in the place of its own"""
    at = -1
    while True:
        at = program.index(struct.pack(">I", MAGIC), at + 1)
        size, structure, strings = struct.unpack_from(">3I", program, at + 4)
        if 40 <= structure < size and strings < size < 1 << 20:
            break
    tree = Devicetree(program[at:at + size])
    for name, value in parameters:
        tree.set_parameter(name, value)
    boot.switch_off_missing(tree, model=BOARD)
    tree.root.children = [node for node in tree.root.children
                          if b"virtio,mmio" not in node.properties.get("compatible", b"")]
    for _, node in tree.root.walk():
        if node.text("status") == "disabled":		# makes room
            node.properties = {name: value for name, value in node.properties.items()
                               if name not in ("pinctrl-names", "pinctrl-0", "dmas", "dma-names")}
    changed = tree.to_bytes()
    if len(changed) > size:
        raise SystemExit(f"the Devicetree has {len(changed)} bytes, {size} are there")
    return program[:at] + changed + bytes(size - len(changed)) + program[at + size:]


DIRECTORIES = {"zero2w": "raspizero2w", "pi4": "raspi4", "pi5": "raspi5"}


class Linux:
    def __init__(self, options, work):
        self.options, self.work = options, work
        zero2w, pi4 = options.board == "zero2w", options.board == "pi4"
        directory = TEST / DIRECTORIES[options.board]
        self.memory = directory / "memory.txt"
        program = (options.images / f"linux-{directory.name}{'-smp' if options.cores == 4 else ''}.elf").read_bytes()
        (work / "linux.elf").write_bytes(fit(program) if zero2w else program)
        commands = (TEST / "linux" / "commands.txt").read_text()
        if options.cores == 4:
            commands += (TEST / "linux" / "commands-smp.txt").read_text()
        elif pi4:
            commands += (TEST / "linux" / "commands-raspi4.txt").read_text()
        (work / "commands.txt").write_text(commands)
        settings = ["DEVICE_CPU_FREQ 100", "DEBUG_FUNC_ENABLE_SKIP_CLOCK 1", "DEVICE_CONFIG_CONSOLE_STDIN 0",
                    f"DEVICE_CONFIG_DEVICE_TREE {(TEST / BOARD.directory if zero2w else directory) / 'board.dtb'}",
                    "DEVICE_CONFIG_PL011_RX_FILE commands.txt", "DEVICE_CONFIG_PL011_RX_PROMPT athrill%23%20"]
        if options.jit != "off":
            settings.append("DEVICE_CONFIG_ARMV8A_JIT 1")
        if options.jit == "0":
            settings.append("DEVICE_CONFIG_ARMV8A_JIT_THRESHOLD 0")
        (work / "device.txt").write_text("\n".join(settings) + "\n")

    def run(self, end, saves, console, restore=None):
        command = [self.options.athrill3, "--max-delay-usec", str(self.options.delay)]
        if restore:
            command += ["--restore", restore]
        for time, path in saves:
            command += ["--save", f"{time}us:{path}"]
        command += ["--machine", f"-c{self.options.cores}", "-m", self.memory, "-d", "device.txt",
                    "-t", str(end * 100), "--log", "log.txt", "--console-log", console, "linux.elf"]
        result = subprocess.run([str(word) for word in command], cwd=self.work, capture_output=True)
        if result.returncode:
            raise SystemExit(f"exit status {result.returncode}: {result.stderr.decode()[-2000:]}")
        return (self.work / console).read_bytes()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("athrill3", type=Path)
    parser.add_argument("images", type=Path)
    parser.add_argument("cores", type=int, choices=[1, 4])
    parser.add_argument("jit", choices=["off", "0", "default"])
    parser.add_argument("first", type=int)
    parser.add_argument("last", type=int)
    parser.add_argument("restores", type=int)
    parser.add_argument("--board", choices=DIRECTORIES, default="zero2w")
    parser.add_argument("--delay", type=int, default=100)
    parser.add_argument("--console", type=Path, help="keeps what the system wrote")
    options = parser.parse_args()
    options.athrill3 = options.athrill3.resolve()
    options.images = options.images.resolve()
    options.console = options.console and options.console.resolve()
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        linux = Linux(options, work)
        step = (options.last - options.first) * 1000 // options.restores
        step -= step % options.delay
        times = [options.first * 1000 + i * step for i in range(options.restores + 1)]
        saves = [(time, work / f"at-{time}") for time in times]
        whole = linux.run(times[-1] + options.delay, saves, "whole.txt")
        seen, failed = set(), 0
        for (time, source), (following, expected) in zip(saves, saves[1:]):
            look(source, options.cores, seen)
            output = work / "restored"
            rest = linux.run(following + options.delay, [(following, output)], "rest.txt", source)
            difference = first_difference(expected, output)
            if not difference and rest not in whole:
                difference = "the console"
            if difference:
                failed += 1
                print(f"{time / 1000} ms: {difference}", flush=True)
            subprocess.run(["rm", "-rf", output, source], check=True)
        print(f"Linux, {options.board}, {options.cores} cores, jit={options.jit}: {options.restores} restores, {failed} differences, "
              f"{len(whole)} characters, met: {' '.join(sorted(seen))}")
        if options.console:
            options.console.write_bytes(whole)
        raise SystemExit(1 if failed else 0)


if __name__ == "__main__":
    main()
