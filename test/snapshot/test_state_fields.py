"""Check that removing a field of a core or of an interrupt controller fails the coverage check."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


if not shutil.which("clang"):
    sys.exit(77)

for name, line, member in (("armv8a_state.c", "ATHRILL_STATE_U64(io, core, vector);", "TargetCoreType.vector"),
                           ("gic.c", "ATHRILL_STATE_U32(io, interface, active_priorities, UINT32_MAX);",
                            "GicV2CpuType.active_priorities"),
                           ("bcm2837_interrupts.c", "ATHRILL_STATE_U32(io, c, fiq_control, 0xFFU);",
                            "Armv8aBcm2837Tag.fiq_control")):
    args = sys.argv[1:]
    source = next(Path(arg) for arg in args if arg.endswith("/" + name))
    original = source.read_text()
    if original.count(line) != 1:
        raise AssertionError(f"{name}: {line}")
    with tempfile.TemporaryDirectory() as tmp:
        copy = Path(tmp) / name
        args[args.index(str(source))] = str(copy)
        copy.write_text(original.replace(line, ""))
        result = subprocess.run([sys.executable, "-B", *args], capture_output=True, text=True)
        expected = f"{name}: {member} is missing"
        if result.returncode != 1 or expected not in result.stderr.splitlines():
            raise AssertionError(f"Expected {expected!r}, got {result.stderr!r}")
        print(expected)
