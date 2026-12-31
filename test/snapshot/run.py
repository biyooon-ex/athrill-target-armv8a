"""Runs a test program, saves on the way, and goes on from each snapshot in a new process: the next snapshot has to be
the same as that of the run that was not interrupted, in every byte of every file.

    run.py <athrill3> <program> <image> <off|0|default> <cores> <first us> <last us> <restores>

0: the JIT translates everything at once, default: what is run often.
"""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import tempfile

TEST = Path(__file__).resolve().parents[1]
CLOCKS = 100		# in a microsecond
REGISTERS = 31 * 8 + 32 * 16 + 2 * 8 + 15 + 8 + 215 * 8


def files(path):
    return {p.relative_to(path): p.read_bytes() for p in path.rglob("*") if p.is_file()}


def first_difference(a, b):
    left, right = files(a), files(b)
    for path in sorted(left.keys() | right.keys()):
        x, y = left.get(path), right.get(path)
        if x != y:
            if x is None or y is None:
                return f"{path} is missing"
            return f"{path} at byte {next((i for i, (p, q) in enumerate(zip(x, y)) if p != q), min(len(x), len(y)))}"
    return None


def look(path, cores, seen):
    """What the cores were doing at the save: a test that never meets a case says nothing about it."""
    manifest = json.loads((path / "snapshot.json").read_text())
    part = next(part for part in manifest["machines"][0]["parts"] if part["kind"] == "cpu")
    if (part["type"], part["version"]) != ("armv8a", 1):
        raise SystemExit("this test reads version 1 of the cores' state")
    data = (path / part["file"]).read_bytes()
    at = 0
    for _ in range(cores):
        at += REGISTERS + 16
        event, _, halted, timers, exclusive = struct.unpack_from("<BBBIB", data, at)
        at += 8
        seen.update(name for name, on in (("event", event), ("halted", halted), ("timer", timers)) if on)
        if exclusive:
            _, size, physical = struct.unpack_from("<QIQ", data, at)
            at += 20
            if physical != 2 ** 64 - 1:
                seen.add("exclusive")
                at += size
    if at + 1 != len(data):
        raise SystemExit("the cores' state has another size")


class Program:
    def __init__(self, options, work):
        self.options, self.work = options, work
        self.directory = TEST / options.program
        jit = options.jit
        board = "psci" if options.program == "psci" else "snapshot"
        settings = [f"DEVICE_CPU_FREQ {CLOCKS}", "DEVICE_CONFIG_CONSOLE_STDIN 0",
                    f"DEVICE_CONFIG_DEVICE_TREE {TEST / board / 'board.dtb'}"]
        if options.program == "aarch32":
            settings.append("DEVICE_CONFIG_ARMV8A_AARCH32_EL0 1")
        if jit != "off":
            settings.append("DEVICE_CONFIG_ARMV8A_JIT 1")
        if jit == "0":
            settings.append("DEVICE_CONFIG_ARMV8A_JIT_THRESHOLD 0")
        (work / "device.txt").write_text("\n".join(settings) + "\n")

    def run(self, end, saves, console, restore=None, timeout=300):
        command = [self.options.athrill3, "--max-delay-usec", str(self.options.delay)]
        if restore:
            command += ["--restore", restore]
        for time, path in saves:
            command += ["--save", f"{time}us:{path}"]
        command += ["--machine", f"-c{self.options.cores}", "-m", self.directory / "memory.txt",
                    "-d", self.work / "device.txt", "-t", str(end * CLOCKS), "--log", self.work / "log",
                    "--console-log", self.work / console, self.directory / f"{self.options.image}.elf"]
        result = subprocess.run([str(word) for word in command], cwd=self.work, capture_output=True, timeout=timeout)
        if result.returncode:
            raise SystemExit(f"exit status {result.returncode}: {result.stderr.decode()[-2000:]}")
        return (self.work / console).read_bytes()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("athrill3", type=Path)
    parser.add_argument("program")
    parser.add_argument("image")
    parser.add_argument("jit", choices=["off", "0", "default"])
    parser.add_argument("cores", type=int)
    parser.add_argument("first", type=int)
    parser.add_argument("last", type=int)
    parser.add_argument("restores", type=int)
    parser.add_argument("--delay", type=int, default=1)
    parser.add_argument("--see", nargs="*", default=[], help="what a snapshot has to have met")
    options = parser.parse_args()
    options.athrill3 = options.athrill3.resolve()
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        program = Program(options, work)
        step = (options.last - options.first) // options.restores
        times = [options.first + i * step for i in range(options.restores + 1)]
        saves = [(time, work / f"at-{time}") for time in times]
        whole = program.run(times[-1] + options.delay, saves, "whole.txt")
        seen = set()
        for _, source in saves:
            look(source, options.cores, seen)
        differences = []
        for (time, source), (following, expected) in zip(saves, saves[1:]):
            output = work / f"restored-{time}"
            rest = program.run(following + options.delay, [(following, output)], "rest.txt", source)
            difference = first_difference(expected, output)
            if not difference and rest not in whole:
                difference = "the console"
            if difference:
                differences.append(f"{time} us: {difference}")
        print(f"{options.image} jit={options.jit}: {options.restores} restores, {len(differences)} differences, "
              f"{len(whole)} characters, met: {' '.join(sorted(seen))}")
        print("\n".join(differences[:10]))
        missing = set(options.see) - seen
        if missing:
            raise SystemExit(f"not met: {' '.join(sorted(missing))}")
        raise SystemExit(1 if differences else 0)


if __name__ == "__main__":
    main()
