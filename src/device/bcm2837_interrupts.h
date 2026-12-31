/*
 * The two interrupt controllers of the BCM2837 (Raspberry Pi 3 and Zero 2 W),
 * which has no GIC: the one of the cores ("brcm,bcm2836-l1-intc", QA7: the
 * timers, and mailboxes for the interrupts between cores), and behind it the
 * one of the devices ("brcm,bcm2836-armctrl-ic": three banks).
 */
#ifndef ATHRILL_ARMV8A_BCM2837_INTERRUPTS_H
#define ATHRILL_ARMV8A_BCM2837_INTERRUPTS_H

#include "athrill_state.h"
#include "std_types.h"
#include "device_state.h"

#define BCM2837_BANKS 3U
#define BCM2837_BANK_LINES 32U		/* a device's line: bank * 32 + number */
#define BCM2837_BANK0_LINES 8U
#define BCM2837_LINES (BCM2837_BANKS * BCM2837_BANK_LINES)

/* Puts both on the bus, reset. An error when there is no memory for them. */
Std_ReturnType armv8a_bcm2837_attach(uint64 local, uint64 devices);
void armv8a_bcm2837_destroy(void);

void armv8a_bcm2837_set_interrupt(uint32 id, std_bool asserted);
std_bool armv8a_bcm2837_is_asserted(uint32 id);
void armv8a_bcm2837_set_timer(CoreIdType core_id, uint32 timer, std_bool asserted);

/* A part of a snapshot */
void armv8a_bcm2837_state(const AthrillStateParts *parts);

#endif
