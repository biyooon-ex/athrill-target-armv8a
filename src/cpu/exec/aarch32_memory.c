#include "arm_common/arm_profile.h"
#include "armv8a_atomic.h"
#include "cpu.h"
#include "cpu_config_ops.h"
#include "device_access.h"

/* Use the backing bytes so aliases and same-value writes clear reservations. */
static void clear_monitors(TargetCoreType *core, uint32 address, uint32 size)
{
	const Armv8aTlbEntry *entry = armv8a_tlb_entry(core, 0U, address);
	uintptr_t first = (uintptr_t)(address + entry->host);
	int i;

	if (!(entry->page & ARMV8A_TLB_MEMORY)) {
		return;
	}
	for (i = 0; i < cpu_config_get_core_id_num(); i++) {
		Armv8aExclusiveMonitor *monitor = &virtual_cpu.cores[i].core.exclusive;
		uintptr_t reserved = (uintptr_t)monitor->host;

		if (monitor->valid && (monitor->host != NULL) && (first < reserved + monitor->size)
			&& (reserved < first + size)) {
			monitor->valid = FALSE;
		}
	}
}

Std_ReturnType armv8a_user_write(TargetCoreType *core, uint32 address, uint32 size, uint64 value)
{
	uint32 left = ARMV8A_PAGE_SIZE - (address & ARMV8A_PAGE_MASK);
	Std_ReturnType err;

	if (address > UINT32_MAX - (size - 1U)) {
		err = armv8a_user_wrap(core, address, size, TRUE, &value);
	}
	else {
		err = armv8a_memory_write(core, address, size, A64AccessType_NORMAL, value);
	}
	/* Beside other threads a store-exclusive compares the memory, as in A64. */
	if ((err != STD_E_OK) || armv8a_is_parallel(core)) {
		return err;
	}
	if (size > left) {
		clear_monitors(core, address + left, size - left);
		size = left;
	}
	clear_monitors(core, address, size);
	return STD_E_OK;
}

Std_ReturnType ArmExclusiveRead(TargetCoreType *core, uint32 address, uint32 size, uint64 *value)
{
	Armv8aExclusiveMonitor *monitor = &core->exclusive;
	const uint8 *host;
	Std_ReturnType err;

	if (!armv8a_is_parallel(core)) {
		err = armv8a_memory_read(core, address, size, A64AccessType_EXCLUSIVE, value);
		if (err == STD_E_OK) {
			A64SetExclusiveMonitors(core, address, size);
			*value = ArmDataOrder(core, *value, size);
		}
		else if (err != ARMV8A_E_ORDER) {
			monitor->valid = FALSE;
		}
		return err;
	}
	host = armv8a_memory_pointer(core, address, size, A64AccessType_EXCLUSIVE, FALSE);
	if (host == NULL) {
		return ARMV8A_E_ORDER;
	}
	*value = armv8a_atomic_load(host, size);
	memcpy(monitor->data, value, size);
	*value = ArmDataOrder(core, *value, size);
	monitor->host = host;
	monitor->address = address;
	monitor->size = size;
	monitor->valid = TRUE;
	return STD_E_OK;
}

static Std_ReturnType parallel_exclusive_write(TargetCoreType *core, uint32 address, uint32 size, uint64 value, bool *pass)
{
	Armv8aExclusiveMonitor *monitor = &core->exclusive;
	uint8 *host = armv8a_memory_pointer(core, address, size, A64AccessType_EXCLUSIVE, TRUE);
	uint64 expected = 0U;

	if ((host == NULL) || (monitor->host == NULL)) {
		return ARMV8A_E_ORDER;
	}
	memcpy(&expected, monitor->data, size);
	*pass = (host == monitor->host) && armv8a_compare_and_swap(host, size, expected, value);
	monitor->valid = FALSE;
	return STD_E_OK;
}

Std_ReturnType ArmExclusiveWrite(TargetCoreType *core, uint32 address, uint32 size, uint64 value, bool *pass)
{
	Armv8aExclusiveMonitor *monitor = &core->exclusive;
	uint8 *host;
	Std_ReturnType err;

	if ((address & (size - 1U)) != 0U) {
		monitor->valid = FALSE;
		return A64AlignmentFault(core, address, TRUE);
	}
	if (!monitor->valid || (monitor->address != address) || (monitor->size != size)) {
		monitor->valid = FALSE;
		*pass = FALSE;
		return STD_E_OK;
	}
	value = ArmDataOrder(core, value, size);
	if (armv8a_is_parallel(core)) {
		return parallel_exclusive_write(core, address, size, value, pass);
	}
	if (!armv8a_in_order(core)) {
		return ARMV8A_E_ORDER;
	}
	err = armv8a_exclusive_destination(core, address, size, &host);
	if (err != STD_E_OK) {
		if (err != ARMV8A_E_ORDER) {
			monitor->valid = FALSE;
		}
		return err;
	}
	*pass = A64ExclusiveMonitorsPass(core, address, size) && (host != NULL) && (host == monitor->host);
	if (!*pass) {
		return STD_E_OK;
	}
	return armv8a_user_write(core, address, size, value);
}
