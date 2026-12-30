#!/usr/bin/env python3
"""As snapshot.py, for what is on the 40-pin connector of the Raspberry Pi 5: saves two of them with Raspberry Pi OS
while they use it, and goes on from the snapshots. Everything has to be the same as without the interruption.

python3 test/raspberry_pi_os/snapshot_pins.py build/athrill3 pi/card.img --bus ../athrill-device/build/athrill_device_bus.so

The UARTs 0 (/dev/ttyAMA0) are connected: each sends 64 characters, and the next ones when it has those of the other.
Linux keeps the interrupts off for more than 300 us at times (it frees pages), and there is no flow control: at 921600
bit/s the FIFO of the receiver overflows then. At 115200 it takes 1.4 ms.
On the bus I2C 1 of each is a 24LC64: a page is written, awaited and read back.
On the bus SPI 0 of each is an MCP3204: its channels are read with 3 bytes, and within 1024, for which Linux uses the DMA.
The pin 18 of each has a PWM of 5 kHz, whose duty changes; the level of the pin is read again and again.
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
VECTORS = {8: "I2C 1", 19: "SPI 0", 25: "UART 0", 40: "DMA"}
VOLTAGES = 0x123, 0x456, 0x789, 0xABC		# as numbers of the converter
SCRIPT = """export PATH=/usr/sbin:/usr/bin:/sbin:/bin HOME=/root
mount -t proc p /proc; mount -t sysfs s /sys
modprobe -a i2c-designware-platform i2c-dev dw-axi-dmac-platform spi-dw-mmio spidev pwm-rp1 raspberrypi-gpiomem
stty -F /dev/ttyAMA0 115200 raw -echo
python3 /mnt/work.py; exec sleep 1000
"""
WORK = """import hashlib,mmap,os,spidev,threading,time
from smbus2 import SMBus,i2c_msg
done=[0,0,0,0,0]
line=os.open('/dev/ttyAMA0',os.O_RDWR|os.O_NOCTTY)		# before the other machine sends
def serial():
    def block(machine):
        return hashlib.sha512(b'%d %d'%(machine,done[0])).digest()
    while True:
        assert os.write(line,block(NUMBER))==64
        data=b''
        while len(data)<64:
            data+=os.read(line,64-len(data))
        assert data==block(1-NUMBER),(done[0],data)
        done[0]+=1
def i2c():
    bus=SMBus(1)
    while True:
        page=hashlib.sha256(b'%d %d'%(NUMBER,done[1])).digest()
        address=[done[1]%32,0x20]
        bus.i2c_rdwr(i2c_msg.write(0x50,address+list(page)))
        for wait in range(100):
            try:
                bus.i2c_rdwr(i2c_msg.write(0x50,address))
                break
            except OSError:
                time.sleep(0.001)
        data=i2c_msg.read(0x50,32)
        bus.i2c_rdwr(i2c_msg.write(0x50,address),data)
        assert bytes(data)==page,done[1]
        done[1]+=1
def spi():
    bus=spidev.SpiDev()
    bus.open(0,0)
    bus.max_speed_hz=10000000
    while True:
        n=done[2]
        before=0 if n%4 else n%1000		# the converter waits for the first 1
        data=bus.xfer2([0]*before+[6,(n//4%4)<<6,0]+[0]*(0 if n%4 else 1021-before))
        assert (data[before+1]&15)<<8|data[before+2]==VOLTAGES[n//4%4],(n,data[before:before+3])
        done[2]+=1
def pwm():
    chips='/sys/class/pwm/'
    chip=[chips+c for c in os.listdir(chips) if '98000' in os.path.realpath(chips+c)][0]
    def put(name,value):
        with open(chip+'/'+name,'w') as file:
            file.write(str(value))
    pins=mmap.mmap(os.open('/dev/gpiomem0',os.O_RDWR|os.O_SYNC),0x30000)
    put('export',2)
    put('pwm2/period',200000)
    put('pwm2/enable',1)
    while True:
        put('pwm2/duty_cycle',20000+done[3]*7000%160000)
        for i in range(50):
            done[4]+=int.from_bytes(pins[0x10008:0x1000c],'little')>>18&1		# the levels of the pins, by the RIO
        done[3]+=1
        time.sleep(0.002)
time.sleep(max(0,BEGIN-time.monotonic()))
works=(serial,i2c,spi,pwm)
for work in works:
    threading.Thread(target=work,daemon=True).start()
while threading.active_count()==1+len(works):
    print('DONE',NUMBER,*done,flush=True)
    time.sleep(0.05)
print('STOPPED',open('/proc/tty/driver/ttyAMA').read(),flush=True)		# oe: characters that came too fast
"""


class Pins(snapshot.Machines):
    MODEL = boot.boards.PI5._replace(added=(("pwm-2chan", ()),))
    WORK = "64 characters each way, pages of the EEPROM, readings of the converter, duties and high levels of the PWM"
    USED = {
        # the vectors that wait for their IACK
        "pci1de4,1": lambda data: ", ".join(name for vector, name in VECTORS.items() if data[(vector - 61) * 6 + 5]),
        "snps,designware-i2c": lambda data: data[-13],		# a transfer without its STOP yet
        "snps,dw-apb-ssi": lambda data: any(data[65:73]),		# frames that wait in the FIFOs
        "raspberrypi,rp1-pwm": lambda data: ("low", "high")[data[150]],		# the PWM 2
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
        code = WORK.replace("NUMBER", str(number)).replace("BEGIN", str(START)).replace("VOLTAGES", str(VOLTAGES))
        with boot.card.BootPartition(card, writable=True) as partition:
            for name, data in {"bt.sh": SCRIPT, "work.py": code}.items():
                partition.add_file(name, data.encode())
        board = boot.Devicetree(boot.board_blob(False, self.MODEL))
        board.node(RP1 + "serial@c040030000").set_text("athrill,bus", "line")
        chip = board.node(RP1 + "i2c@c040074000").make_child("eeprom@50")
        chip.set_text("compatible", "microchip,24lc64")
        chip.set_cells("reg", 0x50)
        chip = board.node(RP1 + "spi@c040050000").make_child("adc@0")
        chip.set_text("compatible", "microchip,mcp3204")
        for name, value in {"reg": 0, "spi-max-frequency": 10000000, "value-source": 0x100, "athrill,vref-microvolt": 4096000}.items():
            chip.set_cells(name, value)
        source = board.root.make_child("voltages")		# the mouse's sensors, with their lights off
        source.set_text("compatible", "athrill,raspimouse-light-sensors")
        source.set_cells("phandle", 0x100)
        pins = board.node(RP1 + "gpio@c0400d0000").phandle
        source.set_cells("led-gpios", *(cell for pin in (20, 21, 22, 23) for cell in (pins, pin, 0)))
        source.set_cells("athrill,ambient-microvolt", *(1000 * value for value in VOLTAGES))
        source.set_cells("athrill,reflection-microvolt", 0, 0, 0, 0)
        with boot.card.BootPartition(card) as partition:
            program = boot.make_program(partition, serial_init=INIT, seed=number + 1, board=board, model=self.MODEL)
        (work / "system.elf").write_bytes(fit(program, [("uart0", "on"), ("i2c_arm", "on"), ("spi", "on")], self.MODEL))
        (work / "board.dtb").write_bytes(board.to_bytes())
        (work / "device.txt").write_text(
            f"DEVICE_CPU_FREQ {boot.CPU_MHZ}\nDEBUG_FUNC_ENABLE_SKIP_CLOCK 1\nDEVICE_CONFIG_ARMV8A_JIT 1\n"
            f"DEVICE_CONFIG_CONSOLE_STDIN 0\nDEVICE_CONFIG_DEVICE_TREE {work / 'board.dtb'}\nDEVICE_CONFIG_SDCARD_IMAGE {card}\n")


if __name__ == "__main__":
    snapshot.main(__doc__, Pins, START)
