#!/usr/bin/env python3
"""Two PL011 consoles on one TCP port. Both must echo only their own input."""
from contextlib import ExitStack, contextmanager
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time

TEST = Path(__file__).resolve().parent


def remaining(deadline):
    seconds = deadline - time.monotonic()
    if seconds <= 0:
        raise TimeoutError("console test timed out")
    return seconds


def attach(process, port, number, deadline):
    while True:
        if process.poll() is not None:
            raise RuntimeError(f"athrill3 exited with status {process.returncode}")
        try:
            client = socket.create_connection(("127.0.0.1", port), remaining(deadline))
            break
        except ConnectionRefusedError:
            time.sleep(0.02)
    try:
        client.settimeout(remaining(deadline))
        client.sendall(f"machine {number}\n".encode())
        reply = b""
        while not reply.endswith(b"\n"):
            client.settimeout(remaining(deadline))
            byte = client.recv(1)
            if not byte:
                raise RuntimeError(f"machine {number} closed during attach")
            reply += byte
        if reply != b"ok\n":
            raise RuntimeError(f"machine {number}: {reply!r}")
        return client
    except BaseException:
        client.close()
        raise


@contextmanager
def consoles(athrill, elf, board, memory, work, module=None):
    deadline = time.monotonic() + 55
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    config = work / "device.txt"
    config.write_text(f"DEVICE_CONFIG_DEVICE_TREE {board}\n"
                      "DEBUG_FUNC_ENABLE_SKIP_CLOCK 1\n"
                      "DEVICE_CONFIG_DEVICE_TICK_SKIP 1\n"
                      "DEBUG_FUNC_REAL_TIME 1\n")
    command = [str(athrill), "--console-port", str(port)]
    for number in range(2):
        command += ["--machine"]
        if number == 1 and module:
            command += ["--cpu", str(module)]
        command += ["--console", "tcp", "-c1", "-m", str(memory), "-d", str(config),
                    "-t", "10000000000", str(elf)]
    process = subprocess.Popen(command, cwd=work, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL)
    try:
        with ExitStack() as stack:
            clients = [stack.enter_context(attach(process, port, n, deadline)) for n in range(2)]
            yield clients, deadline
    finally:
        process.kill()
        process.wait(timeout=2)


def read_until(client, marker, deadline):
    output = bytearray()
    while not output.endswith(marker):
        client.settimeout(remaining(deadline))
        data = client.recv(4096)
        if not data:
            raise RuntimeError(f"console closed before {marker!r}: {output[-256:]!r}")
        output.extend(data)
    return bytes(output)


def exchange(clients, lines, marker, deadline):
    for client, line in zip(clients, lines):
        client.settimeout(remaining(deadline))
        client.sendall(line)
    return [read_until(client, marker, deadline) for client in clients]


def main():
    elf = TEST / "console_input" / "echo.elf"
    if not elf.is_file():
        print("Build test/console_input/echo.elf with test/console_input/build.sh")
        return 77
    athrill = Path(sys.argv[1]).resolve()
    module = Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else None
    uart = TEST / "uart"
    with tempfile.TemporaryDirectory() as directory:
        with consoles(athrill, elf, uart / "board.dtb", uart / "memory.txt", Path(directory), module) as run:
            clients, deadline = run
            for client in clients:
                read_until(client, b">", deadline)
            lines = [b"first " + b"A" * 200 + b"\n", b"second " + b"B" * 200 + b"\n"]
            replies = exchange(clients, lines, b"\n", deadline)
            if replies != lines:
                raise RuntimeError(f"wrong echoes: {replies!r}")
    print("Both machines echoed their own input")
    return 0


if __name__ == "__main__":
    sys.exit(main())
