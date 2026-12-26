#!/usr/bin/env python3
"""python3 test/linux/keyboard.py <athrill3> <elf> <work directory>"""
from pathlib import Path
import sys
import tempfile

LINUX = Path(__file__).resolve().parent
sys.path.insert(0, str(LINUX.parent))
from console_input import consoles, exchange, read_until

PROMPT = b"athrill# "


def check(clients, deadline, lines, expected):
    replies = exchange(clients, lines, PROMPT, deadline)
    for number, reply in enumerate(replies):
        text = reply.replace(b"\r", b"")[:-len(PROMPT)]
        if not text.endswith(b"\n" + expected[number] + b"\n"):
            raise RuntimeError(f"machine {number}: unexpected reply {reply!r}")


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    athrill, elf, work = (Path(arg).resolve() for arg in sys.argv[1:])
    work.mkdir(parents=True, exist_ok=True)
    board = elf.with_name("board.dtb")
    memory = LINUX / "memory.txt"
    if "raspi4" in elf.name or "rtmouse" in elf.name:
        board = LINUX.parent / "raspi4" / "board.dtb"
        memory = board.with_name("memory.txt")
    with tempfile.TemporaryDirectory(dir=work) as directory:
        with consoles(athrill, elf, board, memory, Path(directory)) as run:
            clients, deadline = run
            for client in clients:
                read_until(client, PROMPT, deadline)
            lines = [f"echo I-am-{n}; expr 40 + {n}\n".encode() for n in range(2)]
            expected = [f"I-am-{n}\n{40 + n}".encode() for n in range(2)]
            check(clients, deadline, lines, expected)
            # Each command is 200 characters before the newline.
            payloads = [b"A" * 195, b"B" * 195]
            check(clients, deadline, [b"echo " + text + b"\n" for text in payloads], payloads)
    print("Both Linux consoles returned the right answers and all 200 characters")


if __name__ == "__main__":
    main()
