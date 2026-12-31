/* Processor identification, memory instructions and translation. */
#include "../cpu_fixture.h"
#include "std_cpu_ops.h"
#include "a64_exec.h"
#include "arm_common/a64_pseudo_mmu.h"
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
			0x414FD0B1U, { 0x81000000U, 0x81000300U }, 0x00101022U, 0xC3000123U, 0x8444C004U,
			{ 0x701FE01AU, 0x201FE01AU, 0x707FE03AU, 0U, 0x70FFE07AU }, 0x0BU
		},
	};
	uint32 mpidr = expected[processor].mpidr[core->core_id == 3U];
	uint32 granule = (processor == ARMV8A_CORTEX_A76) ? 14U : 12U;
	uint32 i;

	armv8a_system_set_processor(core, processor);
	check(core, A64_SYSREG_MIDR_EL1, expected[processor].midr);
	check(core, A64_SYSREG_VPIDR_EL2, expected[processor].midr);
	check(core, A64_SYSREG_MPIDR_EL1, mpidr);
	check(core, A64_SYSREG_VMPIDR_EL2, mpidr);
	check(core, A64_SYSREG_ID_AA64MMFR0_EL1, expected[processor].mmfr0);
	if ((a64_granule_bits(core, 2U, FALSE) != granule) || (a64_granule_bits(core, 1U, TRUE) != granule)) {
		fprintf(stderr, "processor %u: expected %u bits for TG0 = 2 and TG1 = 1\n", (uint32)processor, granule);
		failures++;
	}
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

#define CHECK(actual, expected) do { \
	uint64 got = (actual); \
	uint64 want = (expected); \
	if (got != want) { \
		fprintf(stderr, "%d: %s = %llx, expected %llx\n", __LINE__, #actual, got, want); \
		failures++; \
	} \
} while (0)

static Std_ReturnType execute(TargetCoreType *core, uint32 insn)
{
	return a64_find_executor(insn)(core, insn);
}

static void test_atomics(TargetCoreType *core)
{
	/* X0 is the address, W1/X1 the operand and W2/X2 the destination. */
	static const struct {
		uint32 word;
		uint64 before, operand, after, result;
	} cases[] = {
		{ 0x38BFC002U, 0xAB80U, 0U, 0xAB80U, 0x80U },	/* LDAPRB */
		{ 0x78BFC002U, 0xAB8001U, 0U, 0xAB8001U, 0x8001U },	/* LDAPRH */
		{ 0xB8BFC002U, 0x100000001ULL, 0U, 0x100000001ULL, 1U },	/* LDAPR W */
		{ 0xF8BFC002U, 0x100000001ULL, 0U, 0x100000001ULL, 0x100000001ULL },	/* LDAPR X */
		{ 0x38E10002U, 0xABFFU, 2U, 0xAB01U, 0xFFU },	/* LDADDALB */
		{ 0x78611002U, 0xABFFFFU, 0x8001U, 0xAB7FFEU, 0xFFFFU },	/* LDCLRLH */
		{ 0xB8A12002U, 5U, 3U, 6U, 5U },	/* LDEORA */
		{ 0xF8213002U, 5U, 0x100000002ULL, 0x100000007ULL, 5U },	/* LDSET */
		{ 0x38214002U, 0x80U, 1U, 1U, 0x80U },	/* LDSMAXB */
		{ 0x38215002U, 1U, 0x80U, 0x80U, 1U },	/* LDSMINB */
		{ 0x38216002U, 0x80U, 1U, 0x80U, 0x80U },	/* LDUMAXB */
		{ 0x38217002U, 1U, 0x80U, 1U, 1U },	/* LDUMINB */
		{ 0xF8E18002U, 11U, 42U, 42U, 11U },	/* SWPAL */
		{ 0xF821001FU, 11U, 42U, 53U, UINT64_MAX },	/* STADD (Rt = XZR) */
	};
	uint8 *data = &memory[0x3000U];
	uint64 *x = core->reg.x;
	uint32 i;

	x[0] = 0x3000U;
	for (i = 0U; i < sizeof(cases) / sizeof(cases[0]); i++) {
		armv8a_host_write(data, 8U, cases[i].before);
		x[1] = cases[i].operand;
		x[2] = UINT64_MAX;
		armv8a_system_set_processor(core, ARMV8A_CORTEX_A53);
		CHECK(execute(core, cases[i].word), STD_E_DECODE);
		armv8a_system_set_processor(core, ARMV8A_CORTEX_A72);
		CHECK(execute(core, cases[i].word), STD_E_DECODE);
		armv8a_system_set_processor(core, ARMV8A_CORTEX_A76);
		CHECK(execute(core, cases[i].word), STD_E_OK);
		CHECK(x[2], cases[i].result);
		CHECK(armv8a_host_read(data, 8U), cases[i].after);
	}

	/* CAS returns the old value in Rs, also on a failed comparison. */
	armv8a_host_write(data, 8U, 0x1234U);
	x[1] = 0x1134U;
	x[2] = 0x56U;
	CHECK(execute(core, 0x08E17C02U), STD_E_OK);	/* CASAB W1, W2, [X0] */
	CHECK(x[1], 0x34U);
	CHECK(armv8a_host_read(data, 8U), 0x1256U);
	CHECK(execute(core, 0xC8E1FC02U), STD_E_OK);	/* CASAL X1, X2, [X0] */
	CHECK(x[1], 0x1256U);
	CHECK(armv8a_host_read(data, 8U), 0x1256U);
	CHECK(execute(core, 0xC8E1FC02U), STD_E_OK);
	CHECK(armv8a_host_read(data, 8U), 0x56U);

	/* CASPAL X4, X5, X6, X7, [X0]: the high half differs on the first try. */
	armv8a_host_write(data + 8U, 8U, 2U);
	x[4] = 0x56U;
	x[5] = 1U;
	x[6] = 3U;
	x[7] = 4U;
	CHECK(execute(core, 0x4864FC06U), STD_E_OK);
	CHECK(x[4], 0x56U);
	CHECK(x[5], 2U);
	CHECK(armv8a_host_read(data, 8U), 0x56U);
	CHECK(armv8a_host_read(data + 8U, 8U), 2U);
	CHECK(execute(core, 0x4864FC06U), STD_E_OK);
	CHECK(armv8a_host_read(data, 8U), 3U);
	CHECK(armv8a_host_read(data + 8U, 8U), 4U);
	/* The W form compares a pair of 32-bit values and leaves the next word alone. */
	x[4] = 3U;
	x[5] = 0U;
	CHECK(execute(core, 0x08247C06U), STD_E_OK);
	CHECK(armv8a_host_read(data, 8U), 0x400000003ULL);
	CHECK(armv8a_host_read(data + 8U, 8U), 4U);
	core->reg.sp = x[0];
	CHECK(execute(core, 0xF83F83E1U), STD_E_OK);	/* SWP XZR, X1, [SP] */
	CHECK(x[1], 0x400000003ULL);
	CHECK(armv8a_host_read(data, 8U), 0U);
	CHECK(execute(core, 0x4865FC06U), STD_E_DECODE);	/* odd Rs */
	CHECK(execute(core, 0x4864FC07U), STD_E_DECODE);	/* odd Rt */
	CHECK(execute(core, 0xF8219002U), STD_E_DECODE);	/* reserved operation */
#ifdef ATHRILL_ENABLE_PARALLEL_CORES
	core->parallel = TRUE;
	CHECK(execute(core, 0xF8210002U), ARMV8A_E_ORDER);
	core->parallel = FALSE;
	CHECK(armv8a_host_read(data, 8U), 0U);
#endif
	x[0] += 8U;	/* aligned for a single X, misaligned for a pair */
	CHECK(execute(core, 0x4864FC06U), A64_E_EXCEPTION);
	CHECK(core->reg.system[A64_SYSREG_ESR_EL2] & 63U, A64_FSC_ALIGNMENT);
	CHECK(armv8a_host_read(data + 8U, 8U), 4U);
	x[0] = DEVICE;
	CHECK(execute(core, 0xF8210002U), A64_E_EXCEPTION);
	CHECK(core->reg.system[A64_SYSREG_ESR_EL2] & 63U, A64_FSC_EXTERNAL);
	CHECK(device_writes, 0U);
}

/* A single level 3 table maps two 16 KiB pages. Fetch each of their 4 KiB parts into the TLB. */
static void test_invalidation(TargetCoreType *core)
{
	uint32 i;

	armv8a_system_set_processor(core, ARMV8A_CORTEX_A76);
	core->reg.pstate.el = 1U;
	core->reg.system[A64_SYSREG_TCR_EL1] = 39U | (2U << 14U);
	core->reg.system[A64_SYSREG_TTBR0_EL1] = 0x4000U;
	core->reg.system[A64_SYSREG_SCTLR_EL1] = A64_SCTLR_M;
	armv8a_host_write(&memory[0x4000U], 8U, 0x8000U | A64_DESC_AF | A64_DESC_VALID | A64_DESC_TABLE);
	armv8a_host_write(&memory[0x4008U], 8U, 0xC000U | A64_DESC_AF | A64_DESC_VALID | A64_DESC_TABLE);
	for (i = 0U; i < 8U; i++) {
		core->reg.pc = i * ARMV8A_PAGE_SIZE;
		if ((armv8a_fetch_page(core) != STD_E_OK) || (core->code_physical != 0x8000U + core->reg.pc)) {
			fprintf(stderr, "16 KiB: fetch of part %u failed\n", i);
			failures++;
			return;
		}
	}
	if ((A64SystemWrite(core, A64_SYSOP_TLBI_VAE1, 2U) != STD_E_OK) || (core->code_address != ARMV8A_TLB_NONE)) {
		fprintf(stderr, "16 KiB: TLBI VAE1 failed\n");
		failures++;
	}
	for (i = 0U; i < 8U; i++) {
		Armv8aTlbEntry *entry = armv8a_tlb_entry(core, 1U, i * ARMV8A_PAGE_SIZE);

		if (((entry->page & ARMV8A_TLB_VALID) != 0U) != (i >= 4U)) {
			fprintf(stderr, "16 KiB: wrong TLB entry for part %u after TLBI VAE1\n", i);
			failures++;
		}
	}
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
	cpu_reset(0U);
	test_atomics(&virtual_cpu.cores[0].core);
	cpu_reset(0U);
	test_invalidation(&virtual_cpu.cores[0].core);
	armv8a_cpu_destroy();
	return failures ? 1 : 0;
}
