/*
 * The board's interrupt controller, whichever it has: a GIC (gic.h), or the
 * BCM2837's (bcm2837_interrupts.h). Without one no interrupt reaches a core.
 */
#ifndef ATHRILL_ARMV8A_INTERRUPT_CONTROLLER_H
#define ATHRILL_ARMV8A_INTERRUPT_CONTROLLER_H

#include "std_types.h"

/* A device's interrupt line: the GIC's number of the SPI, or bcm2837_interrupts.h's */
void armv8a_interrupt_set(uint32 id, std_bool asserted);
std_bool armv8a_interrupt_is_asserted(uint32 id);

/* The interrupt of a core's timer (A64TimerType) */
void armv8a_interrupt_set_timer(CoreIdType core_id, uint32 timer, std_bool asserted);

/* The machine is gone. */
void armv8a_interrupt_controller_destroy(void);

#endif
