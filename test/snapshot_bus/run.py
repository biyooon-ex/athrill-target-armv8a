"""Two machines talk over a bus. Saves on the way, also with something on the line, and goes on from each snapshot
in a new process: the next snapshot has to be the same as that of the run that was not interrupted.

    run.py <athrill3> <athrill_device_bus.so> <uart|ethernet> <off|0|default>
"""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "snapshot"))
from run import CLOCKS, first_difference  # noqa: E402

WINDOW = 10		# us
CYCLE = 50		# of the bus, so that most saves are within a cycle
SAVES = range(1000, 3500, 70)
RIGHT, WRONG, SENT = 19, 20, 21		# registers
PROGRAMS = {
    "uart": ("board.dtb", {"type": "serial"}),
    "ethernet": ("../snapshot_bus_ethernet/board.dtb", {"type": "ethernet", "speed_mbps": 100}),
}


def registers(path, machine):
    part = next(part for part in json.loads((path / "snapshot.json").read_text())["machines"][machine]["parts"]
                if part["kind"] == "cpu")
    return struct.unpack_from("<31Q", (path / part["file"]).read_bytes())


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("athrill3", type=Path)
    parser.add_argument("bus", type=Path)
    parser.add_argument("program", choices=PROGRAMS)
    parser.add_argument("jit", choices=["off", "0", "default"])
    options = parser.parse_args()
    board, bus = PROGRAMS[options.program]
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        settings = [f"DEVICE_CPU_FREQ {CLOCKS}", "DEVICE_CONFIG_CONSOLE_STDIN 0",
                    f"DEVICE_CONFIG_DEVICE_TREE {HERE / board}"]
        if options.jit != "off":
            settings.append("DEVICE_CONFIG_ARMV8A_JIT 1")
        if options.jit == "0":
            settings.append("DEVICE_CONFIG_ARMV8A_JIT_THRESHOLD 0")
        (work / "device.txt").write_text("\n".join(settings) + "\n")
        (work / "buses.json").write_text(json.dumps(
            {"buses": [{"name": "line", **bus, "cycle_us": CYCLE, "delay_us": CYCLE}]}))

        def run(end, saves, restore=()):
            command = [options.athrill3.resolve(), "--device-bus", options.bus.resolve(), "--bus-config", "buses.json",
                       "--max-delay-usec", WINDOW, *restore]
            for time, path in saves:
                command += ["--save", f"{time}us:{path}"]
            for node in range(2):
                command += ["--machine", "-c1", "-m", HERE / "memory.txt", "-d", "device.txt", "-t", end * CLOCKS,
                            "--log", f"log{node}", "--console-log", f"console{node}", HERE / f"{options.program}{node}.elf"]
            result = subprocess.run([str(word) for word in command], cwd=work, capture_output=True, timeout=300)
            if result.returncode:
                raise SystemExit(f"exit status {result.returncode}: {result.stderr.decode()[-2000:]}")

        saves = [(time, work / f"at-{time}") for time in SAVES]
        run(saves[-1][0] + WINDOW, saves)
        differences, under_way = [], 0
        for (time, source), (following, expected) in zip(saves, saves[1:]):
            output = work / f"restored-{time}"
            run(following + WINDOW, [(following, output)], ("--restore", source))
            difference = first_difference(expected, output)
            if difference:
                differences.append(f"{time} us: {difference}")
        for _, path in saves:
            nodes = [registers(path, node) for node in range(2)]
            under_way += any(nodes[n][SENT] > nodes[1 - n][RIGHT] for n in range(2))
        nodes = [registers(saves[-1][1], node) for node in range(2)]
        print(f"{options.program} jit={options.jit}: {len(saves) - 1} restores, {len(differences)} differences, "
              f"{under_way} saves with something under way, received {[n[RIGHT] for n in nodes]}")
        print("\n".join(differences[:10]))
        if any(n[RIGHT] < 20 or n[WRONG] for n in nodes) or not under_way:
            raise SystemExit("the machines did not talk as they should")
        raise SystemExit(1 if differences else 0)


if __name__ == "__main__":
    main()
