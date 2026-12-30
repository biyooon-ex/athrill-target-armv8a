/*
 * Registers from Broadcom's "BCM2835 ARM Peripherals", chapter 7, and "BCM2836
 * ARM-local peripherals" (QA7, revision 3.4). Not there: the FIQs, the local
 * timer and the interrupts of the performance counters, whose registers keep
 * what is written and do nothing.
 */
#include "bcm2837_interrupts.h"
#include "arm_common/a64_pseudo_interrupt.h"
#include "arm_common/a64_pseudo_timer.h"
#include "armv8a_system.h"
#include "cpu.h"
#include "mmio_region.h"
#include <stdlib.h>
#include <string.h>

#define CORES 4U
#define BANKS BCM2837_BANKS
#define BANK0_LINES 0xFFU

/* The controller of the cores: offsets; one register for each core, or four mailboxes for each */
#define LOCAL_SIZE 0x100U
#define GPU_ROUTING 0x0CU		/* bits 1:0: the core that gets the devices' interrupts */
#define TIMER_CONTROL 0x40U
#define MAILBOX_CONTROL 0x50U
#define IRQ_SOURCE 0x60U
#define FIQ_SOURCE 0x70U
#define MAILBOX_SET 0x80U
#define MAILBOX_CLEAR 0xC0U
#define ENABLED_IRQS 0xFU		/* of the two controls; the FIQs' are above */
#define SOURCE_MAILBOX 4U
#define SOURCE_DEVICES 8U

/* The controller of the devices */
#define DEVICES_SIZE 0x200U
#define FIQ_CONTROL 0x0CU

struct Armv8aBcm2837Tag {
	uint32 local[LOCAL_SIZE / 4U];
	uint32 timers[CORES];		/* the lines, by their bit in IRQ_SOURCE */
	uint32 mailboxes[CORES][4];
	uint32 lines[BANKS];
	uint32 enabled[BANKS];
	uint32 fiq_control;
};

/* Lines of the banks 1 and 2 that the basic pending register has as its bits 10 to 20 */
static const uint8 shortcuts[] = {
	32U + 7U, 32U + 9U, 32U + 10U, 32U + 18U, 32U + 19U,
	64U + 21U, 64U + 22U, 64U + 23U, 64U + 24U, 64U + 25U, 64U + 30U
};
static const uint32 shortcuts_of_bank[BANKS] = { 0U, 0x000C0680U, 0x43E00000U };

static inline struct Armv8aBcm2837Tag *this_controller(void)
{
	return virtual_cpu.target_state.device.bcm2837;
}

static uint32 pending(const struct Armv8aBcm2837Tag *c, uint32 bank)
{
	return c->lines[bank] & c->enabled[bank];
}

/* Bits 8 and 9 tell of the banks 1 and 2, without the lines that have a bit here. */
static uint32 basic_pending(const struct Armv8aBcm2837Tag *c)
{
	uint32 value = pending(c, 0U);
	uint32 i;

	for (i = 1U; i < BANKS; i++) {
		value |= ((pending(c, i) & ~shortcuts_of_bank[i]) != 0U) ? (1U << (7U + i)) : 0U;
	}
	for (i = 0U; i < sizeof(shortcuts); i++) {
		value |= ((pending(c, shortcuts[i] / 32U) >> (shortcuts[i] % 32U)) & 1U) << (10U + i);
	}
	return value;
}

static uint32 irq_source(const struct Armv8aBcm2837Tag *c, uint32 core)
{
	uint32 value = c->timers[core] & c->local[(TIMER_CONTROL / 4U) + core] & ENABLED_IRQS;
	uint32 mailboxes = c->local[(MAILBOX_CONTROL / 4U) + core] & ENABLED_IRQS;
	uint32 i;

	for (i = 0U; i < 4U; i++) {
		if ((((mailboxes >> i) & 1U) != 0U) && (c->mailboxes[core][i] != 0U)) {
			value |= 1U << (SOURCE_MAILBOX + i);
		}
	}
	if (((c->local[GPU_ROUTING / 4U] & 3U) == core) && ((pending(c, 0U) | pending(c, 1U) | pending(c, 2U)) != 0U)) {
		value |= 1U << SOURCE_DEVICES;
	}
	return value;
}

/* The IRQ line of each core follows every change. */
static void update_cores(const struct Armv8aBcm2837Tag *c)
{
	CpuType *cpu = &virtual_cpu;
	uint32 i;

	for (i = 0U; (i < cpu->core_id_num) && (i < CORES); i++) {
		TargetCoreType *core = &cpu->cores[i].core;

		core->interrupt_lines = (irq_source(c, i) != 0U) ? A64_INTERRUPT_IRQ : 0U;
		armv8a_interrupts_changed(core);
	}
}

static Std_ReturnType local_read(void *instance, CoreIdType core_id, uint64 offset, uint32 size, uint32 *value)
{
	const struct Armv8aBcm2837Tag *c = instance;
	uint32 core = ((uint32)offset / 4U) % CORES;

	(void)core_id;
	if ((size != 4U) || ((offset & 3U) != 0U)) {
		return STD_E_SEGV;
	}
	if ((offset >= IRQ_SOURCE) && (offset < FIQ_SOURCE)) {
		*value = irq_source(c, core);
	} else if ((offset >= FIQ_SOURCE) && (offset < MAILBOX_CLEAR)) {
		*value = 0U;		/* MAILBOX_SET is write-only */
	} else if (offset >= MAILBOX_CLEAR) {
		*value = c->mailboxes[(offset - MAILBOX_CLEAR) / 16U][core];
	} else {
		*value = c->local[offset / 4U];
	}
	return STD_E_OK;
}

static Std_ReturnType local_write(void *instance, CoreIdType core_id, uint64 offset, uint32 size, uint32 value)
{
	struct Armv8aBcm2837Tag *c = instance;
	uint32 mailbox = ((uint32)offset / 4U) % 4U;

	(void)core_id;
	if ((size != 4U) || ((offset & 3U) != 0U)) {
		return STD_E_SEGV;
	}
	if (offset >= MAILBOX_CLEAR) {
		c->mailboxes[(offset - MAILBOX_CLEAR) / 16U][mailbox] &= ~value;
	} else if (offset >= MAILBOX_SET) {
		c->mailboxes[(offset - MAILBOX_SET) / 16U][mailbox] |= value;
	} else if (offset < IRQ_SOURCE) {
		c->local[offset / 4U] = value;
	}
	update_cores(c);
	return STD_E_OK;
}

/* Offsets of the registers of the banks 0, 1 and 2 */
static const uint32 enable_offsets[BANKS] = { 0x18U, 0x10U, 0x14U };
static const uint32 disable_offsets[BANKS] = { 0x24U, 0x1CU, 0x20U };

static Std_ReturnType devices_read(void *instance, CoreIdType core_id, uint64 offset, uint32 size, uint32 *value)
{
	const struct Armv8aBcm2837Tag *c = instance;
	uint32 i;

	(void)core_id;
	if (size != 4U) {
		return STD_E_SEGV;
	}
	*value = 0U;
	switch (offset) {
	case 0x00U:
		*value = basic_pending(c);
		break;
	case 0x04U:
	case 0x08U:
		*value = pending(c, (uint32)offset / 4U);
		break;
	case FIQ_CONTROL:
		*value = c->fiq_control;
		break;
	default:
		for (i = 0U; i < BANKS; i++) {
			if ((offset == enable_offsets[i]) || (offset == disable_offsets[i])) {
				*value = c->enabled[i];
			}
		}
		break;
	}
	return STD_E_OK;
}

static Std_ReturnType devices_write(void *instance, CoreIdType core_id, uint64 offset, uint32 size, uint32 value)
{
	struct Armv8aBcm2837Tag *c = instance;
	uint32 i;

	(void)core_id;
	if (size != 4U) {
		return STD_E_SEGV;
	}
	if (offset == FIQ_CONTROL) {
		c->fiq_control = value & 0xFFU;
	}
	for (i = 0U; i < BANKS; i++) {
		if (offset == enable_offsets[i]) {
			c->enabled[i] |= (i == 0U) ? (value & BANK0_LINES) : value;
		} else if (offset == disable_offsets[i]) {
			c->enabled[i] &= ~value;
		}
	}
	update_cores(c);
	return STD_E_OK;
}

static const Armv8aMmioOps local_ops = { local_read, local_write };
static const Armv8aMmioOps devices_ops = { devices_read, devices_write };

void armv8a_bcm2837_set_interrupt(uint32 id, std_bool asserted)
{
	struct Armv8aBcm2837Tag *c = this_controller();
	uint32 bit = 1U << (id % BCM2837_BANK_LINES);
	uint32 *lines = &c->lines[id / BCM2837_BANK_LINES];

	if (((*lines & bit) != 0U) != asserted) {
		*lines ^= bit;
		update_cores(c);
	}
}

std_bool armv8a_bcm2837_is_asserted(uint32 id)
{
	return (this_controller()->lines[id / BCM2837_BANK_LINES] >> (id % BCM2837_BANK_LINES)) & 1U;
}

void armv8a_bcm2837_set_timer(CoreIdType core_id, uint32 timer, std_bool asserted)
{
	/* The bits of A64TimerType's: CNTPNSIRQ, CNTVIRQ, CNTHPIRQ; bit 0 is the Secure one's */
	static const uint32 bits[ARMV8A_TIMER_NUM] = { 1U << 1U, 1U << 3U, 1U << 2U };
	struct Armv8aBcm2837Tag *c = this_controller();

	if (core_id < CORES) {
		c->timers[core_id] = asserted ? (c->timers[core_id] | bits[timer]) : (c->timers[core_id] & ~bits[timer]);
		update_cores(c);
	}
}

Std_ReturnType armv8a_bcm2837_attach(uint64 local, uint64 devices)
{
	Armv8aDeviceState *device = &virtual_cpu.target_state.device;

	if (device->bcm2837 == NULL) {
		device->bcm2837 = malloc(sizeof(*device->bcm2837));
		if ((device->bcm2837 == NULL)
			|| (armv8a_mmio_register(local, LOCAL_SIZE, &local_ops, device->bcm2837) < 0)
			|| (armv8a_mmio_register(devices, DEVICES_SIZE, &devices_ops, device->bcm2837) < 0)) {
			return STD_E_INVALID;
		}
	}
	memset(device->bcm2837, 0, sizeof(*device->bcm2837));
	update_cores(device->bcm2837);
	return STD_E_OK;
}

static void controller_fields(struct Armv8aBcm2837Tag *c, const AthrillStateIo *io)
{
	uint32 i;
	uint32 j;

	for (i = 0U; i < (IRQ_SOURCE / 4U); i++) {	/* the ones behind it are not kept */
		ATHRILL_STATE_U32(io, c, local[i], UINT32_MAX);
	}
	for (i = 0U; i < CORES; i++) {
		ATHRILL_STATE_U32(io, c, timers[i], ENABLED_IRQS);
		for (j = 0U; j < 4U; j++) {
			ATHRILL_STATE_U32(io, c, mailboxes[i][j], UINT32_MAX);
		}
	}
	for (i = 0U; i < BANKS; i++) {
		ATHRILL_STATE_U32(io, c, lines[i], UINT32_MAX);
		ATHRILL_STATE_U32(io, c, enabled[i], (i == 0U) ? BANK0_LINES : UINT32_MAX);
	}
	ATHRILL_STATE_U32(io, c, fiq_control, 0xFFU);
}

void armv8a_bcm2837_state(const AthrillStateParts *parts)
{
	const AthrillStateIo *io;

	if (parts->mode == ATHRILL_STATE_LOADED) {
		update_cores(this_controller());
		return;
	}
	io = parts->begin(parts->context, "interrupts", "", "brcm,bcm2836-armctrl-ic", 1U);
	if (io != NULL) {
		controller_fields(this_controller(), io);
		parts->end(parts->context);
	}
}

void armv8a_bcm2837_destroy(void)
{
	free(this_controller());
	virtual_cpu.target_state.device.bcm2837 = NULL;
}
