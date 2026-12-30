# PSCI firmware

A board with an enabled `arm,psci-1.0` or `arm,psci-0.2` node and
`method = "smc"` starts core 0 alone. The firmware answers SMC at EL2
and EL1. At EL1, HCR_EL2.TSC takes precedence and traps SMC to EL2.
At EL0 SMC is undefined. Without the node all cores start and SMC is
undefined unless EL2 traps it.

The interface follows Arm DEN0022 and DEN0028. W0 selects the function.
X1–X3 hold the arguments. The 32-bit forms use their low 32 bits.
The signed result goes in X0. Other registers of the caller keep their values.

| Function | Number | Result |
|---|---|---|
| PSCI_VERSION | 0x84000000 | 0x10001 |
| CPU_SUSPEND | 0x84000001, 0xC4000001 | Standby with state zero waits as WFI. A pending interrupt ends the wait. |
| CPU_OFF | 0x84000002 | Switches off the caller and never returns. |
| CPU_ON | 0x84000003, 0xC4000003 | Starts the target at the given entry with the context in X0. |
| AFFINITY_INFO | 0x84000004, 0xC4000004 | Level zero reports ON (0), OFF (1) or STARTING (2). |
| MIGRATE_INFO_TYPE | 0x84000006 | 2 |
| SYSTEM_OFF | 0x84000008 | Ends the process with status 0. |
| SYSTEM_RESET | 0x84000009 | Ends the process with status 3 for a restart. |
| PSCI_FEATURES | 0x8400000A | Zero for the PSCI calls here and SMCCC_VERSION. |
| SMCCC_VERSION | 0x80000000 | 0x10001 |
| SMCCC_ARCH_FEATURES | 0x80000001 | Zero for the two SMCCC calls here. |

Other functions and unsupported features return −1. An unknown affinity,
a nonzero affinity level or a nonzero suspend state returns −2. CPU_ON
returns −9 for an unaligned entry, −4 for a core already on and −5 for
one starting. In a process with several machines, SYSTEM_OFF and SYSTEM_RESET
switch off all cores of the calling machine.

An off core halts and ignores wake-ups from interrupts. Its first batch
at boot halts before executing anything so the scheduler records the
sleep. CPU_ON matches the MPIDR_EL1 affinity fields, resets the registers
to EL2h with DAIF masked, clears the event and exclusive monitor, and
flushes the TLB. The instruction count and code caches survive. The first
batch after CPU_ON makes the core ON and checks its interrupt lines again.

There is no EL3 execution, secure payload, powerdown, cluster power
control or migration. The firmware handles only the calls above.

The optional `firmware/arm,psci` part, version 1, stores one unsigned
32-bit power value per core in core order. Only 0, 1 and 2 are valid.
The CPU part stores the halt flag and registers. The board supplies the
firmware choice and the interrupt controller supplies the lines. After
loading, the core derives its interrupt flag from the lines, HCR_EL2 and
power state.
