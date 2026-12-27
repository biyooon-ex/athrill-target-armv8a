# AArch32 EL0 under AArch64 EL1

## Instruction tests

From the target checkout, one command builds both ELFs and runs both QEMU
references in the existing `athrill-armv8a-toolchain` Docker image.

```sh
sh test/aarch32/build.sh
```

The script runs the following commands in
`/work/aarch32` for `aarch32.elf` from `probe.S` and `insn.elf` from
`insn.S`. It stops each emulator at the `end` line, checks the record count
and saves the instruction reference as `insn.expected`.

```sh
aarch64-linux-gnu-gcc -mcpu=cortex-a53 -ffreestanding -nostdlib -fno-pic -static \
  -Wl,--build-id=none -Wl,-x -T link.ld -o insn.elf insn.S
timeout 60 qemu-system-aarch64 -M virt,secure=off,virtualization=on -cpu cortex-a53 \
  -nic none -kernel insn.elf -display none -serial file:/tmp/insn.out -monitor none
```

Compare the instruction trace on Athrill with both execution settings.

```sh
test/run.sh ../target-build/athrill3 aarch32 insn
ATHRILL_TEST_JIT=0 test/run.sh ../target-build/athrill3 aarch32 insn
```

The 2,906 programs cover 427 A32, 82 narrow Thumb and 367 wide Thumb
instruction IDs. A32 instructions with a condition field run with AL, EQ
and NE, with Z set. BKPT uses AL. Fixed encodings keep their prescribed
condition bits. Arithmetic cases vary the operands, carry and overflow.
Register shifts include 0, 32, 33 and 255. Exclusive stores also run without
a reservation. The case number starts at zero and follows the `CASE` rows
in `insn_cases.inc`.

Eligible Thumb instructions run outside IT, in a passing EQ slot and in a
skipped NE slot. Instructions that restrict IT use and privileged encodings
run outside IT. The QEMU reference also keeps WFI and ISB outside IT.
On a trapped WFI, Athrill saves the current IT slot for retry. QEMU drops
that slot. QEMU stops after an ISB inside IT. Loads from a literal have no
write-back: with it they are unpredictable, and QEMU writes the PC.

Each row prints the case number, SPSR_EL1, ELR_EL1, ESR_EL1.EC, R0–R14,
six words at 0x40220038 through 0x4022004c and two words below the initial
user SP. Fields are eight hex digits. The host test executes the same
programs and checks the exception class for each.

## Regeneration

The target includes the generated sources and tests. To regenerate them,
set `ATHRILL_INSTRUCTIONS_JSON` to the AARCHMRS `Instructions.json` used
by the A64 decoder. The generator reads the A32 and T32 trees and uses
`tools/aarchmrs.py` from athrill-arm-common. Its default checkout is
`../arm-common`. Use `--common` to select another checkout.

```sh
python3 -B tools/generate_aarch32.py "$ATHRILL_INSTRUCTIONS_JSON"
python3 -B tools/generate_aarch32.py --check "$ATHRILL_INSTRUCTIONS_JSON"
```

The generator checks the source hash and embeds the Arm notice. The decoder
ignores should-be bits. Test instructions use the specified bit values.
`build.sh` runs the freshness check when the environment variable is set.
To include it in CTest, set the CMake option
`-DATHRILL_INSTRUCTIONS_JSON="$ATHRILL_INSTRUCTIONS_JSON"` at configure time.

## Transition probe

The probe starts at EL2 on QEMU's `virt` board. The A64 assembler emits the
user instructions as words and halfwords. The program writes the exception
records to PL011 and loops after `end`. The expected trace was derived by
hand.

`build.sh` builds it and compares QEMU's trace with the expected one.

One value differs from QEMU's trace. The ESR of the Thumb BKPT is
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
