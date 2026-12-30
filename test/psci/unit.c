/* SMC through the instruction decoder, with a Cortex-A76 on each core. */
#include "../cpu_fixture.h"
#include "std_cpu_ops.h"
#include "armv8a_psci.h"
#include "armv8a_system.h"
#include "arm_common/a64_pseudo_exception.h"
#include "device_tree.h"
#include <stdio.h>
#include <string.h>

#define SMC 0xD4000063U	/* SMC #3 */
#define GARBAGE 0xDEADBEEF00000000ULL
#define ENTRY 0x1000U
#define TARGET 0x200U
#define CPU_ON 0x84000003U
#define CPU_ON64 0xC4000003U
#define AFFINITY 0x84000004U
#define AFFINITY64 0xC4000004U

static uint32 failures;

#define CHECK(actual, expected) do { \
	uint64 got = (actual); \
	uint64 want = (expected); \
	if (got != want) { \
		fprintf(stderr, "%d: %s = %llx, expected %llx\n", __LINE__, #actual, got, want); \
		failures++; \
	} \
} while (0)

static TargetCoreType *core(uint32 id)
{
	return &virtual_cpu.cores[id].core;
}

static void prepare(TargetCoreType *caller, uint64 number, uint64 x1, uint64 x2, uint64 x3)
{
	caller->reg.pc = 0U;
	caller->reg.x[0] = number;
	caller->reg.x[1] = x1;
	caller->reg.x[2] = x2;
	caller->reg.x[3] = x3;
	caller->device_accessed = FALSE;
}

static uint64 call(uint64 number, uint64 x1, uint64 x2, uint64 x3)
{
	TargetCoreType *caller = core(0U);
	CpuRegisterType before;

	prepare(caller, number, x1, x2, x3);
	before = caller->reg;
	CHECK(cpu_supply_clock(0U), STD_E_OK);
	before.pc += 4U;
	before.x[0] = caller->reg.x[0];
	CHECK(memcmp(&before, &caller->reg, sizeof(before)), 0U);
	return caller->reg.x[0];
}

static void exceptions(void)
{
	TargetCoreType *caller = core(0U);

	prepare(caller, 0x84000000U, 0U, 0U, 0U);
	CHECK(cpu_supply_clock(0U), STD_E_OK);
	CHECK(caller->reg.system[A64_SYSREG_ESR_EL2] >> 26U, A64_EC_UNKNOWN);
	armv8a_psci_attach();
	cpu_reset(0U);
	caller->reg.pstate.el = 0U;
	caller->reg.pstate.sp = 0U;
	CHECK(cpu_supply_clock(0U), STD_E_OK);
	CHECK(caller->reg.system[A64_SYSREG_ESR_EL1] >> 26U, A64_EC_UNKNOWN);
	cpu_reset(0U);
	caller->reg.pstate.el = 1U;
	caller->reg.system[A64_SYSREG_HCR_EL2] |= A64_HCR_TSC;
	CHECK(cpu_supply_clock(0U), STD_E_OK);
	CHECK(caller->reg.system[A64_SYSREG_ESR_EL2] >> 26U, A64_EC_SMC);
	CHECK(caller->reg.system[A64_SYSREG_ESR_EL2] & 0xFFFFU, 3U);
	CHECK(caller->reg.system[A64_SYSREG_ELR_EL2], 0U);
	caller->reg.pstate.el = 1U;
	caller->reg.system[A64_SYSREG_HCR_EL2] &= ~A64_HCR_TSC;
	CHECK(call(0x84000000U, 0U, 0U, 0U), 0x10001U);
	cpu_reset(0U);
}

static void features(void)
{
	static const uint32 supported[] = {
		0x84000000U, 0x84000001U, 0xC4000001U, 0x84000002U, CPU_ON, CPU_ON64, AFFINITY, AFFINITY64,
		0x84000006U, 0x84000008U, 0x84000009U, 0x8400000AU, 0x80000000U
	};
	uint32 i;

	CHECK(call(GARBAGE | 0x84000000U, 1U, 2U, 3U), 0x10001U);
	CHECK(call(0x80000000U, 0U, 0U, 0U), 0x10001U);
	CHECK(call(0x84000006U, 0U, 0U, 0U), 2U);
	for (i = 0U; i < sizeof(supported) / sizeof(supported[0]); i++) {
		CHECK(call(0x8400000AU, GARBAGE | supported[i], 0U, 0U), 0U);
	}
	CHECK(call(0x8400000AU, 0x84000005U, 0U, 0U), -1);
	CHECK(call(0x8400000AU, 0x80000001U, 0U, 0U), -1);
	CHECK(call(0x80000001U, GARBAGE | 0x80000000U, 0U, 0U), 0U);
	CHECK(call(0x80000001U, 0x80000001U, 0U, 0U), 0U);
	CHECK(call(0x80000001U, 0x84000000U, 0U, 0U), -1);
	CHECK(call(0xFFFFFFFFU, 0U, 0U, 0U), -1);
}

static void standby(void)
{
	TargetCoreType *caller = core(0U);

	CHECK(call(0x84000001U, 1U, 0U, 0U), -2);
	CHECK(call(0xC4000001U, 1U << 16U, 0U, 0U), -2);
	CHECK(call(0xC4000001U, GARBAGE, 0U, 0U), -2);
	CHECK(call(0x84000001U, GARBAGE, GARBAGE, GARBAGE), 0U);
	CHECK(cpu_is_halt(0U), TRUE);
	CHECK(cpu_is_woken(0U), FALSE);
	caller->interrupt_lines = 2U;
	armv8a_interrupts_changed(caller);
	CHECK(cpu_is_woken(0U), TRUE);
	CHECK(call(0xC4000001U, 0U, 0U, 0U), 0U);
	CHECK(cpu_is_halt(0U), FALSE);
	caller->interrupt_lines = 0U;
	armv8a_interrupts_changed(caller);
}

static void ordered(void)
{
	static const uint32 numbers[] = { CPU_ON, CPU_ON64, AFFINITY, AFFINITY64, 0x84000002U, 0x84000008U, 0x84000009U };
	uint32 i;

	for (i = 0U; i < sizeof(numbers) / sizeof(numbers[0]); i++) {
		CpuBatchEndType end;
		uint64 executed;

		prepare(core(0U), numbers[i], TARGET, ENTRY, 77U);
		CHECK(cpu_supply_clocks_in_order(0U, 1U, test_clock, &test_clock, &executed, &end), STD_E_OK);
		CHECK(executed, 0U);
		CHECK(end, CpuBatchEnd_ORDER);
		CHECK(core(0U)->reg.pc, 0U);
		CHECK(core(0U)->reg.x[0], numbers[i]);
		CHECK(core(0U)->device_accessed, FALSE);
		CHECK(core(0U)->power, ARMV8A_POWER_ON);
		CHECK(core(2U)->power, ARMV8A_POWER_OFF);
	}
}

static void start(void)
{
	TargetCoreType *target = core(2U);
	CpuRegisterType reset = target->reg;
	CpuBatchEndType end;
	uint64 executed;
	uint32 id;

	for (id = 1U; id < 4U; id++) {
		CHECK(cpu_is_halt(id), FALSE);
		CHECK(cpu_supply_clocks_in_order(id, 1U, test_clock, &test_clock, &executed, &end), STD_E_OK);
		CHECK(executed, 0U);
		CHECK(cpu_is_halt(id), TRUE);
	}
	CHECK(call(AFFINITY, 0U, 0U, 0U), 0U);
	CHECK(call(AFFINITY, GARBAGE | TARGET, GARBAGE, 0U), 1U);
	CHECK(call(AFFINITY64, TARGET, 1U, 0U), -2);
	CHECK(call(AFFINITY64, 2U, 0U, 0U), -2);
	CHECK(call(CPU_ON64, 2U, ENTRY, 0U), -2);
	CHECK(call(CPU_ON64, TARGET, ENTRY + 1U, 0U), -9);
	CHECK(call(CPU_ON, 0U, ENTRY, 0U), -4);
	ordered();
	target->reg.x[30] = 99U;
	target->reg.v[5].part[1] = 42U;
	target->reg.sp = 12U;
	target->reg.sp_el2 = 16U;
	target->reg.flags.z = 1U;
	target->reg.pstate.el = 1U;
	target->reg.pstate.daif = 0U;
	target->reg.system[A64_SYSREG_SCTLR_EL2] |= 1U;
	target->reg.system[A64_SYSREG_CNTP_CTL_EL0] = 1U;
	target->reg.system[A64_SYSREG_TCR_EL2] = UINT64_MAX;
	target->event = TRUE;
	target->exclusive.valid = TRUE;
	target->tlb[1][0].page = ARMV8A_TLB_VALID;
	target->code_address = 0U;
	target->memory_window.valid = TRUE;
	target->instructions = 17U;
	target->interrupt_lines = 2U;
	target->timer_lines = 1U;
	armv8a_interrupts_changed(target);
	CHECK(target->interrupts, FALSE);
	CHECK(cpu_is_woken(2U), FALSE);
	CHECK(call(CPU_ON, GARBAGE | TARGET, GARBAGE | ENTRY, GARBAGE | 77U), 0U);
	CHECK(core(0U)->device_accessed, TRUE);
	CHECK(call(AFFINITY64, TARGET, 0U, 0U), 2U);
	CHECK(call(CPU_ON64, TARGET, ENTRY, 99U), -5);
	reset.pc = ENTRY;
	reset.x[0] = 77U;
	CHECK(memcmp(&target->reg, &reset, sizeof(reset)), 0U);
	CHECK(target->instructions, 17U);
	CHECK(target->timer_lines, 0U);
	CHECK(target->interrupt_lines, 2U);
	CHECK(target->interrupts, FALSE);
	CHECK(target->event, FALSE);
	CHECK(target->exclusive.valid, FALSE);
	CHECK(target->tlb[1][0].page, 0U);
	CHECK(target->code_address, ARMV8A_TLB_NONE);
	CHECK(target->memory_window.valid, FALSE);
	CHECK(cpu_is_woken(2U), TRUE);
}

static AthrillStateIo io;
static uint32 saved[4];
static uint32 index_of_core;
static std_bool refused;

static uint64_t value(void *context, const char *name, AthrillStateType type, void *field, uint64_t most)
{
	uint32 *slot = &saved[index_of_core++];

	(void)context;
	CHECK(strcmp(name, "power"), 0U);
	CHECK(type, ATHRILL_STATE_TYPE_U32);
	if (io.mode == ATHRILL_STATE_SAVE) {
		memcpy(slot, field, sizeof(*slot));
	}
	if (*slot > most) {
		refused = TRUE;
		return 0U;
	}
	if (io.mode == ATHRILL_STATE_LOAD) {
		memcpy(field, slot, sizeof(*slot));
	}
	return *slot;
}

static const AthrillStateIo *begin(void *context, const char *kind, const char *name, const char *type, uint32 version)
{
	(void)context;
	CHECK(strcmp(kind, "firmware"), 0U);
	CHECK(strcmp(name, ""), 0U);
	CHECK(strcmp(type, "arm,psci"), 0U);
	CHECK(version, 1U);
	index_of_core = 0U;
	return &io;
}

static void end(void *context)
{
	(void)context;
	CHECK(index_of_core, 4U);
}

static void snapshot(void)
{
	AthrillStateParts parts = { .begin = begin, .end = end };
	uint32 id;

	io.value = value;
	parts.mode = io.mode = ATHRILL_STATE_SAVE;
	armv8a_psci_state(&parts);
	CHECK(saved[1], ARMV8A_POWER_OFF);
	CHECK(saved[2], ARMV8A_POWER_STARTING);
	core(1U)->power = ARMV8A_POWER_ON;
	core(2U)->power = ARMV8A_POWER_OFF;
	parts.mode = io.mode = ATHRILL_STATE_LOAD;
	armv8a_psci_state(&parts);
	for (id = 0U; id < 4U; id++) {
		armv8a_system_loaded(core(id));
	}
	CHECK(core(1U)->power, ARMV8A_POWER_OFF);
	CHECK(core(2U)->power, ARMV8A_POWER_STARTING);
	CHECK(cpu_is_woken(2U), TRUE);
	CHECK(refused, FALSE);
	saved[1] = 3U;
	parts.mode = io.mode = ATHRILL_STATE_CHECK;
	armv8a_psci_state(&parts);
	CHECK(refused, TRUE);
}

static void restart(void)
{
	TargetCoreType *target = core(2U);
	CpuBatchEndType end;
	uint64 executed;
	uint32 insn = 0xD503201FU;	/* NOP */

	memcpy(&memory[ENTRY], &insn, sizeof(insn));
	CHECK(cpu_supply_clocks_in_order(2U, 1U, test_clock + 1U, &test_clock, &executed, &end), STD_E_OK);
	CHECK(executed, 1U);
	CHECK(target->instructions, 18U);
	CHECK(target->interrupts, TRUE);
	CHECK(call(AFFINITY, TARGET, 0U, 0U), 0U);
	prepare(target, 0x84000002U, 0U, 0U, 0U);
	CHECK(cpu_supply_clocks_in_order(2U, 2U, test_clock + 1U, &test_clock, &executed, &end), STD_E_OK);
	CHECK(executed, 1U);
	CHECK(end, CpuBatchEnd_DEVICE);
	CHECK(cpu_is_halt(2U), TRUE);
	CHECK(cpu_is_woken(2U), FALSE);
	CHECK(target->interrupts, FALSE);
	CHECK(call(AFFINITY, TARGET, 0U, 0U), 1U);
	CHECK(call(CPU_ON64, TARGET, GARBAGE | ENTRY, GARBAGE | 9U), 0U);
	CHECK(target->reg.pc, GARBAGE | ENTRY);
	CHECK(target->reg.x[0], GARBAGE | 9U);
}

static void shutdown(uint32 number, uint32 reason)
{
	uint32 id;

	prepare(core(0U), number, 0U, 0U, 0U);
	CHECK(cpu_supply_clock(0U), STD_E_OK);
	CHECK(end_reason, reason);
	CHECK(core(0U)->device_accessed, TRUE);
	for (id = 0U; id < 4U; id++) {
		CHECK(core(id)->power, ARMV8A_POWER_OFF);
		CHECK(cpu_is_halt(id), TRUE);
		CHECK(cpu_is_woken(id), FALSE);
	}
}

int main(void)
{
	uint32 insn = SMC;
	uint32 id;

	memcpy(memory, &insn, sizeof(insn));
	core_num = 4;
	virtual_cpu.core_id_num = 4U;
	cpu_init();
	exceptions();
	for (id = 0U; id < 4U; id++) {
		armv8a_system_set_processor(core(id), ARMV8A_CORTEX_A76);
		armv8a_system_set_counter_frequency(core(id), 12345678U);
	}
	features();
	standby();
	start();
	snapshot();
	restart();
	shutdown(0x84000008U, ARMV8A_REASON_OFF);
	cpu_reset(0U);
	shutdown(0x84000009U, 0U);
	armv8a_cpu_destroy();
	return failures ? 1 : 0;
}
