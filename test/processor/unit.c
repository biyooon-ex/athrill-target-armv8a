/* Identification registers as MRS reads them at EL2. */
#include "../cpu_fixture.h"
#include "std_cpu_ops.h"
#include "arm_common/a64_profile.h"
#include "armv8a_system.h"
#include <stdio.h>

static uint32 failures;

static uint64 read_register(TargetCoreType *core, uint32 id)
{
	uint64 value = 0U;

	if (A64SystemRead(core, id, &value) != STD_E_OK) {
		fprintf(stderr, "core %u: cannot read register %u\n", (uint32)core->core_id, id);
		failures++;
	}
	return value;
}

static void check(TargetCoreType *core, uint32 id, uint64 expected)
{
	uint64 value = read_register(core, id);

	if (value != expected) {
		fprintf(stderr, "processor %u, core %u, register %u: %llx, expected %llx\n",
			(uint32)core->processor, (uint32)core->core_id, id, value, expected);
		failures++;
	}
}

static void test_processor(TargetCoreType *core, Armv8aProcessor processor)
{
	static const struct {
		uint32 midr;
		uint32 mpidr[2];	/* cores 0 and 3 */
		uint32 mmfr0;
		uint32 clidr;
		uint32 ctr;
		uint32 ccsidr[5];
		uint32 idcode;
	} expected[] = {
		[ARMV8A_CORTEX_A72] = {
			0x410FD083U, { 0x80000000U, 0x80000003U }, 0x1024U, 0x0A200023U, 0x8444C004U,
			{ 0x701FE00AU, 0x201FE012U, 0x707FE07AU, 0U, 0U }, 0x02U
		},
		[ARMV8A_CORTEX_A53] = {
			0x410FD034U, { 0x80000000U, 0x80000003U }, 0x1022U, 0x0A200023U, 0x84448004U,
			{ 0x700FE01AU, 0x201FE00AU, 0x701FE07AU, 0U, 0U }, 0x03U
		},
		[ARMV8A_CORTEX_A76] = {
			0x414FD0B1U, { 0x81000000U, 0x81000300U }, 0x1022U, 0xC3000123U, 0x8444C004U,
			{ 0x701FE01AU, 0x201FE01AU, 0x707FE03AU, 0U, 0x70FFE07AU }, 0x0BU
		},
	};
	uint32 mpidr = expected[processor].mpidr[core->core_id == 3U];
	uint32 i;

	armv8a_system_set_processor(core, processor);
	check(core, A64_SYSREG_MIDR_EL1, expected[processor].midr);
	check(core, A64_SYSREG_VPIDR_EL2, expected[processor].midr);
	check(core, A64_SYSREG_MPIDR_EL1, mpidr);
	check(core, A64_SYSREG_VMPIDR_EL2, mpidr);
	check(core, A64_SYSREG_ID_AA64MMFR0_EL1, expected[processor].mmfr0);
	check(core, A64_SYSREG_ID_AA64PFR0_EL1, aarch32_enabled ? 0x112U : 0x111U);
	check(core, A64_SYSREG_CLIDR_EL1, expected[processor].clidr);
	check(core, A64_SYSREG_CTR_EL0, expected[processor].ctr);
	check(core, A64_SYSREG_PMCR_EL0, 0x41003000U | (expected[processor].idcode << 16U));
	for (i = 0U; i < 5U; i++) {
		core->reg.system[A64_SYSREG_CSSELR_EL1] = i;
		check(core, A64_SYSREG_CCSIDR_EL1, expected[processor].ccsidr[i]);
	}
	core->reg.system[A64_SYSREG_CSSELR_EL1] = 5U;
	check(core, A64_SYSREG_CCSIDR_EL1, 0U);
}

int main(void)
{
	uint32 enabled;
	uint32 id;

	core_num = 4;
	virtual_cpu.core_id_num = 4U;
	cpu_init();
	for (id = 0U; id <= 3U; id += 3U) {
		TargetCoreType *core = &virtual_cpu.cores[id].core;

		for (enabled = 0U; enabled < 2U; enabled++) {
			aarch32_enabled = (enabled != 0U);
			cpu_reset(id);
			test_processor(core, ARMV8A_CORTEX_A72);
			test_processor(core, ARMV8A_CORTEX_A53);
			test_processor(core, ARMV8A_CORTEX_A76);
		}
	}
	armv8a_cpu_destroy();
	return failures ? 1 : 0;
}
