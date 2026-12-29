#include "interrupt_controller.h"
#include "bcm2837_interrupts.h"
#include "cpu.h"
#include "gic.h"

static inline const Armv8aDeviceState *this_device(void)
{
	return &virtual_cpu.target_state.device;
}

void armv8a_interrupt_set(uint32 id, std_bool asserted)
{
	if (this_device()->gic != NULL) {
		armv8a_gic_set_interrupt(id, asserted);
	} else if (this_device()->bcm2837 != NULL) {
		armv8a_bcm2837_set_interrupt(id, asserted);
	}
}

std_bool armv8a_interrupt_is_asserted(uint32 id)
{
	if (this_device()->bcm2837 != NULL) {
		return armv8a_bcm2837_is_asserted(id);
	}
	return armv8a_gic_is_asserted(id);
}

void armv8a_interrupt_set_timer(CoreIdType core_id, uint32 timer, std_bool asserted)
{
	if (this_device()->gic != NULL) {
		armv8a_gic_set_timer(core_id, timer, asserted);
	} else if (this_device()->bcm2837 != NULL) {
		armv8a_bcm2837_set_timer(core_id, timer, asserted);
	}
}

void armv8a_interrupt_controller_state(const AthrillStateParts *parts)
{
	if (this_device()->gic != NULL) {
		armv8a_gic_state(parts);
	} else if (this_device()->bcm2837 != NULL) {
		armv8a_bcm2837_state(parts);
	}
}

void armv8a_interrupt_controller_destroy(void)
{
	armv8a_gic_destroy();
	armv8a_bcm2837_destroy();
}
