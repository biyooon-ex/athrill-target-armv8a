/*
 * The system registers and the system instructions.
 */
#ifndef ATHRILL_ARMV8A_SYSTEM_H
#define ATHRILL_ARMV8A_SYSTEM_H

#include "target_cpu.h"

/*
 * The state after reset. The core starts at EL2, as the Raspberry Pi 4's
 * firmware hands it to the kernel.
 */
void armv8a_system_reset(TargetCoreType *core);
void armv8a_reset_registers(TargetCoreType *core);

/* What the board says, after the reset: another processor than the Cortex-A72, another frequency of the counter */
void armv8a_system_set_processor(TargetCoreType *core, Armv8aProcessor processor);
void armv8a_system_set_counter_frequency(TargetCoreType *core, uint32 hz);

/* The interrupt lines or HCR_EL2 changed: whether the core has to look for an interrupt. */
void armv8a_interrupts_changed(TargetCoreType *core);

/* The registers came from a snapshot: what follows from them */
void armv8a_system_loaded(TargetCoreType *core);

/* cpu_config.c: frees what the cores of a machine have. */
void armv8a_cpu_destroy(void);

#endif
