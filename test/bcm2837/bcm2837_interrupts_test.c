/*
 * The BCM2837's interrupt controllers alone: the registers as Broadcom's two
 * documents have them (src/device/bcm2837_interrupts.c). What Linux does not
 * reach on the board of test/linux is here: every line, the bits 8 and 9 of the basic
 * pending register, each mailbox, and another core for the devices.
 */
#include "bcm2837_interrupts.h"
#include "arm_common/a64_pseudo_interrupt.h"
#include "arm_common/a64_pseudo_timer.h"
#include "armv8a_system.h"
#include "cpu.h"
#include "mmio_region.h"
#include <stdio.h>
#include <stdlib.h>

#define LOCAL 0x40000000U
#define DEVICES 0x3F00B200U

#ifdef ATHRILL_ENABLE_MULTI_INSTANCE
CpuType *athrill_current_cpu(void)
{
	static CpuType cpu;

	return &cpu;
}
#else
CpuType virtual_cpu;
#endif
static const Armv8aMmioOps *region_ops[2];
static void *region_instances[2];
static uint32 checks;

sint32 armv8a_mmio_register(uint64 start, uint64 size, const Armv8aMmioOps *ops, void *instance)
{
	uint32 i = (start == LOCAL) ? 0U : 1U;

	(void)size;
	region_ops[i] = ops;
	region_instances[i] = instance;
	return (sint32)i;
}

void armv8a_interrupts_changed(TargetCoreType *core)
{
	core->interrupts = (core->interrupt_lines != 0U);
}

static void check(std_bool good, const char *what, uint32 detail)
{
	checks++;
	if (!good) {
		printf("ERROR: %s (%u)\n", what, detail);
		exit(1);
	}
}

static uint32 rd(uint64 base, uint32 offset)
{
	uint32 i = (base == LOCAL) ? 0U : 1U;
	uint32 value = 0U;

	check(region_ops[i]->read(region_instances[i], 0U, offset, 4U, &value) == STD_E_OK, "read", offset);
	return value;
}

static void wr(uint64 base, uint32 offset, uint32 value)
{
	uint32 i = (base == LOCAL) ? 0U : 1U;

	check(region_ops[i]->write(region_instances[i], 0U, offset, 4U, value) == STD_E_OK, "write", offset);
}

/* The cores whose IRQ line is on, a bit for each */
static uint32 irqs(void)
{
	uint32 value = 0U;
	uint32 i;

	for (i = 0U; i < 4U; i++) {
		value |= (virtual_cpu.cores[i].core.interrupt_lines == A64_INTERRUPT_IRQ) ? (1U << i) : 0U;
	}
	return value;
}

/* "BCM2835 ARM Peripherals" 7.5: the GPU's lines 7, 9, 10, 18, 19, 53 to 57 and 62 are the bits 10 to 20. */
static uint32 basic_bit(uint32 line)
{
	static const uint32 gpu_lines[] = { 7U, 9U, 10U, 18U, 19U, 53U, 54U, 55U, 56U, 57U, 62U };
	uint32 i;

	if (line < 32U) {
		return 1U << line;
	}
	for (i = 0U; i < 11U; i++) {
		if (gpu_lines[i] == (line - 32U)) {
			return 1U << (10U + i);
		}
	}
	return (line < 64U) ? (1U << 8U) : (1U << 9U);
}

static void test_device_lines(void)
{
	static const uint32 pending[] = { 0x00U, 0x04U, 0x08U };
	static const uint32 enable[] = { 0x18U, 0x10U, 0x14U };
	static const uint32 disable[] = { 0x24U, 0x1CU, 0x20U };
	uint32 line;

	for (line = 0U; line < BCM2837_LINES; line++) {
		uint32 bank = line / 32U;
		uint32 bit = 1U << (line % 32U);

		if ((line >= 8U) && (line < 32U)) {
			continue;	/* the bank 0 has 8 */
		}
		armv8a_bcm2837_set_interrupt(line, TRUE);
		check(armv8a_bcm2837_is_asserted(line), "asserted", line);
		check((rd(DEVICES, pending[bank]) == 0U) && (irqs() == 0U), "a disabled line is not pending", line);
		wr(DEVICES, enable[bank], bit);
		check(rd(DEVICES, enable[bank]) == bit, "enabled", line);
		check((bank == 0U) || (rd(DEVICES, pending[bank]) == bit), "pending", line);
		check(rd(DEVICES, 0x00U) == basic_bit(line), "the basic pending register", line);
		check((rd(LOCAL, 0x60U) == 0x100U) && (irqs() == 1U), "at core 0", line);
		wr(LOCAL, 0x0CU, 2U);
		check((rd(LOCAL, 0x68U) == 0x100U) && (irqs() == 4U), "at core 2", line);
		wr(LOCAL, 0x0CU, 0U);
		wr(DEVICES, disable[bank], bit);
		check((rd(DEVICES, enable[bank]) == 0U) && (irqs() == 0U), "disabled", line);
		wr(DEVICES, enable[bank], bit);
		armv8a_bcm2837_set_interrupt(line, FALSE);
		check((rd(DEVICES, 0x00U) == 0U) && (irqs() == 0U), "the line is off", line);
		wr(DEVICES, disable[bank], bit);
	}
}

static void test_timers(void)
{
	static const uint32 bits[] = { 1U << 1U, 1U << 3U, 1U << 2U };	/* non-secure physical, virtual, hypervisor */
	uint32 core;
	uint32 timer;

	for (core = 0U; core < 4U; core++) {
		for (timer = 0U; timer < 3U; timer++) {
			armv8a_bcm2837_set_timer((CoreIdType)core, timer, TRUE);
			check(irqs() == 0U, "a timer's interrupt is off", timer);
			wr(LOCAL, 0x40U + (4U * core), bits[timer]);
			check((rd(LOCAL, 0x60U + (4U * core)) == bits[timer]) && (irqs() == (1U << core)), "a timer", timer);
			armv8a_bcm2837_set_timer((CoreIdType)core, timer, FALSE);
			check(irqs() == 0U, "the timer is off", timer);
		}
		wr(LOCAL, 0x40U + (4U * core), 0U);
	}
}

static void test_mailboxes(void)
{
	uint32 i;

	for (i = 0U; i < 16U; i++) {
		uint32 core = i / 4U;

		wr(LOCAL, 0x80U + (4U * i), 0x80000001U);
		check(irqs() == 0U, "a mailbox's interrupt is off", i);
		wr(LOCAL, 0x50U + (4U * core), 1U << (i % 4U));
		check((rd(LOCAL, 0x60U + (4U * core)) == (0x10U << (i % 4U))) && (irqs() == (1U << core)), "a mailbox", i);
		wr(LOCAL, 0xC0U + (4U * i), 1U);
		check((rd(LOCAL, 0xC0U + (4U * i)) == 0x80000000U) && (irqs() == (1U << core)), "a bit is left", i);
		wr(LOCAL, 0xC0U + (4U * i), 0x80000000U);
		check(irqs() == 0U, "the mailbox is empty", i);
		wr(LOCAL, 0x50U + (4U * core), 0U);
	}
}

int main(void)
{
	virtual_cpu.core_id_num = 4U;
	check(armv8a_bcm2837_attach(LOCAL, DEVICES) == STD_E_OK, "attach", 0U);
	test_device_lines();
	test_timers();
	test_mailboxes();
	armv8a_bcm2837_destroy();
	printf("bcm2837-interrupts: %u checks\n", checks);
	return 0;
}
