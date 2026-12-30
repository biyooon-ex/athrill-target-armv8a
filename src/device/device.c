/*
 * The target's devices: the console of the memory map, the timers of the
 * cores, and the board's from the Devicetree.
 */
#include "cpu.h"
#include "a64_jit.h"
#include "armv8a_state.h"
#include "armv8a_psci.h"
#include "armv8a_system.h"
#include "armv8a_timer.h"
#include "bcm2837_interrupts.h"
#include "console_input_buffer.h"
#include "cpu_config_ops.h"
#include "athrill_device_if.h"
#include "device_access.h"
#include "device_tree.h"
#include "interrupt_controller.h"
#include "machine/machine_state.h"
#include "mpu.h"
#include "std_device_ops.h"
#include "std_errno.h"
#include "cpuemu_ops.h"
#include <stdio.h>
#include <stdlib.h>

/* At the end of a run: two runs that did the same have the same numbers. */
static void print_instructions_to(FILE *stream)
{
	const CpuType *cpu = &virtual_cpu;
	uint32 i;

	for (i = 0U; i < cpu->core_id_num; i++) {
		fprintf(stream, "ARMV8A: core %u: %llu instructions\n", i, (unsigned long long)cpu->cores[i].core.instructions);
	}
	(void)fflush(stream);
}

static void print_instructions(void)
{
	print_instructions_to(stdout);
}

/* DEVICE_CONFIG_ARMV8A_INSTRUCTIONS 1 */
static void count_instructions(Armv8aDeviceState *device)
{
	uint32 on = 0U;

	if (device->print_instructions || (cpuemu_get_devcfg_value("DEVICE_CONFIG_ARMV8A_INSTRUCTIONS", &on) != STD_E_OK)
		|| (on == 0U)) {
		return;
	}
	device->print_instructions = TRUE;
	if (armv8a_is_process()) {
		(void)atexit(print_instructions);
	}
}

#ifdef ATHRILL_TARGET_SUPPORTS_MULTI_INSTANCE
/* Nothing of the configuration is refused: what a plugin cannot do beside other machines, the core has asked it. */
int target_machine_validate_config(void *machine, void *process_state_plugin)
{
	(void)machine;
	(void)process_state_plugin;
	return 0;
}

/* The run of one of several machines is over: the others go on without it. Then what a process does at its exit */
void target_machine_finish(void)
{
	FILE *stream = athrill_machine_diagnostics(athrill_current_thread_machine());

	armv8a_device_tree_finish(&virtual_cpu.target_state.device);
	if (virtual_cpu.target_state.device.print_instructions) {
		print_instructions_to(stream);
	}
	a64_jit_report(stream);
}

void target_machine_destroy(void)
{
	armv8a_device_tree_destroy(&virtual_cpu.target_state.device);
	armv8a_interrupt_controller_destroy();
	armv8a_cpu_destroy();
}
#endif

void target_cpu_state(const AthrillStateParts *parts)
{
	CpuType *cpu = &virtual_cpu;
	Armv8aDeviceState *device = &cpu->target_state.device;
	const AthrillStateIo *io;
	uint32 i;

	if (parts->mode == ATHRILL_STATE_LOADED) {
		cpu->current_core = &cpu->cores[0];
		armv8a_interrupt_controller_state(parts);
		for (i = 0U; i < cpu->core_id_num; i++) {
			armv8a_core_loaded(&cpu->cores[i].core, &mpu_address_map, parts);
		}
		return;
	}
	io = parts->begin(parts->context, "cpu", "", "armv8a", 1U);
	if (io != NULL) {
		if ((io->mode == ATHRILL_STATE_ASK) && device->failed) {
			io->refuse(io->context, "a device has failed");
		}
		for (i = 0U; i < cpu->core_id_num; i++) {
			armv8a_core_state(&cpu->cores[i].core, &mpu_address_map, io);
		}
		ATHRILL_STATE_BOOL(io, device, tick_asked);
		if (io->mode == ATHRILL_STATE_SAVE) {	/* these depend on the TLB's misses: armv8a_state.c */
			mpu_address_map.read_hint = 0U;
			mpu_address_map.write_hint = 0U;
		}
		parts->end(parts->context);
	}
	armv8a_interrupt_controller_state(parts);
	armv8a_psci_state(parts);
}

void target_device_state(const AthrillStateParts *parts)
{
	Armv8aDeviceState *device = &virtual_cpu.target_state.device;

	if (device->runtime != NULL) {
		athrill_device_state(device->runtime, parts);
	}
}

void device_init(CpuType *cpu, DeviceClockType *clock)
{
	Armv8aDeviceState *device = &cpu->target_state.device;

	clock->target_device = device;
	clock->clock = 0U;
	clock->intclock = 0U;
	clock->min_intr_interval = DEVICE_CLOCK_MAX_INTERVAL;
	clock->can_skip_clock = TRUE;
	clock->is_halt = FALSE;
	device->failed = FALSE;
	device->console_input = athrill_machine_console_input(athrill_current_thread_machine());
	device->serial_escape = FALSE;
	(void)snprintf(device->machine_index, sizeof(device->machine_index), "%u",
		athrill_machine_index(athrill_current_thread_machine()));
	armv8a_device_tree_build(device);
	count_instructions(device);
}

void device_reset(CpuType *cpu, DeviceClockType *clock)
{
	device_init(cpu, clock);
}

void device_supply_clock(DeviceClockType *clock)
{
	CpuType *cpu = &virtual_cpu;
	uint32 i;

	clock->can_skip_clock = TRUE;
	clock->min_intr_interval = DEVICE_CLOCK_MAX_INTERVAL;
	for (i = 0U; i < cpu->core_id_num; i++) {
		uint64 interval = armv8a_timer_tick(&cpu->cores[i].core);

		clock->min_intr_interval = (interval < clock->min_intr_interval) ? interval : clock->min_intr_interval;
	}
	armv8a_device_tree_tick(&cpu->target_state.device, clock);
}

void device_get_clock(DeviceClockType *clock)
{
	(void)clock;
}

void device_raise_int(uint16 intno)
{
	(void)intc_raise_intr(intno);
}

/* The debugger's interrupt command: an edge of a line, by its number at the GIC or the BCM2837's controller */
int intc_raise_intr(uint32 intno)
{
	uint32 last = (virtual_cpu.target_state.device.bcm2837 != NULL) ? (BCM2837_LINES - 1U) : 255U;

	if ((intno < 32U) || (intno > last)) {
		return STD_E_INVALID;
	}
	armv8a_interrupt_set(intno, TRUE);
	armv8a_interrupt_set(intno, FALSE);
	return STD_E_OK;
}
