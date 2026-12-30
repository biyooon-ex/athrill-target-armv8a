/* PSCI 1.1 and SMCCC 1.1 (Arm DEN0022 and DEN0028). */
#include "armv8a_psci.h"
#include "armv8a_system.h"
#include "armv8a_timer.h"
#include "arm_common/a64_pseudo_interrupt.h"
#include "cpu.h"
#include "device_access.h"
#include "device_tree.h"
#include <string.h>

#define SUCCESS 0
#define NOT_SUPPORTED (-1)
#define INVALID_PARAMETERS (-2)
#define ALREADY_ON (-4)
#define ON_PENDING (-5)
#define INVALID_ADDRESS (-9)

#define SMCCC_VERSION 0x80000000U
#define SMCCC_ARCH_FEATURES 0x80000001U
#define PSCI_VERSION 0x84000000U
#define CPU_SUSPEND 0x84000001U
#define CPU_OFF 0x84000002U
#define CPU_ON 0x84000003U
#define AFFINITY_INFO 0x84000004U
#define MIGRATE_INFO_TYPE 0x84000006U
#define SYSTEM_OFF 0x84000008U
#define SYSTEM_RESET 0x84000009U
#define PSCI_FEATURES 0x8400000AU
#define SMC64 (1U << 30U)
#define AFFINITY_MASK 0xFF00FFFFFFULL

typedef struct {
	uint32 number;
	sint32 (*handler)(TargetCoreType *core, uint64 x1, uint64 x2, uint64 x3);
	std_bool ordered;
} PsciFunction;

static const PsciFunction *find_function(uint32 number);

static sint32 version(TargetCoreType *core, uint64 x1, uint64 x2, uint64 x3)
{
	(void)core;
	(void)x1;
	(void)x2;
	(void)x3;
	return 0x10001;
}

static sint32 migrate_info_type(TargetCoreType *core, uint64 x1, uint64 x2, uint64 x3)
{
	(void)core;
	(void)x1;
	(void)x2;
	(void)x3;
	return 2;
}

static sint32 features(TargetCoreType *core, uint64 number, uint64 x2, uint64 x3)
{
	(void)core;
	(void)x2;
	(void)x3;
	return (number != SMCCC_ARCH_FEATURES && find_function((uint32)number) != NULL) ? SUCCESS : NOT_SUPPORTED;
}

static sint32 arch_features(TargetCoreType *core, uint64 number, uint64 x2, uint64 x3)
{
	(void)core;
	(void)x2;
	(void)x3;
	return (number == SMCCC_VERSION || number == SMCCC_ARCH_FEATURES) ? SUCCESS : NOT_SUPPORTED;
}

static sint32 suspend(TargetCoreType *core, uint64 state, uint64 entry, uint64 context)
{
	(void)entry;
	(void)context;
	if (state != 0U) {	/* only standby, with all the other bits clear */
		return INVALID_PARAMETERS;
	}
	if (!a64_interrupt_pending(core)) {
		A64WaitForInterrupt(core);
	}
	return SUCCESS;
}

static void switch_off(TargetCoreType *core)
{
	core->power = ARMV8A_POWER_OFF;
	core->is_halt = TRUE;
	armv8a_interrupts_changed(core);
}

static sint32 cpu_off(TargetCoreType *core, uint64 x1, uint64 x2, uint64 x3)
{
	(void)x1;
	(void)x2;
	(void)x3;
	switch_off(core);
	core->device_accessed = TRUE;
	return SUCCESS;
}

static TargetCoreType *find_core(uint64 affinity)
{
	CpuType *cpu = &virtual_cpu;
	uint32 i;

	for (i = 0U; i < cpu->core_id_num; i++) {
		TargetCoreType *core = &cpu->cores[i].core;

		if ((core->reg.system[A64_SYSREG_MPIDR_EL1] & AFFINITY_MASK) == (affinity & AFFINITY_MASK)) {
			return core;
		}
	}
	return NULL;
}

static sint32 affinity_info(TargetCoreType *core, uint64 affinity, uint64 level, uint64 x3)
{
	TargetCoreType *target = find_core(affinity);

	(void)core;
	(void)x3;
	if ((level != 0U) || (target == NULL)) {
		return INVALID_PARAMETERS;
	}
	return (sint32)target->power;
}

static void start_core(TargetCoreType *core, uint64 entry, uint64 context)
{
	std_bool accessed = core->device_accessed;

	core->power = ARMV8A_POWER_STARTING;
	core->is_halt = TRUE;
	memset(&core->reg, 0, sizeof(core->reg));
	armv8a_reset_registers(core);
	core->reg.pc = entry;
	core->reg.x[0] = context;
	core->code_page = NULL;
	core->memory_window.valid = FALSE;
	core->event = FALSE;
	A64ClearExclusiveLocal(core);
	armv8a_system_loaded(core);
	/* The timer registers changed. Only the caller's batch ends. */
	armv8a_timer_changed(core);
	core->device_accessed = accessed;
}

static sint32 cpu_on(TargetCoreType *core, uint64 affinity, uint64 entry, uint64 context)
{
	TargetCoreType *target = find_core(affinity);

	core->device_accessed = TRUE;
	if (target == NULL) {
		return INVALID_PARAMETERS;
	}
	if ((entry & 3U) != 0U) {
		return INVALID_ADDRESS;
	}
	if (target->power == ARMV8A_POWER_ON) {
		return ALREADY_ON;
	}
	if (target->power == ARMV8A_POWER_STARTING) {
		return ON_PENDING;
	}
	start_core(target, entry, context);
	return SUCCESS;
}

static sint32 system_end(TargetCoreType *core, uint64 x1, uint64 x2, uint64 x3)
{
	CpuType *cpu = &virtual_cpu;
	uint32 i;

	(void)x1;
	(void)x2;
	(void)x3;
	core->device_accessed = TRUE;
	armv8a_device_tree_end((uint32)core->reg.x[0] == SYSTEM_OFF ? ARMV8A_REASON_OFF : 0U);
	for (i = 0U; i < cpu->core_id_num; i++) {
		switch_off(&cpu->cores[i].core);
	}
	return SUCCESS;
}

static const PsciFunction functions[] = {
	{ PSCI_VERSION, version, FALSE },
	{ CPU_SUSPEND, suspend, FALSE },
	{ CPU_SUSPEND | SMC64, suspend, FALSE },
	{ CPU_OFF, cpu_off, TRUE },
	{ CPU_ON, cpu_on, TRUE },
	{ CPU_ON | SMC64, cpu_on, TRUE },
	{ AFFINITY_INFO, affinity_info, TRUE },
	{ AFFINITY_INFO | SMC64, affinity_info, TRUE },
	{ MIGRATE_INFO_TYPE, migrate_info_type, FALSE },
	{ SYSTEM_OFF, system_end, TRUE },
	{ SYSTEM_RESET, system_end, TRUE },
	{ PSCI_FEATURES, features, FALSE },
	{ SMCCC_VERSION, version, FALSE },
	{ SMCCC_ARCH_FEATURES, arch_features, FALSE },
};

static const PsciFunction *find_function(uint32 number)
{
	uint32 i;

	for (i = 0U; i < sizeof(functions) / sizeof(functions[0]); i++) {
		if (functions[i].number == number) {
			return &functions[i];
		}
	}
	return NULL;
}

Std_ReturnType armv8a_psci_call(TargetCoreType *core)
{
	uint64 *x = core->reg.x;
	const PsciFunction *function = find_function((uint32)x[0]);
	sint32 result = NOT_SUPPORTED;

	if (function != NULL) {
		uint64 mask = (function->number & SMC64) ? UINT64_MAX : UINT32_MAX;

		if (function->ordered && !armv8a_in_order(core)) {
			return ARMV8A_E_ORDER;
		}
		result = function->handler(core, x[1] & mask, x[2] & mask, x[3] & mask);
	}
	if (core->power == ARMV8A_POWER_ON) {
		x[0] = (uint64)(sint64)result;
	}
	return STD_E_OK;
}

void armv8a_psci_attach(void)
{
	CpuType *cpu = &virtual_cpu;
	uint32 i;

	cpu->target_state.device.psci = TRUE;
	for (i = 1U; i < cpu->core_id_num; i++) {
		TargetCoreType *core = &cpu->cores[i].core;

		core->power = ARMV8A_POWER_OFF;
		/* The scheduler records the halt after the first batch. */
		core->is_halt = FALSE;
		armv8a_interrupts_changed(core);
	}
}

static void firmware_fields(TargetCoreType *core, const AthrillStateIo *io)
{
	ATHRILL_STATE_U32(io, core, power, ARMV8A_POWER_STARTING);
}

void armv8a_psci_state(const AthrillStateParts *parts)
{
	CpuType *cpu = &virtual_cpu;
	const AthrillStateIo *io;
	uint32 i;

	if (!cpu->target_state.device.psci) {
		return;
	}
	io = parts->begin(parts->context, "firmware", "", "arm,psci", 1U);
	if (io != NULL) {
		for (i = 0U; i < cpu->core_id_num; i++) {
			firmware_fields(&cpu->cores[i].core, io);
		}
		parts->end(parts->context);
	}
}
