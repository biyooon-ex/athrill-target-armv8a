/*
 * The GIC-400 between the bus and the cores. A register access comes with the
 * number of its core: the GIC keeps SGIs, PPIs and the CPU interface for each.
 */
#include "gic.h"
#include "arm_common/arm_gicv2.h"
#include "armv8a_system.h"
#include "arm_common/a64_pseudo_interrupt.h"
#include "cpu.h"
#include "cpu_config_ops.h"
#include "device_access.h"
#include "mmio_region.h"
#include <stdlib.h>

struct Armv8aGicTag {
	GicV2Type registers;
};

static inline Armv8aDeviceState *this_device(void)
{
	return &virtual_cpu.target_state.device;
}

/* The IRQ line of each core follows every change of the GIC. */
static void update_cores(void)
{
	CpuType *cpu = &virtual_cpu;
	GicV2Type *gic = &cpu->target_state.device.gic->registers;
	uint32 i;

	for (i = 0U; i < cpu->core_id_num; i++) {
		TargetCoreType *core = &cpu->cores[i].core;

		core->interrupt_lines = gicv2_irq(gic, i) ? A64_INTERRUPT_IRQ : 0U;
		armv8a_interrupts_changed(core);
	}
}

void armv8a_gic_set_interrupt(uint32 id, std_bool asserted)
{
	Armv8aDeviceState *device = this_device();

	if ((device->gic != NULL) && (armv8a_gic_is_asserted(id) != asserted)) {
		gicv2_set_line(&device->gic->registers, 0U, id, asserted);
		update_cores();
	}
}

std_bool armv8a_gic_is_asserted(uint32 id)
{
	Armv8aDeviceState *device = this_device();

	return (device->gic != NULL) && gicv2_is_implemented(&device->gic->registers, id)
		&& (gicv2_interrupt(&device->gic->registers, 0U, id)->line != 0U);
}

void armv8a_gic_set_timer(CoreIdType core_id, uint32 timer, std_bool asserted)
{
	Armv8aDeviceState *device = this_device();
	uint32 id = device->gic_config.timers[timer];

	if ((device->gic != NULL) && ((gicv2_interrupt(&device->gic->registers, core_id, id)->line != 0U) != asserted)) {
		gicv2_set_line(&device->gic->registers, core_id, id, asserted);
		update_cores();
	}
}

/* The instance is the GIC. Accesses of 1, 2 or 4 bytes; an access of 8 arrives as two. */
static Std_ReturnType distributor_read(void *instance, CoreIdType core_id, uint64 offset, uint32 size, uint32 *value)
{
	*value = gicv2_dist_read(instance, core_id, (uint32)offset, size);
	return STD_E_OK;
}

static Std_ReturnType distributor_write(void *instance, CoreIdType core_id, uint64 offset, uint32 size, uint32 value)
{
	gicv2_dist_write(instance, core_id, (uint32)offset, size, value);
	update_cores();
	return STD_E_OK;
}

/* The CPU interface has words only. */
static Std_ReturnType cpu_interface_read(void *instance, CoreIdType core_id, uint64 offset, uint32 size, uint32 *value)
{
	if (size != 4U) {
		return STD_E_SEGV;
	}
	*value = gicv2_cpu_read(instance, core_id, (uint32)offset);
	update_cores();
	return STD_E_OK;
}

static Std_ReturnType cpu_interface_write(void *instance, CoreIdType core_id, uint64 offset, uint32 size, uint32 value)
{
	if (size != 4U) {
		return STD_E_SEGV;
	}
	gicv2_cpu_write(instance, core_id, (uint32)offset, value);
	update_cores();
	return STD_E_OK;
}

static const Armv8aMmioOps distributor_ops = { distributor_read, distributor_write };
static const Armv8aMmioOps cpu_interface_ops = { cpu_interface_read, cpu_interface_write };

Std_ReturnType armv8a_gic_attach(const Armv8aGicConfig *config)
{
	Armv8aDeviceState *device = this_device();
	GicV2Type *gic;

	if (device->gic == NULL) {
		device->gic = calloc(1U, sizeof(*device->gic));
		if (device->gic == NULL) {
			return STD_E_INVALID;
		}
		gic = &device->gic->registers;
		if ((armv8a_mmio_register(config->distributor, GICV2_DIST_SIZE, &distributor_ops, gic) < 0)
			|| (armv8a_mmio_register(config->cpu_interface, GICV2_CPU_SIZE, &cpu_interface_ops, gic) < 0)) {
			return STD_E_INVALID;
		}
	}
	gic = &device->gic->registers;
	device->gic_config = *config;
	if (!gicv2_reset_with(gic, (uint32)cpu_config_get_core_id_num(), config->interrupts)) {
		return STD_E_INVALID;
	}
	update_cores();
	return STD_E_OK;
}

static void interrupt_state(GicV2InterruptType *interrupt, std_bool sgi, const AthrillStateIo *io)
{
	uint8 pending;
	uint8 line;
	uint8 edge;

	ATHRILL_STATE_U8(io, interrupt, enabled, 1U);
	pending = ATHRILL_STATE_U8(io, interrupt, pending, 1U);
	ATHRILL_STATE_U8(io, interrupt, active, 1U);
	line = ATHRILL_STATE_U8(io, interrupt, line, 1U);
	edge = ATHRILL_STATE_U8(io, interrupt, edge, 1U);
	ATHRILL_STATE_U8(io, interrupt, priority, UINT8_MAX);
	ATHRILL_STATE_U8(io, interrupt, targets, UINT8_MAX);
	if ((ATHRILL_STATE_U8(io, interrupt, sources, UINT8_MAX) == 0U) && sgi
		&& ((pending != 0U) || ((edge == 0U) && (line != 0U)))) {	/* gicv2_is_pending() */
		io->refuse(io->context, "a pending SGI without a sender");	/* gicv2_sgi_source() would not end */
	}
}

static void gic_fields(GicV2Type *gic, const AthrillStateIo *io)
{
	uint32 cpu;
	uint32 i;

	ATHRILL_STATE_U32(io, gic, ctlr, 1U);
	for (cpu = 0U; cpu < gic->cpu_num; cpu++) {
		GicV2CpuType *interface = &gic->cpus[cpu];

		ATHRILL_STATE_U32(io, interface, ctlr, GICC_CTLR_WRITABLE);
		ATHRILL_STATE_U32(io, interface, priority_mask, UINT8_MAX);
		ATHRILL_STATE_U32(io, interface, binary_point, 7U);
		ATHRILL_STATE_U32(io, interface, active_priorities, UINT32_MAX);
		for (i = 0U; i < GICV2_PRIVATE_NUM; i++) {
			interrupt_state(&interface->interrupts[i], i < GICV2_SGI_NUM, io);
		}
	}
	for (i = 0U; i < (gic->interrupt_num - GICV2_PRIVATE_NUM); i++) {
		interrupt_state(&gic->shared[i], FALSE, io);
	}
}

void armv8a_gic_state(const AthrillStateParts *parts)
{
	const AthrillStateIo *io;

	if (parts->mode == ATHRILL_STATE_LOADED) {
		update_cores();
		return;
	}
	io = parts->begin(parts->context, "interrupts", "", "arm,gic-400", 1U);
	if (io != NULL) {
		gic_fields(&this_device()->gic->registers, io);
		parts->end(parts->context);
	}
}

void armv8a_gic_destroy(void)
{
	free(this_device()->gic);
	this_device()->gic = NULL;
}
