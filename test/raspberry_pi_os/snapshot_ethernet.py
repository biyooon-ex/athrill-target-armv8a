#!/usr/bin/env python3
"""As snapshot.py, for the Ethernet of the Raspberry Pi 5: saves two of them with Raspberry Pi OS while they ping each
other and send data through ssh, and goes on from the snapshots. Everything has to be the same as without the interruption.

python3 test/raspberry_pi_os/snapshot_ethernet.py build/athrill3 pi/card.img --bus ../athrill-device/build/athrill_device_bus.so

Both are on an Ethernet bus of Athrill, so a snapshot has both ends of each connection and the frames between them.
The image is only read: each machine starts a copy with a script instead of systemd.
SPDX-License-Identifier: MIT
"""
import json
import subprocess

import snapshot
from bluetooth import INIT
import boot

START = 19		# s of the guest: the data goes in both directions by then
CYCLE = 50		# us, of the bus
CARD = "/pcie@1000120000/rp1@0/ethernet@c040100000"
SCRIPT = """export PATH=/usr/sbin:/usr/bin:/sbin:/bin HOME=/root
mount -t proc p /proc; mount -t sysfs s /sys; mount -t tmpfs r /run; mount -t tmpfs t /tmp
mkdir -p /dev/pts /run/sshd; mount -t devpts p /dev/pts
cp /mnt/key /mnt/key.pub /tmp; chmod 600 /tmp/key*
ip link set lo up; ip link set eth0 up; ip addr add 192.168.77.OWN/24 dev eth0
/usr/sbin/sshd -f /dev/null -h /tmp/key -o AuthorizedKeysFile=/tmp/key.pub -o StrictModes=no -o UsePAM=no
until ping -c 1 -W 1 192.168.77.OTHER > /dev/null; do :; done
python3 /mnt/work.py; exec sleep 1000
"""
WORK = """import hashlib,subprocess,threading,time
other='192.168.77.OTHER'
done=[0,0]
def ping():
    p=subprocess.Popen(['ping','-i','0.01','-s','1400',other],stdout=subprocess.PIPE)
    for line in p.stdout:
        done[0]+=b'1408 bytes from' in line
def ssh():
    options=[x for o in ('StrictHostKeyChecking=no','UserKnownHostsFile=/dev/null','LogLevel=ERROR') for x in ('-o',o)]
    while True:
        p=subprocess.Popen(['ssh','-i','/tmp/key',*options,'root@'+other,'cat'],stdin=subprocess.PIPE,stdout=subprocess.PIPE)
        data=b''.join(hashlib.sha256(b'%d'%i).digest() for i in range(512))
        try:
            while True:
                p.stdin.write(data)
                p.stdin.flush()
                assert p.stdout.read(len(data))==data
                done[1]+=1
        except BrokenPipeError:
            time.sleep(0.5)		# the other one has no server yet
for work in (ping,ssh):
    threading.Thread(target=work,daemon=True).start()
while threading.active_count()==3:
    print('DONE',NUMBER,*done,flush=True)
    time.sleep(0.05)
print('STOPPED',flush=True)
"""


class Ethernet(snapshot.Machines):
    MODEL = boot.boards.PI5
    WORK = "answers to pings, 16 KiB through ssh and back"
    USED = {
        "pci1de4,1": lambda data: data[-(61 - 6) * 6 + 5],		# the Ethernet's vector, 6, waits for its IACK
        "cdns,gem": lambda data: any(data[21:25]),		# an interrupt that the driver has not cleared
    }

    def write(self):
        if not self.options.bus:
            raise SystemExit("--bus is needed: the Ethernet is between the machines")
        subprocess.run(["ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-C", "test", "-f", str(self.directory / "key")], check=True)
        for number, work in enumerate(self.works):
            self.write_machine(number, work)
        (self.directory / "buses.json").write_text(json.dumps(
            {"buses": [{"name": "line", "type": "ethernet", "speed_mbps": 1000, "cycle_us": CYCLE, "delay_us": CYCLE}]}))
        self.delay, self.bus = CYCLE, ["--device-bus", self.options.bus, "--bus-config", "buses.json"]

    def write_machine(self, number, work):
        def own(text):
            return text.replace("NUMBER", str(number)).replace("OWN", str(1 + number)).replace("OTHER", str(2 - number)).encode()

        work.mkdir()
        card = work / "card.img"
        boot.card.copy_image(str(self.options.image), str(card), self.options.image.stat().st_size)
        files = {"bt.sh": own(SCRIPT), "work.py": own(WORK), **{name: (self.directory / name).read_bytes() for name in ("key", "key.pub")}}
        with boot.card.BootPartition(card, writable=True) as partition:
            for name, data in files.items():
                partition.add_file(name, data)
        board = boot.Devicetree(boot.board_blob(False, self.MODEL))
        board.node(CARD).set_text("athrill,bus", "line")
        with boot.card.BootPartition(card) as partition:
            program = boot.make_program(partition, serial_init=INIT, seed=number + 1, board=board, model=self.MODEL)
        (work / "system.elf").write_bytes(program)
        (work / "board.dtb").write_bytes(board.to_bytes())
        (work / "device.txt").write_text(
            f"DEVICE_CPU_FREQ {boot.CPU_MHZ}\nDEBUG_FUNC_ENABLE_SKIP_CLOCK 1\nDEVICE_CONFIG_ARMV8A_JIT 1\n"
            f"DEVICE_CONFIG_CONSOLE_STDIN 0\nDEVICE_CONFIG_DEVICE_TREE {work / 'board.dtb'}\nDEVICE_CONFIG_SDCARD_IMAGE {card}\n")


if __name__ == "__main__":
    snapshot.main(__doc__, Ethernet, START)
