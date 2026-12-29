# AArch32 EL0 under AArch64 EL1

## Instruction tests

From the target checkout, one command builds all six ELFs and runs the QEMU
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

## System registers, interrupts and tasks

`build.sh` also generates the system cases with `system_cases.py`, builds
`system.elf` and `tasks32.elf`, and records `system.expected` and
`tasks32.expected` from QEMU. Run the comparisons from the target checkout.

```sh
ctest --test-dir ../a3-build -R 'aarch32-(system|tasks32)' -j3 --output-on-failure
test/run.sh ../a3-build/athrill3 aarch32 system
ATHRILL_TEST_JIT=0 test/run.sh ../a3-build/athrill3 aarch32 system
test/run.sh ../a3-build/athrill3 aarch32 tasks32
ATHRILL_TEST_JIT=0 test/run.sh ../a3-build/athrill3 aarch32 tasks32
```

The system probe runs 1,434 cases. EL2 configures the traps and EL1
enters user mode. Each record gives the vector address, case number,
SPSR, ELR, full ESR, R0–R14, two data words and both halves of TPIDR_EL0,
low word first. A successful instruction reaches SVC. ARM cases use AL,
EQ and NE with Z set. Thumb cases use an unconditional instruction or
one IT slot. The unconditional coprocessor encodings have no EL0
accessors in this profile.

The timer checks compare CNTFRQ with the A64 reading, bracket each count
with A64 reads, and require a positive advance of less than 0x100000
counts. TVAL uses the same bound. CVAL and PMCCNTR use equality with
their A64 views. The probe prints the comparison results in place of
the time values. A permitted WFI uses the virtual timer to wake up.
The first WFE consumes the event from ERET.

A trapped instruction has passed its condition. The architecture lets the
syndrome then have the condition itself or "always" (CV=1, COND=14). Both
instruction sets report "always" here, as QEMU does.

QEMU does not have all of this, so that the following is compared with the
architecture in the host test (`unit.c`) instead:

- SCTLR_EL1.CP15BEN off: QEMU executes the old barriers.
- PMCCNTR with MRRC and MCRR, MDCR_EL2.TPMCR, and TPM for the event counters.
- In CP14 the DTR registers with their LDC and STC, DBGDSCRint, JIDR and the
  trap by MDSCR_EL1.TDCC.
- WFE that has to wait: QEMU does not trap it. A WFI that traps in an IT
  block is left out, too, as in the instruction tests.

Identification registers and what the counters implement depend on the
processor and are not printed. QEMU keeps the IT bits after some register
reads in a block of one instruction. `build.sh` clears them in the record of
the SVC that follows, which is outside the block.

In 396 cases EL1 sends itself SGI 1 through the GIC before ERET. Each
case prints the IRQ record and the final SVC record. It covers ARM and
Thumb, both byte orders, both Z values, and every slot of every EQ/NE
pattern from one to four IT instructions. Each remaining slot adds a
distinct bit to R0 if its predicate passes. The host test also injects
an IRQ at each of 26 instruction boundaries in a mixed-state program
with multiple transfers and retrying exclusive stores.

The task guest uses two TTBR0 tables with distinct ASIDs. Both tasks
use code at 0x10000 and data at 0x20000. The kernel switches on virtual
timer IRQ 27. Each task checks R0–R14, NZCV, Q, GE, both thread IDs and
the results of four conditional additions. It increments its own work
counter and updates TPIDRURW on each pass. The kernel requires work from
both tasks and 1,200 switches. A failed check prints `errors 1` and
`end`. Success prints `at least 1200 switches`, `errors 0` and `end`.

The kernel also saves and restores Q0–Q15, FPCR and FPSR. Each task
compares D0–D31 and FPSCR with its own data, then changes D16 and the
Z bit in FPSCR. This makes the next check sensitive to a missed save
even when the kernel restores the original context.

## Scalar floating point

The Docker build runs `vfp_cases.py` to make the operand pools, assembles
`vfp.S` with the generated `vfp_cases.inc` and records `vfp.expected`.
From the target checkout, compare both engines after the Docker run.

```sh
ctest --test-dir ../a4-build -R '^aarch32-vfp' -j3 --output-on-failure
test/run.sh ../a4-build/athrill3 aarch32 vfp
ATHRILL_TEST_JIT=0 test/run.sh ../a4-build/athrill3 aarch32 vfp
```

The case number is the zero-based index of the CPSR rows in
`vfp_cases.inc`. The comment above each row names the instruction.
The fields are CPSR, pool number, access policy and alias flag. Pool
zero runs one instruction with a fixed register and memory pattern.
The other pools hold single, double, integer and packed half inputs
in that order. Each triple supplies the old destination, first source
and second source. The guest initializes D28, D24, D20 and S25, S17,
S9 from the triple and clears FPSR before each operation.

Each arithmetic record gives the case number, mode and a 64-bit hash
in two words, high word first. The mode is FPCR[26:22], covering all
32 combinations of AHP, DN, FZ and rounding. The hash starts at zero.
For each triple, rotate it right by 13, XOR in D28, S25 shifted left
17 and FPSR shifted left 31, then multiply by 0x9e37 modulo 2^64.

The fixed-pattern records give the case, exception level, SPSR, ELR
and full ESR. With access enabled they also give R0, R1, R2, SP,
FPCR, FPSR, all 64 words of Q0–Q15 and 16 data words. The alias
checks print 64 data words. Registers and memory start at the low
word. Access policies 1 and 2 disable EL0 FP at EL1 and EL2.

To inspect every result for one case, set `TRACE` to its decimal case
number when assembling. This example uses A32 VADD.F32. It writes a
separate image in the container. The additional rows give the case,
mode, number of triples remaining including this one, three input
values, D28, S25 and FPSR. Each 64-bit value is high word first.

```sh
docker run --pull never --rm -v "$PWD/test:/work" -w /work/aarch32 athrill-armv8a-toolchain sh -eu -c '
  python3 -B vfp_cases.py > /tmp/vfp_pools.inc
  aarch64-linux-gnu-gcc -mcpu=cortex-a53 -ffreestanding -nostdlib -fno-pic -static \
    -I/tmp -DTRACE=465 -Wl,--build-id=none -Wl,-x -T link.ld -o /tmp/vfp.elf vfp.S
  timeout 300 qemu-system-aarch64 -M virt,secure=off,virtualization=on -cpu cortex-a53 \
    -nic none -kernel /tmp/vfp.elf -display none -serial file:/tmp/vfp.out -monitor none &
  pid=$!
  while kill -0 "$pid" 2>/dev/null && ! tail -c 8 /tmp/vfp.out 2>/dev/null | grep -q "^end"; do sleep 0.05; done
  kill "$pid" 2>/dev/null || true
  wait "$pid" 2>/dev/null || true
  grep "^ 000001d1 " /tmp/vfp.out
'
```

The host checks the A53 RES0 fields LEN and STRIDE, big-endian
transfers, alignment, split pages, retry after a list fault and
interrupts between FP instructions. The guest uses zero for LEN and
STRIDE.

## Advanced SIMD

The same build makes `neon.elf` from `neon.S`, the VFP exception frame,
`neon_cases.inc` and the pools from `neon_cases.py`. It saves the QEMU
trace as `neon.expected`. From the target checkout run

```sh
ctest --test-dir ../a5-build -R '^aarch32-neon' -j2 --output-on-failure
```

Each CPSR row in `neon_cases.inc` starts a case, numbered from zero.
The four fields give CPSR, pool, access policy and destination D number.
The 408 IDs per state include the core transfers. Thumb also runs in
passing and failing IT slots. Access policies 1 and 2 trap at EL1 and EL2.

For each nonzero pool the guest sets FPCR to 0x00800000, clears FPSR
and loads Q14, Q1 and Q12 with the old destination and two sources.
Q3 and Q7 also receive Q12 for scalar operands. The row gives the
case, mode zero and the VFP hash over both halves of Q14 and FPSR.
Pool zero uses the fixed patterns. After the case, level, SPSR, ELR
and ESR, successful records give R0–R2, FPSR and Q12, Q14, Q9.
Structure transfers give Q10–Q13 and eight memory words instead.
Register and memory words start at the low end.

For a single case, use the VFP trace command above with `neon` in
place of `vfp` and the desired decimal `TRACE`. Change the grep pattern
to the case number in eight hex digits. Each sample prints the remaining
count, the two halves of each input and Q14, then FPSR. Each half is
printed high word first.

## Regeneration

The target includes the generated sources and tests. To regenerate them,
set `ATHRILL_INSTRUCTIONS_JSON` to the AARCHMRS `Instructions.json` used
by the A64 decoder. The target wrapper calls the generator and Cortex-A53
rules in `athrill-arm-common/tools`. The wrapper looks for `../arm-common`
and then `../athrill-arm-common`. Use `--common` to select another checkout.

```sh
python3 -B tools/generate_aarch32.py --common ../athrill-arm-common "$ATHRILL_INSTRUCTIONS_JSON"
python3 -B tools/generate_aarch32.py --common ../athrill-arm-common --check "$ATHRILL_INSTRUCTIONS_JSON"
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
