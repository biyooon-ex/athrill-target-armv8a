/* Raw instructions, with an A64 handler in the same memory as the user code. */
#include "../cpu_fixture.h"
#include "std_cpu_ops.h"
#include "arm_common/a64_pseudo_interrupt.h"
#include "arm_common/a64_pseudo_mmu.h"
#include "arm_common/arm_profile.h"
#include "armv8a_system.h"
#include "armv8a_tlb.h"
#include "a64_jit.h"
#include <stdio.h>
#include <string.h>

#define CODE 0x1000U
#define VBAR 0x2000U
#define USER 0x3000U
#define TABLES 0xD000U
#define A32 0x10U
#define THUMB 0x30U

static TargetCoreType *core;
static uint32 failures;

#define REG(name) core->reg.system[A64_SYSREG_##name]
#define CHECK(actual, expected) do { \
	uint64 got = (actual); \
	uint64 want = (expected); \
	if (got != want) { \
		fprintf(stderr, "%d: %s = %llx, expected %llx\n", __LINE__, #actual, got, want); \
		failures++; \
	} \
} while (0)

static void word(uint32 address, uint32 value)
{
	memcpy(&memory[address], &value, sizeof(value));
}

static void half(uint32 address, uint16 value)
{
	memcpy(&memory[address], &value, sizeof(value));
}

static void step(void)
{
	test_clock++;
	CHECK(cpu_supply_clock(0U), STD_E_OK);
	CHECK(core->instructions, test_clock);
	CHECK(virtual_cpu.cores[0].elaps, test_clock);
}

static void start(uint32 spsr, uint64 elr)
{
	cpu_reset(0U);
	virtual_cpu.cores[0].elaps = 0U;
	test_clock = 0U;
	core->reg.pstate.el = 1U;
	core->reg.pc = CODE;
	core->reg.sp = 0x8000U;
	core->reg.x[13] = 0x123456789ABCDEF0ULL;
	core->reg.x[14] = 0xFFFF000011112222ULL;
	REG(SP_EL0) = 0x9000U;
	REG(VBAR_EL1) = VBAR;
	REG(VBAR_EL2) = 0x4000U;
	REG(ELR_EL1) = elr;
	REG(SPSR_EL1) = spsr;
	core->exclusive.valid = TRUE;
	word(CODE, 0xD69F03E0U);	/* ERET */
	step();
}

static void exception(uint32 esr, uint32 elr, uint32 spsr)
{
	CHECK(core->reg.pc, VBAR + 0x600U);
	CHECK(core->vector, VBAR + 0x600U);
	CHECK(core->reg.pstate.mode, 0U);
	CHECK(core->reg.pstate.el, 1U);
	CHECK(core->reg.pstate.daif, 15U);
	CHECK(core->reg.sp, 0x8000U);
	CHECK(REG(SP_EL0), 0x9000U);
	CHECK(REG(ESR_EL1), esr);
	CHECK(REG(ELR_EL1), elr);
	CHECK(REG(SPSR_EL1), spsr);
}

static void test_return(void)
{
	uint32 mode;
	uint32 bit;

	start(A32, USER);
	CHECK(core->reg.pstate.il, 1U);
	CHECK(core->reg.pstate.el, 1U);
	aarch32_enabled = TRUE;
	for (mode = 0x11U; mode <= 0x1FU; mode++) {
		start(mode, USER);
		CHECK(core->reg.pstate.il, 1U);
		CHECK(core->reg.pstate.el, 1U);
	}
	start(0U, USER);
	CHECK(core->reg.pstate.mode, 0U);
	CHECK(core->reg.sp, 0x9000U);
	start(0x480A01D0U, 0x100003003ULL);
	CHECK(core->reg.pc, USER);
	CHECK(ArmPC(core), USER + 8U);
	CHECK(ArmAPSR(core), 0x480A0000U);
	CHECK(core->reg.pstate.daif, 7U);
	CHECK(cpu_get_sp(core), 0x9ABCDEF0U);
	CHECK(cpu_get_return_addr(core), 0x11112222U);
	CHECK(core->exclusive.valid, FALSE);
	CHECK(core->event, TRUE);
	CHECK(REG(SP_EL1), 0x8000U);
	ArmRWrite(core, 13U, 0x1234U);
	ArmAPSRWrite(core, 0xB805FFFFU);
	CHECK(a64_spsr_from_pstate(core), 0xB80501D0U);
	CHECK(core->reg.x[13], 0x1234U);
	CHECK(core->reg.x[14], 0xFFFF000011112222ULL);
	for (bit = 0U; bit < 32U; bit++) {
		uint32 mask = (1U << bit) & 0xF81F01C0U;

		start(THUMB | mask, USER + 3U);
		CHECK(core->reg.pc, USER + 2U);
		CHECK(a64_spsr_from_pstate(core), THUMB | mask);
	}
	start(0x4E0A9C30U, USER);
	CHECK(core->reg.pstate.it, 0x9FU);
	CHECK(a64_spsr_from_pstate(core), 0x4E0A9C30U);
	start(0x06009C10U, USER);
	CHECK(core->reg.pstate.it, 0U);
	start(0x00009030U, USER);
	CHECK(core->reg.pstate.it, 0U);
	REG(SCTLR_EL1) = 0x80U;
	CHECK(a32_restored_it(core, 0x06009C30U), 0U);
	CHECK(a32_restored_it(core, 0x00000830U), 8U);
	start(0x01000230U, USER);	/* J and E are RES0 */
	CHECK(a64_spsr_from_pstate(core), THUMB);
	start(THUMB | 0x200000U, USER);
	CHECK(core->reg.pstate.ss, 0U);
	start(THUMB | 0x100000U, USER);
	half(USER, 0x3001U);
	step();
	exception(0x3A000000U, USER, 0x100030U);
	cpu_reset(0U);
	core->reg.pc = CODE;
	REG(ELR_EL2) = USER + 1U;
	REG(SPSR_EL2) = THUMB;
	REG(HCR_EL2) = A64_HCR_TGE;
	CHECK(cpu_supply_clock(0U), STD_E_OK);
	CHECK(core->reg.pc, USER);
	CHECK(core->reg.pstate.mode, A32);
	CHECK(core->reg.pstate.thumb, 1U);
	CHECK(core->reg.pstate.el, 0U);
}

static void test_instructions(void)
{
	word(USER, 0x12800001U);	/* ADDNE r0, r0, #1 */
	word(USER + 4U, 0xE2800001U);	/* ADD r0, r0, #1 */
	word(USER + 8U, 0xE5912000U);	/* LDR r2, [r1] */
	word(USER + 12U, 0xEA000000U);	/* B to +20 */
	word(USER + 20U, 0xE12FFF33U);	/* BLX r3 */
	word(USER + 24U, 0xEFAB1234U);	/* SVC #0xab1234 */
	half(0x3100U, 0x3002U);		/* ADDS r0, #2 */
	half(0x3102U, 0x684CU);		/* LDR r4, [r1, #4] */
	half(0x3104U, 0xE000U);		/* B to 0x3108 */
	word(0x3108U, 0x0010F100U);	/* ADD.W r0, r0, #16 */
	word(0x310CU, 0x5008F8D1U);	/* LDR.W r5, [r1, #8] */
	word(0x3110U, 0xB801F000U);	/* B.W to 0x3116 */
	half(0x3116U, 0x4770U);		/* BX lr */
	word(0x5000U, 1U);
	word(0x5004U, 2U);
	word(0x5008U, 3U);
	start(0x480A0010U, USER);
	core->reg.x[0] = 0xFFFFFFFF0000000AU;
	core->reg.x[1] = 0x5000U;
	core->reg.x[3] = 0x3101U;
	step();
	CHECK(core->reg.x[0], 0xFFFFFFFF0000000AULL);
	step();
	step();
	step();
	step();
	CHECK(core->reg.pc, 0x3100U);
	CHECK(ArmPC(core), 0x3104U);
	CHECK(core->reg.x[14], USER + 24U);
	for (uint32 i = 0U; i < 7U; i++) {
		step();
	}
	CHECK(core->reg.pc, USER + 24U);
	CHECK(core->reg.pstate.thumb, 0U);
	CHECK(core->reg.x[0], 29U);
	CHECK(core->reg.x[2], 1U);
	CHECK(core->reg.x[4], 2U);
	CHECK(core->reg.x[5], 3U);
	step();
	exception(0x46001234U, USER + 28U, 0x080A0010U);
	CHECK(test_clock, 14U);

	half(USER, 0xBF08U);		/* IT EQ */
	half(USER + 2U, 0x6808U);	/* LDREQ r0, [r1] */
	half(USER + 4U, 0xDF56U);
	start(0x880A0030U, USER);
	core->reg.x[1] = 0xFFFFFFFFU;
	step();
	CHECK(core->reg.pstate.it, 8U);
	step();
	CHECK(core->reg.pstate.it, 0U);
	step();
	exception(0x44000056U, USER + 6U, 0x880A0030U);

	half(USER, 0xDE00U);
	start(THUMB, USER);
	step();
	exception(0x02000000U, USER, THUMB);
	half(USER, 0xBE12U);
	start(THUMB, USER);
	step();
	exception(0xE0000012U, USER, THUMB);
	word(USER, 0xE12ABC7DU);
	start(A32, USER);
	step();
	exception(0xE200ABCDU, USER, A32);
	half(USER, 0x4798U);		/* BLX r3 */
	word(0x3100U, 0xE12FFF1EU);	/* BX lr */
	half(USER + 2U, 0xDF00U);
	start(THUMB, USER);
	core->reg.x[3] = 0x3100U;
	step();
	CHECK(core->reg.x[14], USER + 3U);
	CHECK(core->reg.pstate.thumb, 0U);
	step();
	CHECK(core->reg.pc, USER + 2U);
	CHECK(core->reg.pstate.thumb, 1U);
	step();
	exception(0x44000000U, USER + 4U, THUMB);
	word(USER, 0xE7F000F0U);
	start(A32, USER);
	step();
	exception(0x02000000U, USER, A32);
	word(USER, 0xE1A00000U);	/* MOV r0, r0, outside the probe */
	start(A32, USER);
	CHECK(cpu_supply_clock(0U), STD_E_EXEC);
	CHECK(core->reg.pc, USER);
	CHECK(core->instructions, 1U);
}

static void map(uint32 page, uint32 physical, uint64 attributes)
{
	uint64 descriptor = physical | attributes | A64_DESC_VALID | A64_DESC_TABLE | A64_DESC_AF;

	memcpy(&memory[TABLES + 0x2000U + 8U * page], &descriptor, 8U);
}

static void translation(void)
{
	memset(&memory[TABLES], 0, 0x3000U);
	word(TABLES, (TABLES + 0x1000U) | 3U);
	word(TABLES + 0x1000U, (TABLES + 0x2000U) | 3U);
	map(3U, USER, A64_DESC_AP1 | A64_DESC_AP2);
	REG(TTBR0_EL1) = TABLES;
	REG(TCR_EL1) = 25U | A64_TCR_EPD1;
	REG(MAIR_EL1) = 0xFFU;
	REG(SCTLR_EL1) = A64_SCTLR_M;
}

static void test_faults(void)
{
	half(0x3FFEU, 0xDF11U);
	start(THUMB, 0x3FFEU);
	translation();
	step();
	exception(0x44000011U, 0x4000U, THUMB);
	half(0x3FFEU, 0xF100U);
	start(THUMB, 0x3FFEU);
	translation();
	step();
	exception(0x82000007U, 0x3FFEU, THUMB);
	CHECK(REG(FAR_EL1), 0x4000U);
	start(THUMB, 0x3FFEU);
	translation();
	map(4U, 0x6000U, A64_DESC_AP1 | A64_DESC_UXN);
	step();
	exception(0x8200000FU, 0x3FFEU, THUMB);
	CHECK(REG(FAR_EL1), 0x4000U);
	start(THUMB, 0x3FFEU);
	translation();
	map(4U, 0x6000U, A64_DESC_AP1);
	half(0x6000U, 0x0010U);
	step();
	CHECK(core->reg.pc, 0x4002U);
	CHECK(core->reg.x[0], 16U);
	start(THUMB, 0x3FFEU);
	translation();
	map(4U, 0x6000U, A64_DESC_AP1);
	half(0x6000U, 0x0010U);
	core->reg.x[0] = 0xFFFFFFF0U;
	step();
	CHECK(core->reg.x[0], 0U);

	half(USER, 0x6808U);	/* LDREQ r0, [r1] in an IT block */
	start(0x40000830U, USER);
	translation();
	map(4U, 0x4000U, 0U);
	core->reg.x[1] = 0x4000U;
	step();
	exception(0x9200000FU, USER, 0x40000830U);
	CHECK(REG(FAR_EL1), 0x4000U);
	start(THUMB, USER);
	REG(SCTLR_EL1) = 2U;
	core->reg.x[1] = 0x5001U;
	step();
	exception(0x92000021U, USER, THUMB);
	CHECK(REG(FAR_EL1), 0x5001U);
	start(THUMB, USER);
	core->reg.x[1] = 0x90000U;
	step();
	exception(0x92000010U, USER, THUMB);
	CHECK(REG(FAR_EL1), 0x90000U);
	start(THUMB, USER);
	translation();
	map(0xFFFFFU & 511U, 0x7000U, A64_DESC_AP1);
	word(TABLES + 0x1000U + 511U * 8U, (TABLES + 0x2000U) | 3U);
	word(TABLES + 3U * 8U, (TABLES + 0x1000U) | 3U);
	map(0U, 0x8000U, A64_DESC_AP1);
	half(0x7FFEU, 0x1234U);
	half(0x8000U, 0x5678U);
	core->reg.x[1] = 0xFFFFFFFEU;
	step();
	CHECK(core->reg.x[0], 0x56781234U);
}

static void test_interrupts(void)
{
	static const uint32 lines[] = { A64_INTERRUPT_IRQ, A64_INTERRUPT_FIQ, A64_INTERRUPT_SERROR };
	static const uint32 offsets[] = { 0x680U, 0x700U, 0x780U };
	uint32 i;

	start(0x480A0830U, USER);
	core->interrupt_lines = A64_INTERRUPT_FIQ | A64_INTERRUPT_IRQ;
	armv8a_interrupts_changed(core);
	word(VBAR + 0x700U, 0x91000400U);
	step();
	CHECK(core->vector, VBAR + 0x700U);
	CHECK(REG(SPSR_EL1), 0x480A0830U);
	CHECK(REG(ELR_EL1), USER);
	CHECK(core->reg.x[0], 1U);
	for (i = 0U; i < 3U; i++) {
		start(0x480A0830U, USER);
		word(VBAR + offsets[i], 0x91000400U);	/* ADD x0, x0, #1 */
		REG(HCR_EL2) = (uint64)lines[i] << 3U | (uint64)lines[i] << 6U;
		armv8a_interrupts_changed(core);
		step();
		CHECK(core->vector, VBAR + offsets[i]);
		CHECK(REG(ELR_EL1), USER);
		CHECK(REG(SPSR_EL1), 0x480A0830U);
		CHECK(core->reg.x[0], 1U);
		CHECK(core->reg.pc, VBAR + offsets[i] + 4U);
		if (lines[i] == A64_INTERRUPT_SERROR) {
			CHECK(REG(ESR_EL1), 0xBE000000U);
			CHECK(REG(HCR_EL2) & A64_HCR_VSE, 0U);
		}
	}
	start(0x480A08F0U, USER);
	REG(HCR_EL2) = A64_HCR_IMO;
	core->interrupt_lines = A64_INTERRUPT_IRQ;
	armv8a_interrupts_changed(core);
	word(0x4480U, 0x91000400U);
	step();
	CHECK(core->vector, 0x4480U);
	CHECK(REG(ELR_EL2), USER);
	CHECK(REG(SPSR_EL2), 0x480A08F0U);
	CHECK(core->reg.pstate.el, 2U);
	half(USER, 0xDF99U);
	start(THUMB, USER);
	REG(HCR_EL2) = A64_HCR_TGE;
	step();
	CHECK(core->vector, 0x4400U);
	CHECK(REG(ESR_EL2), 0x44000099U);
	CHECK(REG(ELR_EL2), USER + 2U);
}

static void test_order(void)
{
	uint64 executed;
	CpuBatchEndType end;

	half(USER, 0x6808U);
	start(0x40000830U, USER);
	core->reg.x[1] = DEVICE;
	CHECK(cpu_supply_clocks_in_order(0U, 1U, test_clock, &test_clock, &executed, &end), STD_E_OK);
	CHECK(end, CpuBatchEnd_ORDER);
	CHECK(executed, 0U);
	CHECK(test_clock, 1U);
	CHECK(core->reg.pc, USER);
	CHECK(core->reg.pstate.it, 8U);
	CHECK(cpu_supply_clocks_in_order(0U, 1U, test_clock + 1U, &test_clock, &executed, &end), STD_E_OK);
	CHECK(end, CpuBatchEnd_DEVICE);
	CHECK(executed, 1U);
	CHECK(core->reg.pstate.it, 0U);
	CHECK(core->reg.x[0], 2U);
}

#ifdef ATHRILL_ENABLE_JIT
static void test_jit(void)
{
	uint64 executed;
	uint64 aarch32_blocks = 0U;
	uint32 batch;
	std_bool begin = TRUE;
	Std_ReturnType err = STD_E_OK;

	word(USER, 0x14000002U);	/* A64 B to USER+8 or a failed NE predicate */
	word(USER + 4U, 0xEF000055U);
	word(VBAR + 0x600U, 0xD5184030U);	/* MSR ELR_EL1, x16 */
	word(VBAR + 0x604U, 0xD69F03E0U);
	start(0U, USER);
	CHECK(armv8a_fetch_page(core), STD_E_OK);
	CHECK(a64_jit_run(core, 8U, &test_clock, &begin, &err), 1U);
	CHECK(core->reg.pc, USER + 8U);
	CHECK(core->jit_map[0][3] != NULL, TRUE);
	a64_take_exception(core, 1U, USER, 0U);
	core->reg.pc = CODE;
	REG(SPSR_EL1) = 0x40000010U;
	core->instructions = 0U;
	virtual_cpu.cores[0].elaps = 0U;
	test_clock = 0U;
	step();
	aarch32_blocks += a64_jit_run(core, 8U, &test_clock, &begin, &err);
	CHECK(aarch32_blocks, 0U);
	CHECK(core->reg.pc, USER);
	CHECK(test_clock, 1U);
	core->reg.x[16] = USER;
	for (batch = 1U; batch <= 16U; batch++) {
		uint32 left = 40U;

		while (left != 0U) {
			uint32 count = (left < batch) ? left : batch;

			CHECK(cpu_supply_clocks(0U, count, &test_clock, &executed), STD_E_OK);
			CHECK(executed, count);
			left -= count;
		}
		CHECK(core->reg.pc, USER);
		CHECK(core->reg.pstate.mode, A32);
		CHECK(REG(ESR_EL1), 0x46000055U);
		CHECK(test_clock, 1U + 40U * batch);
		CHECK(core->instructions, test_clock);
		CHECK(virtual_cpu.cores[0].elaps, test_clock);
	}
}
#endif

int main(void)
{
	virtual_cpu.core_id_num = 1U;
	cpu_init();
	core = &virtual_cpu.cores[0].core;
	test_return();
	test_instructions();
	test_faults();
	test_interrupts();
	test_order();
#ifdef ATHRILL_ENABLE_JIT
	test_jit();
#endif
	armv8a_cpu_destroy();
	return failures ? 1 : 0;
}
