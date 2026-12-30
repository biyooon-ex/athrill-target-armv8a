#!/usr/bin/env python3
"""As snapshot.py, for what is on the 40-pin connector of the Raspberry Pi 5: saves two of them with Raspberry Pi OS
while they use it, and goes on from the snapshots. Everything has to be the same as without the interruption.

python3 test/raspberry_pi_os/snapshot_pins.py build/athrill3 pi/card.img --bus ../athrill-device/build/athrill_device_bus.so

The UARTs 0 (/dev/ttyAMA0) are connected: each sends 64 characters, and the next ones when it has those of the other.
The image is only read: each machine starts a copy with a script instead of systemd.
SPDX-License-Identifier: MIT
"""
import json

import snapshot
from bluetooth import INIT
from linux import fit
import boot

START = 19		# s of the guest: both begin then
CYCLE = 50		# us, of the bus
RP1 = "/pcie@1000120000/rp1@0/"
SCRIPT = """export PATH=/usr/sbin:/usr/bin:/sbin:/bin HOME=/root
mount -t proc p /proc; mount -t sysfs s /sys
stty -F /dev/ttyAMA0 115200 raw -echo
python3 /mnt/work.py; exec sleep 1000
"""
WORK = """import hashlib,os,threading,time
done=[0]
def serial():
    line=os.open('/dev/ttyAMA0',os.O_RDWR|os.O_NOCTTY)
    def block(machine):
        return hashlib.sha512(b'%d %d'%(machine,done[0])).digest()
    while True:
        assert os.write(line,block(NUMBER))==64
        data=b''
        while len(data)<64:
            data+=os.read(line,64-len(data))
        assert data==block(1-NUMBER),(done[0],data)
        done[0]+=1
time.sleep(max(0,BEGIN-time.monotonic()))
works=(serial,)
for work in works:
    threading.Thread(target=work,daemon=True).start()
while threading.active_count()==1+len(works):
    print('DONE',NUMBER,*done,flush=True)
    time.sleep(0.05)
print('STOPPED',flush=True)
"""


class Pins(snapshot.Machines):
    MODEL = boot.boards.PI5
    WORK = "64 characters each way"
    USED = {
        "pci1de4,1": lambda data: data[-(61 - 25) * 6 + 5],		# UART 0's vector, 25, waits for its IACK
        "arm,pl011": lambda data: any(data[45:49]),		# characters that the driver has not read
    }

    def write(self):
        if not self.options.bus:
            raise SystemExit("--bus is needed: the serial line is between the machines")
        for number, work in enumerate(self.works):
            self.write_machine(number, work)
        (self.directory / "buses.json").write_text(json.dumps(
            {"buses": [{"name": "line", "type": "serial", "cycle_us": CYCLE, "delay_us": CYCLE}]}))
        self.delay, self.bus = CYCLE, ["--device-bus", self.options.bus, "--bus-config", "buses.json"]

    def write_machine(self, number, work):
        work.mkdir()
        card = work / "card.img"
        boot.card.copy_image(str(self.options.image), str(card), self.options.image.stat().st_size)
        code = WORK.replace("NUMBER", str(number)).replace("BEGIN", str(START))
        with boot.card.BootPartition(card, writable=True) as partition:
            for name, data in {"bt.sh": SCRIPT, "work.py": code}.items():
                partition.add_file(name, data.encode())
        board = boot.Devicetree(boot.board_blob(False, self.MODEL))
        board.node(RP1 + "serial@c040030000").set_text("athrill,bus", "line")
        with boot.card.BootPartition(card) as partition:
            program = boot.make_program(partition, serial_init=INIT, seed=number + 1, board=board, model=self.MODEL)
        (work / "system.elf").write_bytes(fit(program, [("uart0", "on")], self.MODEL))
        (work / "board.dtb").write_bytes(board.to_bytes())
        (work / "device.txt").write_text(
            f"DEVICE_CPU_FREQ {boot.CPU_MHZ}\nDEBUG_FUNC_ENABLE_SKIP_CLOCK 1\nDEVICE_CONFIG_ARMV8A_JIT 1\n"
            f"DEVICE_CONFIG_CONSOLE_STDIN 0\nDEVICE_CONFIG_DEVICE_TREE {work / 'board.dtb'}\nDEVICE_CONFIG_SDCARD_IMAGE {card}\n")


if __name__ == "__main__":
    snapshot.main(__doc__, Pins, START)
