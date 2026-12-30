#!/usr/bin/env python3
"""Starts Raspberry Pi OS with a display and a USB keyboard, saves it while the keys of a viewer are still on their way over
USB and are drawn, and goes on from there without the viewer: each next snapshot has to be the same as that of the run that
was not interrupted, in every byte of every file, and so has the console.

python3 test/raspberry_pi_os/screen.py build/athrill3 pi/card.img --board pi4

When a key of a viewer arrives depends on the computer. So the comparison begins with a snapshot that has the keys already.
The image is read only: a copy starts with a shell as init.
SPDX-License-Identifier: MIT
"""
import argparse
from pathlib import Path
import re
import shlex
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "snapshot"))
from linux import TEST
from run import first_difference
import boards
import boot

DELAY = 100		# us
KEYS = "the quick brown fox jumps over the lazy dog " * 2 + "0123456789"
READY = re.compile(rb"^READY \d", re.M)		# not the program itself, which the console shows too
KEY = re.compile(rb"^KEY \d", re.M)
MODULES = "dwc2 usbhid hid-generic evdev"
WORK = """import struct,time,zlib,glob,mmap,os,select
while len(glob.glob('/sys/class/input/event*'))<2:		# the keyboard and the mouse
    time.sleep(0.1)
devices=[]
for path in glob.glob('/sys/class/input/event*'):
    name='/dev/input/'+path.split('/')[-1]
    if not os.path.exists(name):
        major,minor=map(int,open(path+'/dev').read().split(':'))
        os.makedirs('/dev/input',exist_ok=True)
        os.mknod(name,0o20600,os.makedev(major,minor))
    devices.append(open(name,'rb',buffering=0))
size=int(open('/sys/class/graphics/fb0/stride').read())*int(open('/sys/class/graphics/fb0/virtual_size').read().split(',')[1])
fb=open('/dev/fb0','r+b',buffering=0)
screen=mmap.mmap(fb.fileno(),size)
print('READY',size,flush=True)
n=0
while True:
    data=select.select(devices,[],[])[0][0].read(24)
    kind,code,value=struct.unpack('HHi',data[16:])
    if kind==1:
        n+=1
        at=n*4096%(size-4096)
        screen[at:at+4096]=bytes([code,value,n%256,255])*1024
        print('KEY',n,code,value,'%08x'%zlib.crc32(screen[:]) if n%16==0 else '',flush=True)
"""


class Viewer:
    """RFB 3.8, as far as it is needed to press keys"""
    def __init__(self, port):
        self.connection = socket.create_connection(("127.0.0.1", port), 30)
        self.read(12)
        self.connection.sendall(b"RFB 003.008\n")
        if 1 not in self.read(self.read(1)[0]):
            raise SystemExit("the screen asks for a password")
        self.connection.sendall(b"\1")
        self.read(4)
        self.connection.sendall(b"\1")
        self.read(struct.unpack(">20xI", self.read(24))[0])

    def read(self, size):
        data = b""
        while len(data) < size:
            part = self.connection.recv(size - len(data))
            if not part:
                raise SystemExit("the screen has ended")
            data += part
        return data

    def type(self, text):
        self.connection.sendall(b"".join(struct.pack(">BBxxI", 4, down, ord(key)) for key in text for down in (1, 0)))


class System:
    def __init__(self, options, work):
        self.options, self.work = options, work
        self.model = boards.BOARDS[options.board]
        card = work / "card.img"
        boot.card.copy_image(str(options.image), str(card), options.image.stat().st_size)
        with boot.card.BootPartition(card) as partition:
            program = boot.make_program(partition, screen=True, serial_init="/bin/sh", seed="1", model=self.model)
        (work / "system.elf").write_bytes(program)
        (work / "input").write_text(f"for m in {MODULES}; do modprobe $m; done; "
                                    f"python3 -c {shlex.quote('exec(' + repr(WORK) + ')')}; exec sleep 600\n")
        settings = (f"DEVICE_CPU_FREQ {boot.CPU_MHZ}\nDEBUG_FUNC_ENABLE_SKIP_CLOCK 1\nDEVICE_CONFIG_ARMV8A_JIT 1\n"
                    "DEVICE_CONFIG_CONSOLE_STDIN 0\nDEVICE_CONFIG_ARMV8A_AARCH32_EL0 1\n"
                    f"DEVICE_CONFIG_DEVICE_TREE {TEST / self.model.directory / 'board.dtb'}\nDEVICE_CONFIG_SDCARD_IMAGE card.img\n"
                    "DEVICE_CONFIG_PL011_RX_FILE input\nDEVICE_CONFIG_PL011_RX_PROMPT #%20\n")
        self.port = boot.free_port()
        (work / "device.txt").write_text(settings)
        (work / "device-screen.txt").write_text(settings + f"DEVICE_CONFIG_SCREEN_VNC_PORT {self.port}\n")

    def command(self, end, saves, console, restore=None, settings="device.txt"):
        command = [self.options.athrill, "--max-delay-usec", DELAY]
        if restore:
            command += ["--restore", restore]
        for at, path in saves:
            command += ["--save", f"{at}us:{path}"]
        command += ["--machine", "-c4", "-m", TEST / self.model.directory / "memory.txt", "-d", settings, "-t", end * boot.CPU_MHZ,
                    "--log", "log.txt", "--console-log", console, "system.elf"]
        return [str(word) for word in command]

    def run(self, *arguments):
        result = subprocess.run(self.command(*arguments), cwd=self.work, capture_output=True)
        if result.returncode:
            raise SystemExit(f"exit status {result.returncode}: {result.stderr.decode(errors='replace')[-2000:]}")
        return (self.work / arguments[2]).read_bytes()

    def text(self, console):
        path = self.work / console
        return path.read_bytes() if path.exists() else b""

    def with_keys(self, last, every):
        """Up to a snapshot that has most of the keys still before it. Its time and its path"""
        saves = [(at, self.work / f"typed-{at}") for at in range(self.options.ready * 1000, last, every)]
        with open(self.work / "typed-output", "wb") as output:
            process = subprocess.Popen(self.command(last, saves, "typed.txt", None, "device-screen.txt"), cwd=self.work,
                                       stdout=output, stderr=output)
            try:
                viewer = None
                while not READY.search(self.text("typed.txt")):
                    if process.poll() is not None:
                        raise SystemExit(f"the system was not ready: {self.text('typed.txt')[-1500:].decode(errors='replace')}\n"
                                         f"{self.text('typed-output')[-1000:].decode(errors='replace')}")
                    viewer = viewer or (Viewer(self.port) if self.text("typed.txt") else None)
                    time.sleep(0.02)
                there = {path for _, path in saves if (path / "snapshot.json").exists()}
                (viewer or Viewer(self.port)).type(KEYS)
                while True:
                    for at, path in saves:
                        if path not in there and (path / "snapshot.json").exists():
                            if KEY.search(self.text("typed.txt")):
                                return at, path
                            shutil.rmtree(path)
                            there.add(path)
                    if process.poll() is not None:
                        raise SystemExit("no key has arrived")
                    time.sleep(0.02)
            finally:
                process.kill()
                process.wait()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("athrill", "image"):
        parser.add_argument(name, type=lambda value: Path(value).resolve())
    parser.add_argument("--board", choices=boards.BOARDS, default="zero2w")
    parser.add_argument("--ready", type=int, default=12000, help="ms, before the system is ready for keys")
    parser.add_argument("--step", type=int, default=130700, help="us between two saves")
    parser.add_argument("--restores", type=int, default=10)
    parser.add_argument("--directory", type=Path, help="where the files are while it runs")
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(dir=options.directory) as directory:
        work = Path(directory).resolve()
        system = System(options, work)
        begin, first = system.with_keys(60_000_000, 200_000)
        print(f"keys are under way at {begin / 1e6} s", flush=True)
        times = [begin + (i + 1) * options.step for i in range(options.restores + 1)]
        saves = [(at, work / f"at-{at}") for at in times]
        whole = system.run(times[-1] + DELAY, saves, "whole.txt", first)
        failed, used = 0, 0
        for (at, source), (following, expected) in zip(saves, saves[1:]):
            output = work / "restored"
            rest = system.run(following + DELAY, [(following, output)], "rest.txt", source)
            difference = first_difference(expected, output)
            if not difference and rest not in whole:
                difference = "the console"
            failed += bool(difference)
            keys = len(KEY.findall(rest))
            used += bool(keys)
            print(f"{at / 1e6:.4f} s: {difference or 'the same'}, {keys} keys after it", flush=True)
            shutil.rmtree(output)
            shutil.rmtree(source)
        print(f"{system.model.title} with a screen: {options.restores} restores, {failed} differences, {used} with keys after it, "
              f"{len(KEY.findall(whole))} keys in all")
        if used < 3:
            raise SystemExit("too few snapshots had keys under way")
        raise SystemExit(1 if failed else 0)


if __name__ == "__main__":
    main()
