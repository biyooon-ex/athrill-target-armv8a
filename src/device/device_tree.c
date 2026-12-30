#include "device_tree.h"
#include "device_host.h"
#include "armv8a_system.h"
#include "armv8a_psci.h"
#include "arm_common/arm_gicv2.h"
#include "bcm2837_interrupts.h"
#include "gic.h"
#include "athrill_device_if.h"
#include "console_input_buffer.h"
#include "cpuemu_ops.h"
#include "machine/machine_state.h"
#include "std_errno.h"
#include "target_console_input.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DTB_SIZE_MAX (16U * 1024U * 1024U)
#define PPI 1U
#define PPI_BASE 16U
#define PPI_NUM 16U
#define ARMV8A_EXIT_RESTART 3

static std_bool console_read(void *target, uint32 channel, uint64 since, uint8 *data)
{
	Armv8aDeviceState *device = target;

	if (channel != 0U) {
		return FALSE;
	}
	return console_input_read(device->console_input, since, data);
}

std_bool target_console_input_supported(void)
{
	return virtual_cpu.target_state.device.runtime != NULL;
}

void target_console_input_arrived(void)
{
	(void)athrill_device_console_arrived(virtual_cpu.target_state.device.runtime, 0U);
}

/*
 * A restart needs what only the start of a program does: the image in the memory. So the machine ends, and the exit
 * status says whether it wants to be started again. One of several machines only tells it: the others go on.
 */
void armv8a_device_tree_end(uint32 reason)
{
	printf("\nEXIT: the machine %s\n", (reason == ARMV8A_REASON_OFF) ? "is switched off" : "restarts");
	(void)fflush(stdout);
	if (armv8a_is_process()) {
		exit((reason == ARMV8A_REASON_OFF) ? 0 : ARMV8A_EXIT_RESTART);
	}
}

static void request_system_reset(void *target, uint32 reason)
{
	(void)target;
	armv8a_device_tree_end(reason);
}

static std_bool restoring(void *target)
{
	(void)target;
	return athrill_machine_restoring();
}

static const char *changes_directory(void *target)
{
	(void)target;
	return athrill_machine_changes_directory();
}

static const AthrillDeviceTargetOps target_ops = {
	.abi_major = ATHRILL_DEVICE_ABI_MAJOR,
	.abi_minor = ATHRILL_DEVICE_ABI_MINOR,
	.struct_size = sizeof(AthrillDeviceTargetOps),
	.mmio_register = armv8a_host_mmio_register,
	.mmio_unregister = armv8a_host_mmio_unregister,
	.irq_resolve = armv8a_host_irq_resolve,
	.irq_set = armv8a_host_irq_set,
	.irq_is_active = armv8a_host_irq_is_active,
	.time_now = armv8a_host_time_now,
	.time_frequency_hz = armv8a_host_time_frequency_hz,
	.clock_frequency_hz = armv8a_host_clock_frequency_hz,
	.memory_read = armv8a_host_memory_read,
	.memory_write = armv8a_host_memory_write,
	.host_value = armv8a_host_value,
	.console_write = armv8a_host_console_write,
	.end_batch = armv8a_host_end_batch,
	.request_system_reset = request_system_reset,
	.console_read = console_read,
	.restoring = restoring,
	.changes_directory = changes_directory,
};

/*
 * A process ends here. One of several machines goes on to the caller, and ends by itself while the others run: only its
 * first reason is told, as what follows may be wrong because of it.
 */
static void fail(Armv8aDeviceState *device, const char *reason)
{
	if (device->failed) {
		return;
	}
	printf("ERROR: DEVICE_CONFIG_DEVICE_TREE: %s\n", reason);
	(void)fflush(stdout);
	if (armv8a_is_process()) {
		exit(1);
	}
	device->failed = TRUE;
}

/* 0 after a failure */
static uint32 cell(Armv8aDeviceState *device, const char *const *compatibles, const char *property, uint32 index)
{
	uint32 value;
	uint32 i;

	for (i = 0U; compatibles[i] != NULL; i++) {
		if (athrill_device_target_node_u32(device->runtime, compatibles[i], property, index, &value) == 0) {
			return value;
		}
	}
	fail(device, "needs an arm,gic-400 node with reg (2 address and 2 size cells) and an arm,armv8-timer node with interrupts, "
		"or the nodes brcm,bcm2836-l1-intc and brcm,bcm2836-armctrl-ic with reg");
	return 0U;
}

static std_bool board_has(Armv8aDeviceState *device, const char *compatible, const char *property)
{
	uint32 value;

	return athrill_device_target_node_u32(device->runtime, compatible, property, 0U, &value) == 0;
}

/* An address of reg: with 2 address and 2 size cells, and not translated by a bus's ranges */
static uint64 controller_address(Armv8aDeviceState *device, const char *const *compatibles, uint32 index, uint32 size)
{
	uint64 address = ((uint64)cell(device, compatibles, "reg", 4U * index) << 32U)
		| cell(device, compatibles, "reg", (4U * index) + 1U);

	if ((cell(device, compatibles, "reg", (4U * index) + 2U) != 0U)
		|| (cell(device, compatibles, "reg", (4U * index) + 3U) < size)) {
		fail(device, "the interrupt controller's reg needs 2 address and 2 size cells");
	}
	return address;
}

/* The timer's interrupts are: secure physical, non-secure physical, virtual, hypervisor. */
static uint32 timer_interrupt(Armv8aDeviceState *device, uint32 index)
{
	static const char *const timers[] = { "arm,armv8-timer", NULL };
	uint32 type = cell(device, timers, "interrupts", 3U * index);
	uint32 number = cell(device, timers, "interrupts", (3U * index) + 1U);

	if ((type != PPI) || (number >= PPI_NUM)) {
		fail(device, "the timer's interrupts are not PPIs");
	}
	return PPI_BASE + number;
}

static void attach_gic(Armv8aDeviceState *device)
{
	static const char *const gics[] = { "arm,gic-400", "arm,cortex-a15-gic", NULL };
	Armv8aGicConfig config;

	/* The BCM2712 has no public manual: 320 is what FreeBSD reads from a Raspberry Pi 5 (dmesgd.nycbug.org, 8886). */
	config.interrupts = board_has(device, "brcm,bcm2712", "#address-cells") ? 320U : GICV2_INTERRUPTS;
	if (device->highest_spi >= config.interrupts) {
		char reason[96];

		(void)snprintf(reason, sizeof(reason), "a device needs GIC interrupt %u, but the GIC has only %u interrupts",
			device->highest_spi, config.interrupts);
		fail(device, reason);
		return;
	}
	config.distributor = controller_address(device, gics, 0U, 0x1000U);
	config.cpu_interface = controller_address(device, gics, 1U, 0x1000U);
	config.timers[0] = timer_interrupt(device, 1U);
	config.timers[1] = timer_interrupt(device, 2U);
	config.timers[2] = timer_interrupt(device, 3U);
	if (!device->failed && (armv8a_gic_attach(&config) != STD_E_OK)) {
		fail(device, "no room for the GIC");
	}
}

/* The timers' interrupts are wired to it: the Devicetree has nothing to choose. */
static void attach_bcm2837(Armv8aDeviceState *device)
{
	static const char *const locals[] = { "brcm,bcm2836-l1-intc", NULL };
	static const char *const devices[] = { "brcm,bcm2836-armctrl-ic", NULL };
	uint64 local = controller_address(device, locals, 0U, 0x100U);
	uint64 armctrl = controller_address(device, devices, 0U, 0x200U);

	if (!device->failed && (armv8a_bcm2837_attach(local, armctrl) != STD_E_OK)) {
		fail(device, "no room for the interrupt controllers");
	}
}

/* The cores were reset as the Raspberry Pi 4's: what this board has instead */
static void identify_cores(Armv8aDeviceState *device)
{
	static const char *const timers[] = { "arm,armv8-timer", "arm,armv7-timer" };
	CpuType *cpu = &virtual_cpu;
	Armv8aProcessor processor = ARMV8A_CORTEX_A72;
	uint32 frequency = 0U;
	uint32 i;

	for (i = 0U; (i < 2U) && (frequency == 0U); i++) {
		(void)athrill_device_target_node_u32(device->runtime, timers[i], "clock-frequency", 0U, &frequency);
	}
	if (board_has(device, "arm,cortex-a53", "reg")) {
		processor = ARMV8A_CORTEX_A53;
	}
	else if (board_has(device, "arm,cortex-a76", "reg")) {
		processor = ARMV8A_CORTEX_A76;
	}
	for (i = 0U; i < cpu->core_id_num; i++) {
		armv8a_system_set_processor(&cpu->cores[i].core, processor);
		if (frequency != 0U) {
			armv8a_system_set_counter_frequency(&cpu->cores[i].core, frequency);
		}
	}
}

static void attach_firmware(Armv8aDeviceState *device)
{
	static const char *const compatibles[] = { "arm,psci-1.0", "arm,psci-0.2" };
	uint32 method;
	uint32 i;

	for (i = 0U; i < 2U; i++) {
		if (!board_has(device, compatibles[i], "compatible")) {
			continue;
		}
		if ((athrill_device_target_node_u32(device->runtime, compatibles[i], "method", 0U, &method) != 0)
			|| (method != 0x736D6300U)) {	/* "smc" with its terminating zero */
			fail(device, "PSCI: only method smc");
			return;
		}
		armv8a_psci_attach();
		return;
	}
}

void armv8a_device_tree_destroy(Armv8aDeviceState *device)
{
	uint32 i;

	if (device->runtime != NULL) {
		athrill_device_destroy(device->runtime);
		device->runtime = NULL;
	}
	for (i = 0U; i < ARMV8A_PLUGINS_MAX; i++) {
		free(device->plugins[i]);
		device->plugins[i] = NULL;
	}
}

/* The run is over, and the devices are still there: those that share something with other machines leave it. */
void armv8a_device_tree_finish(Armv8aDeviceState *device)
{
	athrill_device_finish(device->runtime);
}

/* At the end of the process: the machine that has it */
static void destroy_at_exit(void)
{
	armv8a_device_tree_destroy(&virtual_cpu.target_state.device);
}

/* The configuration's words cannot have a comma: it is written as %2C. */
static void decode_commas(char *text)
{
	char *code = strstr(text, "%2C");

	while (code != NULL) {
		*code = ',';
		memmove(code + 1, code + 3, strlen(code + 3) + 1U);
		code = strstr(code, "%2C");
	}
}

/* Models in libraries: DEVICE_CONFIG_DEVICE_PLUGIN_<n> <compatible>=<path>, from 0 without a gap */
static uint32 find_plugins(Armv8aDeviceState *device, AthrillDevicePluginPath *plugins)
{
	char key[64];
	char *mapping = NULL;
	uint32 i;

	for (i = 0U; i < ARMV8A_PLUGINS_MAX; i++) {
		char *path;

		(void)snprintf(key, sizeof(key), "DEVICE_CONFIG_DEVICE_PLUGIN_%u", i);
		if (cpuemu_get_devcfg_string(key, &mapping) != STD_E_OK) {
			break;
		}
		mapping = strdup(mapping);
		device->plugins[i] = mapping;
		path = (mapping != NULL) ? strchr(mapping, '=') : NULL;
		if ((path == NULL) || (path == mapping) || (path[1] == '\0')) {
			fail(device, "DEVICE_CONFIG_DEVICE_PLUGIN_<n> needs <compatible>=<path of the library>");
			break;
		}
		*path = '\0';
		decode_commas(mapping);
		plugins[i].compatible = mapping;
		plugins[i].library_path = path + 1;
	}
	return i;
}

void armv8a_device_tree_build(Armv8aDeviceState *device)
{
	/* The cores, the interrupt controllers and the timer are this target's. */
	static const char *const target_compatibles[] = {
		"arm,cortex-a72", "arm,cortex-a53", "arm,cortex-a76", "arm,gic-400", "arm,cortex-a15-gic",
		"arm,armv8-timer", "brcm,bcm2836-l1-intc", "brcm,bcm2836-armctrl-ic", "arm,armv7-timer",
		"arm,psci-1.0", "arm,psci-0.2"
	};
	AthrillDevicePluginPath plugins[ARMV8A_PLUGINS_MAX];
	AthrillDeviceHostValue tick_skip = { ATHRILL_DEVICE_TICK_SKIP_HOST_VALUE, NULL };
	AthrillDeviceBuildOptions options;
	AthrillMachineDeviceBus bus;
	char *path = NULL;

	if (cpuemu_get_devcfg_string("DEVICE_CONFIG_DEVICE_TREE", &path) != STD_E_OK) {
		return;
	}
	armv8a_device_tree_destroy(device);
	device->highest_spi = 0U;
	memset(&options, 0, sizeof(options));
	options.dtb_path = path;
	options.plugins = plugins;
	options.plugin_count = find_plugins(device, plugins);
	if (device->failed) {
		return;
	}
	options.target_compatibles = target_compatibles;
	options.target_compatible_count = sizeof(target_compatibles) / sizeof(target_compatibles[0]);
	options.maximum_dtb_size = DTB_SIZE_MAX;
	if (armv8a_host_value(device, tick_skip.key, &tick_skip.value) == 0) {
		options.host_values = &tick_skip;
		options.host_value_count = 1U;
	}
	bus = athrill_machine_device_bus(athrill_current_thread_machine());
	options.bus.ops = bus.ops;
	options.bus.bus = bus.bus;
	options.bus.machine = bus.machine;
	if (athrill_device_build(&options, &target_ops, device, &device->runtime) != 0) {
		fail(device, "the board could not be built");
		return;
	}
	identify_cores(device);
	if ((board_has(device, "arm,gic-400", "reg") || board_has(device, "arm,cortex-a15-gic", "reg"))
		&& (board_has(device, "brcm,bcm2836-l1-intc", "reg") || board_has(device, "brcm,bcm2836-armctrl-ic", "reg"))) {
		fail(device, "a board has a GIC or the interrupt controllers of the BCM2837, not both");
		return;
	}
	attach_firmware(device);
	if (board_has(device, "brcm,bcm2836-l1-intc", "reg")) {
		attach_bcm2837(device);
	} else {
		attach_gic(device);
	}
	if (!device->exit_registered && armv8a_is_process()) {
		device->exit_registered = (atexit(destroy_at_exit) == 0);
	}
}

void armv8a_device_tree_tick(Armv8aDeviceState *device, DeviceClockType *clock)
{
	AthrillDeviceTickResult result;

	if (device->runtime == NULL) {
		return;
	}
	if (athrill_device_tick(device->runtime, clock->clock, &result) != 0) {
		if (!armv8a_host_stop_requested()) {	/* a device may give up its waiting */
			fail(device, "a device's tick failed");
		}
		return;
	}
	if (result.next_event_interval < clock->min_intr_interval) {
		clock->min_intr_interval = result.next_event_interval;
	}
	if (!result.can_skip) {
		clock->can_skip_clock = FALSE;
	}
}
