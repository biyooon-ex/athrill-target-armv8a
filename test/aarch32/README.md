# AArch32 EL0 under AArch64 EL1

The probe starts at EL2 on QEMU's `virt` board. The A64 assembler emits the
user instructions as words and halfwords. The program writes the exception
records to PL011 and loops after `end`. The expected trace was derived by
hand. The Docker run writes the reference to a separate file for comparison.

From the target checkout, with the `athrill-armv8a-toolchain` image used by
`test/interrupt` already available, run

```sh
docker run --rm -v "$PWD/test:/work" -w /work/aarch32 athrill-armv8a-toolchain sh -c '
  set -e
  aarch64-linux-gnu-gcc -mcpu=cortex-a53 -ffreestanding -nostdlib -fno-pic -static \
    -Wl,--build-id=none -Wl,-x -T link.ld -o aarch32.elf probe.S
  timeout 60 qemu-system-aarch64 -M virt,secure=off,virtualization=on -cpu cortex-a53 \
    -nic none -kernel aarch32.elf -display none -serial file:/tmp/qemu.out -monitor none &
  qemu=$!
  while kill -0 "$qemu" 2>/dev/null && ! tail -c 8 /tmp/qemu.out 2>/dev/null | grep -q "^end"; do sleep 0.2; done
  kill "$qemu" 2>/dev/null || true
  wait "$qemu" 2>/dev/null || true
  tr -d "\r" < /tmp/qemu.out > aarch32.qemu
  grep -qx end aarch32.qemu
  diff -u aarch32.expected aarch32.qemu'
```

One value differs from QEMU's (checked with the image's QEMU): the ESR of the Thumb BKPT is
`e0000012` here and `e2000012` there. Bit 25, IL, has its standard meaning for a breakpoint
instruction, 0 for one of 16 bits (Arm Architecture Reference Manual, ESR_EL1).

The target uses the interrupt test's `board.dtb` and the opt-in
`DEVICE_CONFIG_ARMV8A_AARCH32_EL0 1` in `device.txt`. From the same directory
run both engines and the host tests.

```sh
test/run.sh ../target-build/athrill3 aarch32
ATHRILL_TEST_JIT=0 test/run.sh ../target-build/athrill3 aarch32
ctest --test-dir ../target-build -R aarch32-exceptions --output-on-failure
```

Each record prints the vector address, SPSR_EL1, ELR_EL1, ESR_EL1, R0, R1,
R2, R5, R13, R14, the handler's SP and SP_EL0. The last record also prints
FAR_EL1. All fields are eight hexadecimal digits.

The first ADD fails NE. The other three adds take R0 from 10 to 29. BLX
writes 0x40201018 to LR, and BX returns there in ARM state. The two SVCs
return after their instructions. UDF, BKPT and the alignment fault return
to the faulting instruction. The failed LDREQ before the second SVC
consumes its IT slot. The faulting LDREQ retains the slot in SPSR_EL1.

| Exception | User instructions | Athrill clock at entry |
|---|---:|---:|
| ARM SVC | 13 | 42 |
| Thumb SVC | 3 | 911 |
| UDF | 1 | 1777 |
| BKPT | 1 | 2642 |
| Data abort | 1 | 3508 |

The clock column counts instructions from `_start` through the instruction
taking the exception. The first entry takes 16 EL2 instructions, 13 EL1
instructions and 13 user instructions. Between entries there are two vector
instructions, 70 instructions per printed field plus one per hex letter,
11 handler instructions and three instructions in `enter`. These are
predictions for the simulator's clock. The host test checks clock and
instruction counts directly. The UART trace uses no wall-clock readings.
