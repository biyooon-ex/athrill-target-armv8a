/* Raw instructions, with an A64 handler in the same memory as the user code. */
#include "../cpu_fixture.h"
#include "std_cpu_ops.h"
#include "arm_common/a64_pseudo_interrupt.h"
#include "arm_common/a64_pseudo_mmu.h"
#include "arm_common/arm_profile.h"
#include "armv8a_system.h"
#include "armv8a_tlb.h"
#include "a64_jit.h"
#include "thumb_exec.h"
#include "aarch32_fp.h"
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
	start(0x01000230U, USER);	/* J is RES0 */
	CHECK(a64_spsr_from_pstate(core), THUMB | 0x200U);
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
	word(USER, 0xE1A00000U);	/* MOV r0, r0 */
	start(A32, USER);
	step();
	CHECK(core->reg.pc, USER + 4U);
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
	CHECK(ArmMemU_W(core, 0xFFFFFFFEU, 4U, 0xAABBCCDDU), STD_E_OK);
	CHECK(memory[0x7FFEU], 0xDDU);
	CHECK(memory[0x8001U], 0xAAU);
}

static void thumb_word(uint32 address, uint32 insn)
{
	half(address, (uint16)(insn >> 16U));
	half(address + 2U, (uint16)insn);
}

static uint32 read_word(uint32 address)
{
	uint32 value;

	memcpy(&value, &memory[address], sizeof(value));
	return value;
}

static void test_arithmetic(void)
{
	static const struct {
		uint32 insn, x, y, flags, result, apsr;
	} cases[] = {
		{ 0x3001U, 0x7FFFFFFFU, 0U, 0U, 0x80000000U, 0x90000000U },
		{ 0x3001U, 0xFFFFFFFFU, 0U, 0U, 0U, 0x60000000U },
		{ 0x3801U, 0U, 0U, 0U, 0xFFFFFFFFU, 0x80000000U },
		{ 0x4148U, 0xFFFFFFFFU, 0U, 0x20000000U, 0U, 0x60000000U },
		{ 0x4188U, 0U, 0U, 0U, 0xFFFFFFFFU, 0x80000000U },
		{ 0x4088U, 1U, 31U, 0U, 0x80000000U, 0x80000000U },
		{ 0x4088U, 1U, 32U, 0U, 0U, 0x60000000U },
		{ 0x4088U, 1U, 255U, 0U, 0U, 0x40000000U },
		{ 0x40C8U, 0x80000000U, 32U, 0U, 0U, 0x60000000U },
		{ 0x4108U, 0x80000000U, 255U, 0U, 0xFFFFFFFFU, 0xA0000000U },
		{ 0x41C8U, 0x80000001U, 0U, 0U, 0x80000001U, 0x80000000U },
		{ 0x41C8U, 0x80000001U, 32U, 0U, 0x80000001U, 0xA0000000U },
		{ 0xEA5F0031U, 0U, 3U, 0x30000000U, 0x80000001U, 0xB0000000U },
		{ 0xF05F4000U, 0U, 0U, 0x10000000U, 0x80000000U, 0xB0000000U },
		{ 0xF05010ABU, 0U, 0U, 0x20000000U, 0x00AB00ABU, 0x20000000U },
		{ 0xEB500001U, 0x7FFFFFFFU, 0U, 0x20000000U, 0x80000000U, 0x90000000U },
		{ 0xFB90F0F1U, 0x80000000U, 0xFFFFFFFFU, 0U, 0x80000000U, 0U },
		{ 0xFBB0F0F1U, 42U, 0U, 0x80000000U, 0U, 0x80000000U },
		{ 0xFA80F081U, 0x7FFFFFFFU, 1U, 0U, 0x7FFFFFFFU, 0x08000000U },
		{ 0xFA80F001U, 0x7F01FF80U, 0x0101FF80U, 0U, 0x8002FE00U, 0x000C0000U },
		{ 0xF3000007U, 0x100U, 0U, 0U, 127U, 0x08000000U },
		{ 0xF360200FU, 0x12345678U, 0U, 0U, 0x12347878U, 0U },
		{ 0xFA91F0A1U, 0U, 0x80000001U, 0U, 0x80000001U, 0U },
	};
	uint32 i;

	for (i = 0U; i < sizeof(cases) / sizeof(cases[0]); i++) {
		uint32 insn = cases[i].insn;

		if (insn > 0xFFFFU) {
			thumb_word(USER, insn);
		}
		else {
			half(USER, (uint16)insn);
		}
		start(THUMB | cases[i].flags, USER);
		core->reg.x[0] = cases[i].x;
		core->reg.x[1] = cases[i].y;
		step();
		CHECK(core->reg.x[0], cases[i].result);
		CHECK(ArmAPSR(core), cases[i].apsr);
	}
}

static void test_arm_arithmetic(void)
{
	static const struct {
		uint32 insn, x, y, flags, result, apsr;
	} cases[] = {
		{ 0xE2900001U, 0x7FFFFFFFU, 0U, 0U, 0x80000000U, 0x90000000U },
		{ 0xE2B00000U, 0xFFFFFFFFU, 0U, ARM_APSR_C, 0U, 0x60000000U },
		{ 0xE2F00000U, 0U, 0U, 0U, 0xFFFFFFFFU, 0x80000000U },
		{ 0xE2F00000U, 0x80000000U, 0U, ARM_APSR_C, 0x80000000U, 0x90000000U },
		{ 0xE1B00110U, 1U, 32U, 0U, 0U, 0x60000000U },
		{ 0xE1B00110U, 1U, 33U, 0U, 0U, 0x40000000U },
		{ 0xE1B00170U, 0x80000001U, 0U, 0U, 0x80000001U, 0x80000000U },
		{ 0xE1B00170U, 0x80000001U, 32U, 0U, 0x80000001U, 0xA0000000U },
		{ 0xE1B00060U, 3U, 0U, ARM_APSR_C, 0x80000001U, 0xA0000000U },
		{ 0xE3B00102U, 0U, 0U, 0U, 0x80000000U, 0xA0000000U },
		{ 0xE1420043U, 0U, 0U, 0U, 0x641C1F5CU, 0U },
		{ 0xE1420243U, 0U, 0U, 0U, 0x09C50B11U, 0U },
	};
	uint32 i;

	for (i = 0U; i < sizeof(cases) / sizeof(cases[0]); i++) {
		word(USER, cases[i].insn);
		start(A32 | cases[i].flags, USER);
		core->reg.x[0] = cases[i].x;
		core->reg.x[1] = cases[i].y;
		core->reg.x[2] = 0xFFFFFFFFU;
		core->reg.x[3] = 0x34333231U;
		step();
		CHECK(core->reg.x[0], cases[i].result);
		CHECK(ArmAPSR(core), cases[i].apsr);
	}
}

static void test_arm_control(void)
{
	static const uint32 unsupported[] = {
		0xEE0D0F70U, 0xEE300900U, 0xF3B00302U, 0xE8D10005U, 0xE8F18005U,
		0xE8C10005U, 0xE1B0F000U, 0xE14F0000U, 0x01200070U,
	};
	uint32 i;

	for (i = 0U; i < sizeof(unsupported) / sizeof(unsupported[0]); i++) {
		word(USER, unsupported[i]);
		start(A32, USER);
		step();
		exception(0x02000000U, USER, A32);
	}
	word(USER, 0x0E1D0F70U);	/* Failed EQ on CP15. */
	start(A32, USER);
	step();
	CHECK(core->reg.pc, USER + 4U);
	word(USER, 0xE1A0000FU);	/* MOV r0, pc */
	word(USER + 4U, 0xE581F000U);	/* STR pc, [r1] */
	word(USER + 8U, 0xE591F004U);	/* LDR pc, [r1, #4] */
	word(0x5004U, USER + 17U);
	start(A32, USER);
	core->reg.x[1] = 0x5000U;
	step();
	CHECK(core->reg.x[0], USER + 8U);
	step();
	CHECK(read_word(0x5000U), USER + 12U);
	step();
	CHECK(core->reg.pc, USER + 16U);
	CHECK(core->reg.pstate.thumb, 1U);

	word(USER, 0xFB000000U);	/* BLX to Thumb at PC + 2 */
	thumb_word(USER + 10U, 0xF000E802U);	/* BLX from a halfword boundary */
	start(A32, USER);
	step();
	CHECK(core->reg.pc, USER + 10U);
	CHECK(core->reg.x[14], USER + 4U);
	CHECK(core->reg.pstate.thumb, 1U);
	step();
	CHECK(core->reg.pc, USER + 16U);
	CHECK(core->reg.x[14], USER + 15U);
	CHECK(core->reg.pstate.thumb, 0U);

	word(USER, 0xE32CF20AU);	/* MSR APSR_nzcvqg, #0xa0000000 */
	word(USER + 4U, 0xE10F0000U);	/* MRS r0, CPSR */
	start(A32 | 0x580F0000U, USER);
	step();
	step();
	CHECK(core->reg.x[0], 0xA0000010U);
	half(USER, 0xBF30U);
	start(THUMB | ARM_APSR_Z | 0x800U, USER);
	step();
	CHECK(REG(SPSR_EL1), THUMB | ARM_APSR_Z | 0x800U);
	CHECK(REG(ELR_EL1), USER);
	CHECK(REG(ESR_EL1) >> 26U, A64_EC_WFX);
}

static void test_endian(void)
{
	uint64 value;
	uint32 data;

	word(USER, 0xF1010200U);	/* SETEND BE */
	word(USER + 4U, 0xE5910000U);	/* LDR r0, [r1] */
	word(USER + 8U, 0xE5810004U);	/* STR r0, [r1, #4] */
	word(USER + 12U, 0xEF000000U);
	word(0x5000U, 0x12345678U);
	start(A32, USER);
	core->reg.x[1] = 0x5000U;
	step();
	step();
	CHECK(core->reg.x[0], 0x78563412U);
	step();
	CHECK(read_word(0x5004U), 0x12345678U);
	step();
	exception(0x46000000U, USER + 16U, A32 | 0x200U);

	half(USER, 0xB650U);	/* SETEND LE */
	start(THUMB | 0x200U, USER);
	step();
	CHECK(core->reg.pstate.big_endian, FALSE);
	CHECK(ArmMemU_R(core, 0x5000U, 4U, &data), STD_E_OK);
	CHECK(data, 0x12345678U);

	start(THUMB, USER);
	half(USER, 0xDF00U);
	step();
	CHECK(A64SystemWrite(core, A64_SYSREG_SCTLR_EL1, A64_SCTLR_SED | A64_SCTLR_E0E), STD_E_OK);
	CHECK(A64SystemRead(core, A64_SYSREG_SCTLR_EL1, &value), STD_E_OK);
	CHECK(value & (A64_SCTLR_SED | A64_SCTLR_E0E), A64_SCTLR_SED | A64_SCTLR_E0E);
	half(USER, 0xB650U);
	REG(ELR_EL1) = USER;
	core->reg.pc = CODE;
	step();
	CHECK(core->reg.pstate.big_endian, FALSE);	/* SED stops SETEND; ERET restores what a handler saved */
	step();
	exception(0x02000000U, USER, THUMB);
	REG(SPSR_EL1) = THUMB | 0x200U;
	core->reg.pc = CODE;
	step();
	CHECK(core->reg.pstate.big_endian, TRUE);
}

static void test_pair(bool thumb, bool big_endian)
{
	uint32 status = (thumb ? THUMB : A32) | (big_endian ? 0x200U : 0U);

	if (thumb) {
		thumb_word(USER, 0xE8D102FFU);		/* LDAEXD r0, r2, [r1] */
		thumb_word(USER + 4U, 0xE8C102F4U);	/* STLEXD r4, r0, r2, [r1] */
	}
	else {
		word(USER, 0xE1B20E9FU);		/* LDAEXD r0, r1, [r2] */
		word(USER + 4U, 0xE1A24E90U);		/* STLEXD r4, r0, r1, [r2] */
	}
	word(0x5000U, 0x01234567U);
	word(0x5004U, 0x89ABCDEFU);
	start(status, USER);
	core->reg.x[thumb ? 1 : 2] = 0x5000U;
	step();
	CHECK(core->reg.x[0], big_endian ? 0x67452301U : 0x01234567U);
	CHECK(core->reg.x[thumb ? 2 : 1], big_endian ? 0xEFCDAB89U : 0x89ABCDEFU);
	CHECK(core->exclusive.size, 8U);
	core->reg.x[0] = 0x11223344U;
	core->reg.x[thumb ? 2 : 1] = 0x55667788U;
	step();
	CHECK(core->reg.x[4], 0U);
	CHECK(read_word(0x5000U), big_endian ? 0x44332211U : 0x11223344U);
	CHECK(read_word(0x5004U), big_endian ? 0x88776655U : 0x55667788U);
	start(status, USER);
	core->reg.x[thumb ? 1 : 2] = 0x5004U;
	step();
	exception(0x92000021U, USER, status);
}

static void test_thumb_control(void)
{
	half(USER, 0xBF0CU);		/* ITE EQ */
	half(USER + 2U, 0x3001U);
	half(USER + 4U, 0x3801U);
	start(THUMB | ARM_APSR_Z, USER);
	step();
	step();
	CHECK(core->reg.x[0], 1U);
	CHECK(ArmAPSR(core), ARM_APSR_Z);
	CHECK(core->reg.pstate.it, 0x18U);
	step();
	CHECK(core->reg.x[0], 1U);
	CHECK(core->reg.pstate.it, 0U);

	thumb_word(USER, 0xF3808C00U);	/* MSR APSR_nzcvqg, r0 */
	thumb_word(USER + 4U, 0xF3EF8100U);
	start(THUMB, USER);
	core->reg.x[0] = 0xFFFFFFFFU;
	step();
	step();
	CHECK(core->reg.x[1], 0xF80F0010U);
	thumb_word(USER, 0xF000F802U);	/* BL to +8 */
	start(THUMB, USER);
	step();
	CHECK(core->reg.pc, USER + 8U);
	CHECK(core->reg.x[14], USER + 5U);
	thumb_word(USER, 0xF0008002U);	/* BEQ.W to +8 */
	start(THUMB, USER);
	step();
	CHECK(core->reg.pc, USER + 4U);
	start(THUMB | ARM_APSR_Z, USER);
	step();
	CHECK(core->reg.pc, USER + 8U);
	thumb_word(USER, 0xE8D1F002U);	/* TBB [r1, r2] */
	start(THUMB, USER);
	core->reg.x[1] = 0x5000U;
	core->reg.x[2] = 2U;
	memory[0x5002U] = 3U;
	step();
	CHECK(core->reg.pc, USER + 10U);
	half(USER, 0xBF50U);		/* SEVL */
	half(USER + 2U, 0xBF20U);	/* WFE */
	start(THUMB, USER);
	core->event = FALSE;
	step();
	CHECK(core->event, TRUE);
	step();
	CHECK(core->event, FALSE);
	half(USER, 0xBF30U);		/* WFI */
	start(THUMB, USER);
	REG(SCTLR_EL1) = A64_SCTLR_NTWI;
	step();
	CHECK(core->is_halt, TRUE);
}

static void test_exclusive(void)
{
	thumb_word(USER, 0xE8510F00U);		/* LDREX r0, [r1] */
	thumb_word(USER + 4U, 0xE8412300U);	/* STREX r3, r2, [r1] */
	thumb_word(USER + 8U, 0xE8412300U);
	word(0x5000U, 0x12345678U);
	start(THUMB, USER);
	core->reg.x[1] = 0x5000U;
	core->reg.x[2] = 0xABCDEF01U;
	step();
	CHECK(core->reg.x[0], 0x12345678U);
	CHECK(core->exclusive.valid, TRUE);
	step();
	CHECK(core->reg.x[3], 0U);
	CHECK(read_word(0x5000U), 0xABCDEF01U);
	step();
	CHECK(core->reg.x[3], 1U);
	CHECK(core->exclusive.valid, FALSE);

	start(THUMB, USER);
	core->reg.x[1] = 0x5000U;
	step();
	thumb_word(USER + 4U, 0xF3BF8F2FU);	/* CLREX */
	step();
	step();
	CHECK(core->reg.x[3], 1U);
	CHECK(read_word(0x5000U), 0xABCDEF01U);

	start(THUMB, USER);
	core->reg.x[1] = 0x5000U;
	step();
	core_num = 2;
	cpu_reset(1U);
	virtual_cpu.cores[1].core.reg.pstate.el = 0U;
	virtual_cpu.cores[1].core.reg.pstate.mode = A32;
	CHECK(ArmMemU_W(&virtual_cpu.cores[1].core, 0x5000U, 4U, 0xABCDEF01U), STD_E_OK);
	core_num = 1;
	CHECK(core->exclusive.valid, FALSE);
	thumb_word(USER + 4U, 0xE8412300U);
	step();
	CHECK(core->reg.x[3], 1U);

	start(THUMB, USER);
	core->reg.x[1] = 0x5001U;
	step();
	exception(0x92000021U, USER, THUMB);
	CHECK(core->exclusive.valid, FALSE);
	start(THUMB, USER + 4U);
	core->reg.x[1] = 0x5001U;
	step();
	exception(0x92000061U, USER + 4U, THUMB);
}

static void test_exclusive_mapping(void)
{
	thumb_word(USER, 0xE8510F00U);
	thumb_word(USER + 4U, 0xE8412300U);
	word(0x7000U, 7U);
	word(0x9000U, 7U);
	start(THUMB, USER);
	translation();
	map(4U, 0x7000U, A64_DESC_AP1);
	core->reg.x[1] = 0x4000U;
	core->reg.x[2] = 8U;
	step();
	map(4U, 0x9000U, A64_DESC_AP1);
	armv8a_tlb_flush(core);
	step();
	CHECK(core->reg.x[3], 1U);
	CHECK(read_word(0x9000U), 7U);

	start(THUMB, USER);
	translation();
	map(4U, 0x7000U, A64_DESC_AP1 | A64_DESC_AP2);
	core->reg.x[1] = 0x4000U;
	core->reg.x[3] = 99U;
	step();
	step();
	exception(0x9200004FU, USER + 4U, THUMB);
	CHECK(REG(FAR_EL1), 0x4000U);
	CHECK(core->reg.x[3], 99U);
	CHECK(core->exclusive.valid, FALSE);
}

#ifdef ATHRILL_ENABLE_PARALLEL_CORES
/* The decode cache gets a new page, and the JIT makes a block, only while the core is alone. */
static void prepare_code(uint32 address)
{
	uint64 pc = core->reg.pc;

	core->reg.pc = address;
	CHECK(armv8a_fetch_page(core), STD_E_OK);
#ifdef ATHRILL_ENABLE_JIT
	std_bool begin = TRUE;
	Std_ReturnType err;

	CHECK(a64_jit_run(core, 0U, &test_clock, &begin, &err), 0U);
#endif
	core->reg.pc = pc;
}

static void test_parallel_exclusive(void)
{
	uint64 executed;
	CpuBatchEndType end;

	thumb_word(USER, 0xE8510F00U);
	thumb_word(USER + 4U, 0xE8412300U);
	word(0x5000U, 9U);
	start(THUMB, USER);
	core->reg.x[1] = 0x5000U;
	core->reg.x[2] = 10U;
	step();
	prepare_code(USER);
	prepare_code(USER + 4U);
	CHECK(cpu_supply_clocks_in_parallel(0U, 1U, &test_clock, &executed, &end), STD_E_OK);
	CHECK(executed, 1U);
	CHECK(core->reg.x[3], 0U);
	CHECK(read_word(0x5000U), 10U);
	core->reg.pc = USER;
	CHECK(cpu_supply_clocks_in_parallel(0U, 1U, &test_clock, &executed, &end), STD_E_OK);
	CHECK(executed, 1U);
	CHECK(core->reg.x[0], 10U);
	word(0x5000U, 11U);
	CHECK(cpu_supply_clocks_in_parallel(0U, 1U, &test_clock, &executed, &end), STD_E_OK);
	CHECK(executed, 1U);
	CHECK(core->reg.x[3], 1U);
	CHECK(read_word(0x5000U), 11U);
}
#endif

static void test_crossing(void)
{
	half(USER, 0x6008U);	/* STR r0, [r1] */
	half(USER + 2U, 0x680AU);
	start(THUMB, USER);
	translation();
	map(4U, 0x7000U, A64_DESC_AP1);
	map(5U, 0x9000U, A64_DESC_AP1);
	core->reg.x[0] = 0x12345678U;
	core->reg.x[1] = 0x4FFFU;
	step();
	CHECK(memory[0x7FFFU], 0x78U);
	CHECK(memory[0x9000U], 0x56U);
	CHECK(memory[0x9002U], 0x12U);
	step();
	CHECK(core->reg.x[2], 0x12345678U);

	start(THUMB, USER);
	translation();
	map(4U, 0x7000U, A64_DESC_AP1);
	map(5U, 0x9000U, A64_DESC_AP1 | A64_DESC_AP2);
	core->reg.x[0] = 0xABCDEF01U;
	core->reg.x[1] = 0x4FFFU;
	step();
	exception(0x9200004FU, USER, THUMB);
	CHECK(REG(FAR_EL1), 0x5000U);
	CHECK(memory[0x7FFFU], 0x78U);
	CHECK(memory[0x9000U], 0x56U);
}

static void test_multiple_retry(bool load, bool wide, bool arm)
{
	uint32 status = arm ? A32 | ARM_APSR_Z : THUMB | ARM_APSR_Z | 0x800U;

	if (arm) {
		word(USER, load ? 0x09310005U : 0x09210005U);	/* LDMDBEQ/STMDBEQ r1!, {r0,r2} */
	}
	else if (wide) {
		thumb_word(USER, load ? 0xE9310005U : 0xE9210005U);	/* LDMDB/STMDB r1!, {r0,r2} */
	}
	else {
		half(USER, load ? 0xC905U : 0xC105U);	/* LDM/STM r1!, {r0,r2} */
	}
	start(status, USER);
	translation();
	map(4U, 0x7000U, A64_DESC_AP1);
	core->reg.x[0] = 0x11111111U;
	core->reg.x[1] = wide ? 0x5004U : 0x4FFCU;
	core->reg.x[2] = 0x22222222U;
	word(0x7FFCU, 0x33333333U);
	word(0x9000U, 0x44444444U);
	step();
	exception(load ? 0x92000007U : 0x92000047U, USER, status);
	CHECK(REG(FAR_EL1), 0x5000U);
	CHECK(core->reg.x[0], 0x11111111U);
	CHECK(core->reg.x[1], wide ? 0x5004U : 0x4FFCU);
	CHECK(core->reg.x[2], 0x22222222U);
	CHECK(read_word(0x7FFCU), load ? 0x33333333U : 0x11111111U);
	CHECK(read_word(0x9000U), 0x44444444U);

	map(5U, 0x9000U, A64_DESC_AP1);
	armv8a_tlb_flush(core);
	word(VBAR + 0x600U, 0xD69F03E0U);
	map(2U, VBAR, 0U);
	step();
	CHECK(core->reg.pc, USER);
	CHECK(core->reg.pstate.it, arm ? 0U : 8U);
	step();
	CHECK(core->reg.pstate.it, 0U);
	CHECK(core->reg.x[1], wide ? 0x4FFCU : 0x5004U);
	CHECK(core->reg.x[0], load ? 0x33333333U : 0x11111111U);
	CHECK(core->reg.x[2], load ? 0x44444444U : 0x22222222U);
	CHECK(read_word(0x9000U), load ? 0x44444444U : 0x22222222U);
}

static void system_start(uint32 insn, bool thumb, uint32 it)
{
	uint32 status = 0x480A0010U | (thumb ? 0x20U : 0U);

	if (thumb) {
		half(USER, (uint16)(0xBF00U | it));
		thumb_word(USER + 2U, insn);
	}
	else {
		word(USER, insn);
	}
	start(status, USER);
	core->reg.x[1] = 0x89ABCDEFU;
	core->reg.x[2] = 0x12345678U;
	core->reg.x[4] = 0x5000U;
	REG(TPIDR_EL0) = 0xDEADBEEF11223344ULL;
	REG(TPIDRRO_EL0) = 0x5566778899AABBCCULL;
	if (thumb) {
		step();
	}
}

static void test_cp_traps(bool thumb)
{
	static const struct {
		uint32 insn;
		uint32 ec;
		uint32 iss;
		uint32 kctl;
		uint32 hstr;
		uint32 mdcr;
		uint32 mdscr;
		uint32 target;
	} cases[] = {
		{ 0xEE1E1F10U, 3, 0x3821, 0, 0, 0, 0, 1 },
		{ 0xEE0E1F32U, 3, 0x23824, 0, 0, 0, 0, 1 },
		{ 0xEC521F0EU, 4, 0x83D, 0, 0, 0, 0, 1 },
		{ 0xEC421F3EU, 4, 0x3083C, 0, 0, 0, 0, 1 },
		{ 0xEC521F2EU, 4, 0x2083D, 0x200, 0, 0, 0, 2 },
		{ 0xEE1D1F70U, 3, 0x63421, 0, 0x2000, 0, 0, 2 },
		{ 0xEE091F1CU, 3, 0x2438, 0, 0x200, 0x40, 0, 1 },
		{ 0xEE191F1CU, 3, 0x2439, 0, 0, 0x20, 0, 2 },
		{ 0xEC521F09U, 4, 0x833, 0, 0x200, 0, 0, 2 },
		{ 0xEE1E1F18U, 3, 0x3831, 0, 0, 0x40, 0, 2 },
		{ 0xEE101E15U, 5, 0x2B, 0, 0, 0x200, 0x1000, 1 },
		{ 0xEE001E15U, 5, 0x2A, 0, 0, 0x100, 0, 2 },
		{ 0xEEF01E10U, 5, 0x1C021, 0, 0, 0, 0, 2 },
		{ 0xEC521E02U, 12, 0x825, 0, 0, 0x800, 0, 2 },
		{ 0xED345E07U, 6, 0x7087, 0, 0, 0, 0x1000, 1 },
		{ 0xECA45E06U, 6, 0x6092, 0, 0, 0x200, 0, 2 },
	};
	uint32 i;

	for (i = 0U; i < sizeof(cases) / sizeof(cases[0]); i++) {
		uint32 insn = cases[i].insn;
		uint32 status = thumb ? 0x480A0830U : 0x480A0010U;
		uint32 esr = (cases[i].ec << 26U) | 0x03E00000U | cases[i].iss;
		uint32 pc = USER + (thumb ? 2U : 0U);

		system_start(thumb ? insn : insn & 0x0FFFFFFFU, thumb, 8U);
		REG(CNTKCTL_EL1) = cases[i].kctl;
		REG(CNTHCTL_EL2) = 0U;
		REG(HSTR_EL2) = cases[i].hstr;
		REG(MDCR_EL2) = cases[i].mdcr;
		REG(MDSCR_EL1) = cases[i].mdscr;
		REG(PMUSERENR_EL0) = i == 6U ? 0U : 1U;
		REG(HCR_EL2) = 0x80008000U;
		step();
		if (cases[i].target == 1U) {
			exception(esr, pc, status);
		}
		else {
			CHECK(core->vector, 0x4400U);
			CHECK(REG(ESR_EL2), esr);
			CHECK(REG(SPSR_EL2), status);
			CHECK(REG(ELR_EL2), pc);
		}
		CHECK(core->reg.x[1], 0x89ABCDEFU);
		CHECK(core->reg.x[2], 0x12345678U);
		CHECK(core->reg.x[4], 0x5000U);
		system_start(thumb ? insn : (insn & 0x0FFFFFFFU) | 0x10000000U, thumb, 0x18U);
		step();
		CHECK(core->reg.pc, pc + 4U);
		CHECK(core->reg.pstate.it, 0U);
		CHECK(core->reg.x[1], 0x89ABCDEFU);
		CHECK(core->reg.x[2], 0x12345678U);
	}
}

/* DBGDIDR: the numbers of watchpoints and breakpoints are those of ID_AA64DFR0_EL1; Version is 6 */
static uint32 debug_id(void)
{
	uint32 dfr = (uint32)REG(ID_AA64DFR0_EL1);
	uint32 watchpoints = (dfr >> 20U) & 15U;
	uint32 breakpoints = (dfr >> 12U) & 15U;
	uint32 contexts = (dfr >> 28U) & 15U;

	return (watchpoints << 28U) | (breakpoints << 24U) | (contexts << 20U) | (6U << 16U) | (1U << 15U);
}

static void test_cp_access(bool thumb)
{
	static const uint32 barriers[] = { 0xEE071FBAU, 0xEE071F9AU, 0xEE071F95U };
	static const uint32 invalid[] = {
		0xEE0D1F70U, 0xEE0E1F10U, 0xEC421F0EU, 0xEE191F3EU, 0xEE101E50U,
		0xEE101F10U, 0xEC421E01U, 0xED941F00U, 0xED841F00U, 0xEE301E11U,
		0xFE1D1F50U, 0xFE0D1F50U, 0xFC521F0EU, 0xFC421F2EU, 0xFD945E00U, 0xFD845E00U
	};
	uint32 i;

	for (i = 0U; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		system_start(invalid[i], thumb, 8U);
		REG(HSTR_EL2) = 0xBFEFU;
		step();
		exception(0x02000000U, USER + (thumb ? 2U : 0U), thumb ? 0x480A0830U : 0x480A0010U);
	}
	for (i = 0U; i < 3U; i++) {
		system_start(barriers[i], thumb, 8U);
		step();
		CHECK(REG(ESR_EL1), 0x02000000U);
		system_start(barriers[i], thumb, 8U);
		CHECK(A64SystemWrite(core, A64_SYSREG_SCTLR_EL1, 0x20U), STD_E_OK);
		step();
		CHECK(core->reg.pstate.el, 0U);
#ifdef ATHRILL_ENABLE_PARALLEL_CORES
		system_start(barriers[i], thumb, 8U);
		REG(SCTLR_EL1) = 0x20U;
		uint64 executed;
		CpuBatchEndType end;

		if (!thumb) {	/* the page is new */
			CHECK(cpu_supply_clocks_in_parallel(0U, 1U, &test_clock, &executed, &end), STD_E_OK);
			CHECK(end, CpuBatchEnd_ORDER);
			CHECK(executed, 0U);
		}
		prepare_code((uint32)core->reg.pc);
		CHECK(cpu_supply_clocks_in_parallel(0U, 1U, &test_clock, &executed, &end), STD_E_OK);
		CHECK(executed, 1U);
		CHECK(core->reg.pstate.el, 0U);
		CHECK(core->reg.pstate.it, 0U);
#endif
	}
	system_start(0xEE1D1F70U, thumb, 8U);
	step();
	CHECK(core->reg.x[1], 0x99AABBCCU);
	system_start(0xEE0D1F50U, thumb, 8U);
	step();
	CHECK(REG(TPIDR_EL0), 0xDEADBEEF89ABCDEFULL);
	system_start(0xEE1DFF50U, thumb, 8U);
	step();
	CHECK(ArmAPSR(core), 0x180A0000U);
	system_start(0xEC521F1EU, thumb, 8U);
	REG(CNTKCTL_EL1) = 2U;
	REG(CNTVOFF_EL2) = 0x1234567800000000ULL;
	step();
	CHECK(core->reg.x[1] | (core->reg.x[2] << 32U), A64PhysicalCounter(core) - REG(CNTVOFF_EL2));
	system_start(0xEC421F2EU, thumb, 8U);
	REG(CNTKCTL_EL1) = 0x200U;
	step();
	CHECK(REG(CNTP_CVAL_EL0), 0x1234567889ABCDEFULL);
	system_start(0xEE0E1F13U, thumb, 8U);
	REG(CNTKCTL_EL1) = 0x100U;
	core->reg.x[1] = 100U;
	step();
	CHECK(REG(CNTV_CVAL_EL0), A64PhysicalCounter(core) + 100U);
	system_start(0xEE0E1F33U, thumb, 8U);
	REG(CNTKCTL_EL1) = 0x100U;
	core->reg.x[1] = 3U;
	step();
	CHECK(REG(CNTV_CTL_EL0), 3U);
	system_start(0xEE191F1DU, thumb, 8U);
	REG(PMUSERENR_EL0) = 4U;
	REG(PMCCNTR_EL0) = 0x12345678ABCD1234ULL;
	step();
	CHECK(core->reg.x[1], 0xABCD1234U);
	system_start(0xEC521F09U, thumb, 8U);
	REG(PMUSERENR_EL0) = 4U;
	REG(PMCCNTR_EL0) = 0x12345678ABCD1234ULL;
	step();
	CHECK(core->reg.x[1], 0xABCD1234U);
	CHECK(core->reg.x[2], 0x12345678U);
	system_start(0xEC421F09U, thumb, 8U);
	REG(PMUSERENR_EL0) = 1U;
	step();
	CHECK(REG(PMCCNTR_EL0), 0x1234567889ABCDEFULL);
	system_start(0xEE101E10U, thumb, 8U);
	step();
	CHECK(core->reg.x[1], debug_id());
	system_start(0xEE101E11U, thumb, 8U);
	step();
	CHECK(core->reg.x[1], 1U << 18U);	/* DBGDSCRint.NS */
	system_start(0xEE001E15U, thumb, 8U);
	step();
	CHECK(REG(DBGDTR_EL0), 0x89ABCDEFU);
	system_start(0xEEF01E10U, thumb, 8U);
	step();
	CHECK(core->reg.x[1], 0U);
	system_start(0xEE0E1F58U, thumb, 8U);
	REG(PMUSERENR_EL0) = 1U;
	step();
	CHECK(REG(PMEVCNTR2_EL0), 0x89ABCDEFU);
	system_start(0xEE1E1F58U, thumb, 8U);
	REG(PMUSERENR_EL0) = 8U;
	REG(PMEVCNTR2_EL0) = 44U;
	step();
	CHECK(core->reg.x[1], 44U);
	system_start(0xEDB45E01U, thumb, 8U);
	word(0x5004U, 0x12345678U);
	step();
	CHECK(REG(DBGDTR_EL0), 0x12345678U);
	CHECK(core->reg.x[4], 0x5004U);
	system_start(0xECA45E01U, thumb, 8U);
	REG(DBGDTR_EL0) = 0x76543210U;
	step();
	CHECK(read_word(0x5000U), 0x76543210U);
	CHECK(core->reg.x[4], 0x5004U);
	system_start(0xEDB45E01U, thumb, 8U);
	core->reg.x[4] = 0x5001U;
	step();
	exception(0x92000021U, USER + (thumb ? 2U : 0U), thumb ? 0x480A0830U : 0x480A0010U);
	CHECK(REG(FAR_EL1), 0x5005U);
	CHECK(core->reg.x[4], 0x5001U);
	system_start(0xEC521F0EU, thumb, 8U);
	REG(HCR_EL2) = A64_HCR_TGE;
	step();
	CHECK(core->vector, 0x4400U);
	CHECK(REG(ESR_EL2), 0x13E0083DU);
	CHECK(REG(ELR_EL2), USER + (thumb ? 2U : 0U));
	CHECK(REG(SPSR_EL2), thumb ? 0x480A0830U : 0x480A0010U);
}

static void test_wait(void)
{
	uint32 i;

	for (i = 0U; i < 2U; i++) {
		word(USER, 0x0320F003U - i);
		start(A32 | ARM_APSR_Z, USER);
		core->event = FALSE;
		step();
		exception(0x07E00000U | i, USER, A32 | ARM_APSR_Z);
		half(USER, 0xBF08U);
		half(USER + 2U, (uint16)(0xBF30U - 16U * i));
		start(THUMB | ARM_APSR_Z, USER);
		core->event = FALSE;
		step();
		step();
		exception(0x05E00000U | i, USER + 2U, THUMB | ARM_APSR_Z | 0x800U);
		system_start(0xF3AF8003U - i, TRUE, 8U);
		core->event = FALSE;
		REG(SCTLR_EL1) = A64_SCTLR_NTWI | A64_SCTLR_NTWE;
		REG(HCR_EL2) = A64_HCR_TWI | A64_HCR_TWE;
		step();
		CHECK(REG(ESR_EL2), 0x07E00000U | i);
		CHECK(REG(SPSR_EL2), 0x480A0830U);
		CHECK(REG(ELR_EL2), USER + 2U);
	}
}

typedef struct {
	uint64 regs[15];
	uint32 status;
	uint32 data[4];
} Snapshot;

static void interrupt_now(void)
{
	uint32 pc = (uint32)core->reg.pc;
	uint32 spsr = (uint32)a64_spsr_from_pstate(core);

	core->interrupt_lines = A64_INTERRUPT_IRQ;
	armv8a_interrupts_changed(core);
	step();
	CHECK(core->vector, VBAR + 0x680U);
	CHECK(REG(SPSR_EL1), spsr);
	CHECK(REG(ELR_EL1), pc);
	core->interrupt_lines = 0U;
	armv8a_interrupts_changed(core);
	step();
	CHECK(core->reg.pc, pc);
	CHECK(a64_spsr_from_pstate(core), spsr);
	CHECK(core->exclusive.valid, FALSE);
}

static uint32 run_interrupted(uint32 boundary, Snapshot *out)
{
	uint32 n = 0U;

	start(0x480A0010U, USER);
	core->reg.x[1] = 0x5000U;
	core->reg.x[2] = 0x5100U;
	core->reg.x[3] = 0x1111U;
	core->reg.x[4] = 0x2222U;
	core->reg.x[5] = 0x3333U;
	core->reg.x[6] = 0x4444U;
	core->reg.x[7] = 0x3101U;
	core->reg.x[8] = 0x3200U;
	word(0x5000U, 7U);
	memset(memory + 0x5100U, 0, 16U);
	while (core->reg.pc != 0x3210U && n < 64U) {
		if (n == boundary) {
			interrupt_now();
		}
		step();
		n++;
	}
	CHECK(core->reg.pc, 0x3210U);
	memcpy(out->regs, core->reg.x, sizeof(out->regs));
	out->status = (uint32)a64_spsr_from_pstate(core);
	memcpy(out->data, memory + 0x5100U, sizeof(out->data));
	return n;
}

static void test_interrupt_boundaries(void)
{
	Snapshot reference;
	Snapshot actual;
	uint32 count;
	uint32 i;

	word(VBAR + 0x680U, 0xD503201FU);	/* NOP, ERET */
	word(VBAR + 0x684U, 0xD69F03E0U);
	word(USER, 0xE8820078U);		/* STM r2, {r3-r6} */
	word(USER + 4U, 0xE8920078U);
	word(USER + 8U, 0xE1910F9FU);		/* LDREX r0, [r1] */
	word(USER + 12U, 0xE2800001U);
	word(USER + 16U, 0xE1819F90U);		/* STREX r9, r0, [r1] */
	word(USER + 20U, 0xE3590000U);
	word(USER + 24U, 0x1AFFFFFAU);
	word(USER + 28U, 0xE12FFF17U);		/* BX r7 */
	half(0x3100U, 0xBF0BU);			/* ITETE EQ */
	half(0x3102U, 0x3301U);
	half(0x3104U, 0x3402U);
	half(0x3106U, 0x3504U);
	half(0x3108U, 0x3608U);
	half(0x310AU, 0xBF04U);			/* ITT EQ */
	thumb_word(0x310CU, 0xE8820078U);
	thumb_word(0x3110U, 0xE8920078U);
	thumb_word(0x3114U, 0xE8510F00U);
	half(0x3118U, 0x3001U);
	thumb_word(0x311AU, 0xE8410900U);
	thumb_word(0x311EU, 0xF1B90F00U);	/* CMP r9, #0 */
	half(0x3122U, 0xD1F7U);
	half(0x3124U, 0x4740U);			/* BX r8 */
	word(0x3200U, 0xE5910000U);
	word(0x3204U, 0xE8920078U);
	word(0x3208U, 0xE1A00000U);
	word(0x320CU, 0xE1A00000U);
	count = run_interrupted(UINT32_MAX, &reference);
	CHECK(count, 26U);
	CHECK(reference.regs[0], 9U);
	CHECK(reference.regs[3], 0x1112U);
	CHECK(reference.regs[4], 0x2222U);
	CHECK(reference.regs[5], 0x3337U);
	CHECK(reference.regs[6], 0x4444U);
	for (i = 0U; i < count; i++) {
		run_interrupted(i, &actual);
		CHECK(memcmp(actual.regs, reference.regs, sizeof(actual.regs)), 0U);
		CHECK(memcmp(actual.data, reference.data, sizeof(actual.data)), 0U);
		CHECK(actual.status, reference.status);
	}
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

/* One instruction at the address, without a new start: what is remembered of the page stays. */
static void step_at(uint32 address, uint32 thumb)
{
	core->reg.pc = address;
	core->reg.pstate.thumb = (uint8)thumb;
	core->reg.x[0] = 0U;
	step();
}

/* What was decoded is used only for the same instruction of the same set. */
static void test_remembered(void)
{
	uint32 i;

	word(USER, 0xE2800001U);	/* ADD r0, r0, #1 */
	start(A32, USER);
	translation();
	map(5U, 0x5000U, A64_DESC_AP1 | A64_DESC_AP2);
	for (i = 0U; i < 3U; i++) {
		step_at(USER, 0U);
		CHECK(core->reg.x[0], 1U);
	}
	word(USER, 0xE2800002U);	/* the code changes */
	step_at(USER, 0U);
	CHECK(core->reg.x[0], 2U);
	word(USER, 0x0010F100U);	/* T32: ADD.W r0, r0, #16; A32: ANDSEQ pc, r0, r0, LSL #2 */
	step_at(USER, 1U);
	CHECK(core->reg.x[0], 16U);
	CHECK(core->reg.pc, USER + 4U);
	core->reg.flags.z = 0U;
	step_at(USER, 0U);		/* the same bytes as the other set, to and fro */
	CHECK(core->reg.x[0], 0U);
	CHECK(core->reg.pc, USER + 4U);
	step_at(USER, 1U);
	CHECK(core->reg.x[0], 16U);
	half(USER + 2U, 0x0020U);	/* only the second half changes */
	step_at(USER, 1U);
	CHECK(core->reg.x[0], 32U);
	step_at(USER + 2U, 1U);		/* MOVS r0, r4, from the middle of the wide one */
	CHECK(core->reg.pc, USER + 4U);
	half(USER, 0x3003U);		/* ADDS r0, #3 */
	step_at(USER, 1U);
	CHECK(core->reg.x[0], 3U);
	CHECK(core->reg.pc, USER + 2U);
	half(0x5000U, 0x3005U);		/* another page comes to the address */
	map(3U, 0x5000U, A64_DESC_AP1 | A64_DESC_AP2);
	armv8a_tlb_flush(core);
	step_at(USER, 1U);
	CHECK(core->reg.x[0], 5U);
	map(3U, USER, A64_DESC_AP1 | A64_DESC_AP2);
	armv8a_tlb_flush(core);
	step_at(USER, 1U);
	CHECK(core->reg.x[0], 3U);
	half(0x3FFEU, 0xF100U);		/* ADD.W over the page's end; its second half changes */
	half(0x5000U, 0x0010U);
	map(4U, 0x5000U, A64_DESC_AP1 | A64_DESC_AP2);
	armv8a_tlb_flush(core);
	step_at(0x3FFEU, 1U);
	CHECK(core->reg.x[0], 16U);
	half(0x5000U, 0x0011U);
	step_at(0x3FFEU, 1U);
	CHECK(core->reg.x[0], 17U);
	word(USER, 0xE2800001U);	/* the same page at two addresses */
	map(6U, USER, A64_DESC_AP1 | A64_DESC_AP2);
	step_at(USER, 0U);
	CHECK(core->reg.x[0], 1U);
	step_at(0x6000U, 0U);
	CHECK(core->reg.x[0], 1U);
	CHECK(core->reg.pc, 0x6004U);
	word(USER, 0xD503201FU);	/* A64 code in a page of A32 code, and back: LDRBLE r2, [r3, #-31] */
	core->reg.pstate.mode = 0U;
	step_at(USER, 0U);
	CHECK(core->reg.pc, USER + 4U);
	core->reg.pstate.mode = A32;
	core->reg.flags.z = 0U;
	core->reg.flags.n = 0U;
	core->reg.flags.v = 0U;
	core->reg.x[2] = 7U;
	step_at(USER, 0U);
	CHECK(core->reg.pc, USER + 4U);
	CHECK(core->reg.x[2], 7U);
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
/* From the handler to the code at USER as A32, with Z set */
static void return_to_a32(void)
{
	if (core->reg.pstate.el == 0U) {
		a64_take_exception(core, 1U, USER, 0U);
	}
	core->reg.pc = CODE;
	REG(ELR_EL1) = USER;
	REG(SPSR_EL1) = 0x40000010U;
	core->instructions = 0U;
	virtual_cpu.cores[0].elaps = 0U;
	test_clock = 0U;
	step();
}

static void test_jit(void)
{
	uint64 executed;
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
	return_to_a32();
	begin = TRUE;
	CHECK(a64_jit_run(core, 8U, &test_clock, &begin, &err), 2U);	/* not the A64 block, but one of its own */
	CHECK(core->reg.pc, VBAR + 0x600U);
	CHECK(REG(ESR_EL1), 0x46000055U);
	CHECK(test_clock, 3U);
	return_to_a32();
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

#include "thumb_cases.inc"
#include "arm_cases.inc"

static void fp_start(bool thumb, uint32 insn)
{
	if (thumb) {
		thumb_word(USER, insn);
	}
	else {
		word(USER, insn);
	}
	start(thumb ? THUMB : A32, USER);
	REG(CPACR_EL1) = 0x300000U;
}

static void test_fp_access(bool thumb)
{
	static const uint32 privileged[] = {
		0xEEF00A10U, 0xEEF50A10U, 0xEEF60A10U, 0xEEF70A10U, 0xEEF80A10U,
		0xEEE00A10U, 0xEEE50A10U, 0xEEE60A10U, 0xEEE70A10U, 0xEEE80A10U,
	};
	uint32 status = thumb ? 0x480A0830U : 0x480A0010U;
	uint32 pc = USER + (thumb ? 2U : 0U);
	uint32 insn = thumb ? 0xEE300A00U : 0x0E300A00U;
	uint32 i;

	for (i = 0U; i < 4U; i++) {
		system_start(insn, thumb, 8U);
		REG(CPACR_EL1) = i << 20U;
		REG(CPTR_EL2) = A64_CPTR_TFP;
		step();
		if (i == 3U) {
			CHECK(core->vector, 0x4400U);
			CHECK(REG(ESR_EL2), 0x1FE00000U);
			CHECK(REG(ELR_EL2), pc);
			CHECK(REG(SPSR_EL2), status);
		}
		else {
			exception(0x1FE00000U, pc, status);
		}
	}
	system_start(thumb ? insn : 0x1E300A00U, thumb, 0x18U);
	REG(CPACR_EL1) = 0U;
	step();
	CHECK(core->reg.pc, pc + 4U);
	CHECK(core->reg.pstate.it, 0U);
	for (i = 0U; i < sizeof(privileged) / sizeof(privileged[0]); i++) {
		fp_start(thumb, privileged[i]);
		REG(CPACR_EL1) = 0U;
		step();
		exception(0x02000000U, USER, thumb ? THUMB : A32);
	}
}

static void test_fp_status(bool thumb)
{
	static const uint32 rounded[] = { 0x3F800000U, 0x3F800001U, 0x3F800000U, 0x3F800000U };
	uint32 mode;

	fp_start(thumb, 0xEEE10A10U);	/* VMSR FPSCR, r0 */
	core->reg.x[0] = 0xFFFFFFFFU;
	step();
	CHECK(REG(FPCR), 0x07C00000U);
	CHECK(REG(FPSR), 0xF800009FU);
	CHECK(ArmFPSCR(core), 0xFFC0009FU);
	fp_start(thumb, 0xEE300A81U);	/* VADD s0, s1, s2 */
	ArmSWrite(core, 1U, 0x3F800000U);
	ArmSWrite(core, 2U, 0x33800000U);
	ArmFPSCRWrite(core, 0x08770002U);
	step();
	CHECK(ArmS(core, 0U), 0x3F800001U);
	CHECK(ArmFPSCR(core), 0x08400012U);
	fp_start(thumb, 0xEEF1FA10U);	/* VMRS APSR_nzcv, FPSCR */
	ArmFPSCRWrite(core, 0xA800009FU);
	step();
	CHECK(ArmAPSR(core), 0xA0000000U);
	CHECK(ArmFPSCR(core), 0xA800009FU);
	for (mode = 0U; mode < 4U; mode++) {
		fp_start(thumb, 0xEE300A81U);
		ArmSWrite(core, 1U, 0x3F800000U);
		ArmSWrite(core, 2U, 0x33800000U);
		ArmFPSCRWrite(core, mode << 22U);
		step();
		CHECK(ArmS(core, 0U), rounded[mode]);
		CHECK(ArmFPSCR(core), (mode << 22U) | ARM_FPSCR_IXC);
	}
}

static void test_fp_conversion(bool thumb)
{
	fp_start(thumb, 0xEEF7CAE4U);	/* VCVT.F64.F32 d28, s9 */
	ArmSWrite(core, 9U, 0x3FC00000U);
	ArmDWrite(core, 29U, 0xFEDCBA9876543210ULL);
	step();
	CHECK(ArmD(core, 28U), 0x3FF8000000000000ULL);
	CHECK(ArmD(core, 29U), 0xFEDCBA9876543210ULL);
	fp_start(thumb, 0xEEF7CBE4U);	/* VCVT.F32.F64 s25, d20 */
	ArmDWrite(core, 20U, 0xBFF8000000000000ULL);
	ArmSWrite(core, 24U, 0x12345678U);
	step();
	CHECK(ArmS(core, 25U), 0xBFC00000U);
	CHECK(ArmS(core, 24U), 0x12345678U);
	fp_start(thumb, 0xFEFACA64U);	/* VRINTP.F32 s25, s9 */
	ArmSWrite(core, 9U, 0x3FC00000U);
	step();
	CHECK(ArmS(core, 25U), 0x40000000U);
	CHECK(ArmFPSCR(core), 0U);
}

static void test_fp_aliases(bool thumb)
{
	const uint64 pattern = 0x0123456789ABCDEFULL;
	uint32 i;

	fp_start(thumb, 0xECE10B20U);	/* VSTMIA r1!, {d16-d31} */
	core->reg.x[1] = 0x5000U;
	for (i = 0U; i < 16U; i++) {
		A64VectorType v = { { pattern + i, ~pattern - i } };
		A64VWrite(core, i, v);
	}
	step();
	CHECK(core->reg.x[1], 0x5080U);
	CHECK(memcmp(memory + 0x5000U, &core->reg.v[8], 128U), 0U);
	for (i = 0U; i < 32U; i++) {
		uint64 d = A64V(core, i / 2U).part[i % 2U];
		CHECK(ArmD(core, i), d);
		CHECK(ArmS(core, i), (uint32)(ArmD(core, i / 2U) >> (32U * (i % 2U))));
	}
	for (i = 0U; i < 32U; i++) {
		ArmSWrite(core, i, 0xFF000000U + i);
	}
	for (i = 0U; i < 16U; i++) {
		CHECK(A64V(core, i / 2U).part[i % 2U], 0xFF000001FF000000ULL + 2U * i * 0x100000001ULL);
		CHECK(ArmD(core, i + 16U), (i % 2U) ? ~pattern - (8U + i / 2U) : pattern + 8U + i / 2U);
	}
}

static void test_fp_memory(bool thumb, bool load, bool big)
{
	uint32 insn = load ? 0xECF1EB04U : 0xECE1EB04U;	/* d30-d31 */
	uint32 status = (thumb ? THUMB : A32) | (big ? 0x200U : 0U);
	uint32 start_address = 0x4FF8U;
	uint32 i;
	const uint64 data[] = { 0x1122334455667788ULL, 0xFEDCBA9876543210ULL };

	fp_start(thumb, insn);
	core->reg.pstate.big_endian = big;
	translation();
	map(4U, 0x7000U, A64_DESC_AP1);
	core->reg.x[1] = start_address;
	for (i = 0U; i < 2U; i++) {
		uint32 address = i ? 0x9000U : 0x7FF8U;
		uint64 value = big ? __builtin_bswap64(data[i]) : data[i];
		memcpy(memory + address, &value, 8U);
		ArmDWrite(core, i + 30U, load ? 0U : data[i]);
		if (!load) {
			memset(memory + address, 0, 8U);
		}
	}
	step();
	exception(load ? 0x92000007U : 0x92000047U, USER, status);
	CHECK(REG(FAR_EL1), 0x5000U);
	CHECK(core->reg.x[1], start_address);
	map(5U, 0x9000U, A64_DESC_AP1);
	map(2U, VBAR, 0U);
	armv8a_tlb_flush(core);
	word(VBAR + 0x600U, 0xD69F03E0U);
	step();
	step();
	CHECK(core->reg.x[1], start_address + 16U);
	for (i = 0U; i < 2U; i++) {
		uint64 value;
		memcpy(&value, memory + (i ? 0x9000U : 0x7FF8U), 8U);
		CHECK(value, big ? __builtin_bswap64(data[i]) : data[i]);
		CHECK(ArmD(core, i + 30U), data[i]);
	}
}

static void test_fp_transfers(bool thumb)
{
	fp_start(thumb, 0xEDD1FB00U);	/* VLDR d31, [r1] */
	core->reg.x[1] = 0x5002U;
	step();
	exception(0x92000021U, USER, thumb ? THUMB : A32);
	CHECK(REG(FAR_EL1), 0x5002U);
	fp_start(thumb, 0xEDC1FB00U);
	core->reg.x[1] = 0x5002U;
	step();
	exception(0x92000061U, USER, thumb ? THUMB : A32);
	fp_start(thumb, 0xEDD1FB00U);
	translation();
	map(4U, 0x7000U, A64_DESC_AP1);
	map(5U, 0x9000U, A64_DESC_AP1);
	core->reg.x[1] = 0x4FFCU;
	word(0x7FFCU, 0x12345678U);
	word(0x9000U, 0x87654321U);
	step();
	CHECK(ArmD(core, 31U), 0x8765432112345678ULL);
	fp_start(thumb, 0xECA1FB03U);	/* FSTMIAX r1!, {d15} */
	core->reg.x[1] = 0x5000U;
	ArmDWrite(core, 15U, 0x1111222233334444ULL);
	word(0x5008U, 0xAAAAAAAAU);
	step();
	CHECK(core->reg.x[1], 0x500CU);
	CHECK(read_word(0x5000U), 0x33334444U);
	CHECK(read_word(0x5004U), 0x11112222U);
	CHECK(read_word(0x5008U), 0xAAAAAAAAU);
}

static void test_fp_interrupts(bool thumb)
{
	static const uint32 program[] = {
		0xEE78CBA4U,	/* VADD d28, d24, d20 */
		0xEEB40B60U,	/* VCMP d0, d16 */
		0xEEF1FA10U,	/* VMRS APSR_nzcv, FPSCR */
		0xECE10B20U,	/* VSTMIA r1!, {d16-d31} */
	};
	uint32 boundary;
	uint32 i;

	word(VBAR + 0x680U, 0xD503201FU);
	word(VBAR + 0x684U, 0xD69F03E0U);
	for (boundary = 0U; boundary <= 4U; boundary++) {
		fp_start(thumb, program[0]);
		for (i = 1U; i < 4U; i++) {
			if (thumb) {
				thumb_word(USER + 4U * i, program[i]);
			}
			else {
				word(USER + 4U * i, program[i]);
			}
		}
		core->reg.x[1] = 0x5000U;
		for (i = 0U; i < 32U; i++) {
			ArmDWrite(core, i, 0x3FF0000000000000ULL + i);
		}
		ArmFPSCRWrite(core, 0x08400002U);
		for (i = 0U; i <= 4U; i++) {
			if (i == boundary) {
				interrupt_now();
			}
			if (i < 4U) {
				step();
			}
		}
		CHECK(ArmD(core, 28U), 0x4000000000000016ULL);
		CHECK(ArmFPSCR(core), 0x88400002U);
		CHECK(ArmAPSR(core), ARM_APSR_N);
		CHECK(memcmp(memory + 0x5000U, &core->reg.v[8], 128U), 0U);
		for (i = 0U; i < 32U; i++) {
			if (i != 28U) {
				CHECK(ArmD(core, i), 0x3FF0000000000000ULL + i);
			}
		}
	}
}

static uint32 neon_word(bool thumb, uint32 word)
{
	if (!thumb || (word >> 24U) < 0xF2U || (word >> 24U) > 0xF4U) {
		return word;
	}
	if ((word >> 24U) == 0xF4U) {
		return word + 0x05000000U;
	}
	return (word & 0xFFFFFFU) | ((word & 0x01000000U) ? 0xFF000000U : 0xEF000000U);
}

static void neon_start(bool thumb, uint32 word)
{
	fp_start(thumb, neon_word(thumb, word));
	ArmFPSCRWrite(core, 0x00800000U);
	ArmDWrite(core, 28U, 0x1122334455667788ULL);
	ArmDWrite(core, 29U, 0x0101010101010101ULL);
	ArmDWrite(core, 18U, 0x0807060504030201ULL);
	ArmDWrite(core, 6U, 0x100F0E0D0C0B0A09ULL);
}

static void test_neon_integer(bool thumb)
{
	static const struct {
		uint32 insn;
		uint64 result;
	} cases[] = {
		{ 0xF242D886U, 0x18161412100E0C0AULL },	/* VADD.I8 */
		{ 0xF352D886U, 0xF7F8F7F8F7F8F7F8ULL },	/* VSUB.I16 */
		{ 0xF3F0D686U, 0x0120011C01180114ULL },	/* VPADAL.U8 */
		{ 0xF3C9D616U, 0x201E1C1A18161412ULL },	/* VQSHLU.S8 */
		{ 0xF3C8D216U, 0U },	/* VRSHR.U8 */
		{ 0xF3F0D106U, 0x0F100D0E0B0C090AULL },	/* VREV16 */
		{ 0xF3F1D386U, 0xF0F1F2F3F4F5F6F7ULL },	/* VNEG */
		{ 0xF352D196U, 0x100F0E0D0C0B0A09ULL },	/* VBSL */
		{ 0xF3C0D218U, 0x0000880000008800ULL },	/* VMOV.I32 */
		{ 0xF2F2D386U, 0x0B0A090807060504ULL },	/* VEXT */
		{ 0xF242DB96U, 0x1F1B17130F0B0703ULL },	/* VPADD */
	};
	uint32 i;

	for (i = 0U; i < sizeof(cases) / sizeof(cases[0]); i++) {
		neon_start(thumb, cases[i].insn);
		step();
		CHECK(ArmD(core, 29U), cases[i].result);
		CHECK(ArmD(core, 28U), 0x1122334455667788ULL);
	}
	neon_start(thumb, 0xF246D422U);	/* VSHL.S8 */
	ArmDWrite(core, 6U, 0x0001FF02FE08F800ULL);
	step();
	CHECK(ArmD(core, 29U), 0x080E031401000001ULL);
	neon_start(thumb, 0xF3D8D316U);	/* VRSRA.U16 */
	step();
	CHECK(ArmD(core, 29U), 0x0111010F010D010BULL);
	neon_start(thumb, 0xF242D096U);	/* VQADD.S8 */
	ArmDWrite(core, 18U, 0x7F807F807F807F80ULL);
	ArmDWrite(core, 6U, 0x01FF01FF01FF01FFULL);
	step();
	CHECK(ArmD(core, 29U), 0x7F807F807F807F80ULL);
	CHECK(REG(FPSR), A64_FPSR_QC);
	neon_start(thumb, 0xF3C9D616U);
	ArmDWrite(core, 6U, 0x80FF00017F4000AAULL);
	step();
	CHECK(ArmD(core, 29U), 0x00000002FE800000ULL);
	CHECK(REG(FPSR), A64_FPSR_QC);
	neon_start(thumb, 0xF3C8D216U);
	ArmFPSCRWrite(core, A64_FPSR_QC);
	ArmDWrite(core, 6U, 0x807FFF0001010101ULL);
	step();
	CHECK(ArmD(core, 29U), 0x0100010000000000ULL);
	CHECK(REG(FPSR), A64_FPSR_QC);
}

static void test_neon_widths(bool thumb)
{
	neon_start(thumb, 0xF3C2C086U);	/* VADDL.U8 */
	step();
	CHECK(ArmD(core, 28U), 0x0010000E000C000AULL);
	CHECK(ArmD(core, 29U), 0x0018001600140012ULL);
	neon_start(thumb, 0xF2C2C106U);	/* VADDW.S8 */
	ArmDWrite(core, 2U, 0x0004000300020001ULL);
	ArmDWrite(core, 3U, 0x0008000700060005ULL);
	step();
	CHECK(ArmD(core, 28U), 0x0010000E000C000AULL);
	CHECK(ArmD(core, 29U), 0x0018001600140012ULL);
	neon_start(thumb, 0xF2C2D428U);	/* VADDHN.I16 */
	ArmDWrite(core, 2U, 0x00FF00FF00FF00FFULL);
	ArmDWrite(core, 3U, 0xFF00010012345678ULL);
	ArmDWrite(core, 24U, 0x0001000200030004ULL);
	ArmDWrite(core, 25U, 0x0100020003000400ULL);
	step();
	CHECK(ArmD(core, 29U), 0x0003155A01010101ULL);
	neon_start(thumb, 0xF2CBCA16U);	/* VSHLL.S8 */
	step();
	CHECK(ArmD(core, 28U), 0x0060005800500048ULL);
	CHECK(ArmD(core, 29U), 0x0080007800700068ULL);
	neon_start(thumb, 0xF3F2D286U);	/* VQMOVN.S16 */
	ArmDWrite(core, 6U, 0x0080007FFF80FF7FULL);
	ArmDWrite(core, 7U, 0xFFFE000100008000ULL);
	step();
	CHECK(ArmD(core, 29U), 0xFE0100807F7F8080ULL);
	CHECK(REG(FPSR), A64_FPSR_QC);
	neon_start(thumb, 0xF3D2C06EU);	/* VMLA.I16 by element */
	ArmDWrite(core, 2U, 0x0001000100010001ULL);
	ArmDWrite(core, 3U, 0x0002000200020002ULL);
	ArmDWrite(core, 6U, 0x0003000200010000ULL);
	step();
	CHECK(ArmD(core, 28U), 0x112533475569778BULL);
	CHECK(ArmD(core, 29U), 0x0107010701070107ULL);
	neon_start(thumb, 0xF2D2C986U);	/* VQDMLAL.S16 */
	ArmDWrite(core, 18U, 0x8000800080008000ULL);
	ArmDWrite(core, 6U, 0x8000800080008000ULL);
	ArmDWrite(core, 28U, 0xFFFFFFFFFFFFFFFFULL);
	ArmDWrite(core, 29U, 0U);
	step();
	CHECK(ArmD(core, 28U), 0x7FFFFFFE7FFFFFFEULL);
	CHECK(ArmD(core, 29U), 0x7FFFFFFF7FFFFFFFULL);
	CHECK(REG(FPSR), A64_FPSR_QC);
	neon_start(thumb, 0xF2DDC886U);	/* VMLAL.S16 overlaps D29 */
	ArmDWrite(core, 29U, 0x0001000100010001ULL);
	ArmDWrite(core, 28U, 0U);
	ArmDWrite(core, 6U, 0x0004000300020001ULL);
	step();
	CHECK(ArmD(core, 28U), 0x0000000200000001ULL);
	CHECK(ArmD(core, 29U), 0x0001000500010004ULL);
	neon_start(thumb, 0xF272C868U);	/* VADD.I64 */
	ArmDWrite(core, 2U, 1U);
	ArmDWrite(core, 3U, 2U);
	ArmDWrite(core, 24U, 0xFFFFFFFFFFFFFFFFULL);
	ArmDWrite(core, 25U, 0xABCDEFULL);
	step();
	CHECK(ArmD(core, 28U), 0U);
	CHECK(ArmD(core, 29U), 0xABCDF1U);
}

static void test_neon_moves(bool thumb)
{
	static const struct {
		uint32 insn;
		uint64 first;
		uint64 second;
	} cases[] = {
		{ 0xF3F2D086U, 0x0F070D050B030901ULL, 0x10080E060C040A02ULL },
		{ 0xF3F2D106U, 0x0F0D0B0907050301ULL, 0x100E0C0A08060402ULL },
		{ 0xF3F2D186U, 0x0C040B030A020901ULL, 0x10080F070E060D05ULL },
		{ 0xF3F2D006U, 0x100F0E0D0C0B0A09ULL, 0x0807060504030201ULL },
	};
	uint32 i;

	for (i = 0U; i < sizeof(cases) / sizeof(cases[0]); i++) {
		neon_start(thumb, cases[i].insn);
		ArmDWrite(core, 29U, ArmD(core, 18U));
		step();
		CHECK(ArmD(core, 29U), cases[i].first);
		CHECK(ArmD(core, 6U), cases[i].second);
	}
	neon_start(thumb, 0xF3F2D986U);	/* VTBL */
	ArmDWrite(core, 19U, 0x100F0E0D0C0B0A09ULL);
	ArmDWrite(core, 6U, 0xFF100F0807010003ULL);
	step();
	CHECK(ArmD(core, 29U), 0x0000100908020104ULL);
	neon_start(thumb, 0xF3F2D9C6U);	/* VTBX */
	ArmDWrite(core, 19U, 0x100F0E0D0C0B0A09ULL);
	ArmDWrite(core, 6U, 0xFF100F0807010003ULL);
	step();
	CHECK(ArmD(core, 29U), 0x0101100908020104ULL);
	neon_start(thumb, 0xF3FACC46U);	/* VDUP.16 */
	step();
	CHECK(ArmD(core, 28U), 0x0E0D0E0D0E0D0E0DULL);
	CHECK(ArmD(core, 29U), ArmD(core, 28U));
	neon_start(thumb, 0xEECD0B90U);
	ArmRWrite(core, 0U, 0x87654321U);
	step();
	CHECK(ArmD(core, 29U), 0x2121212121212121ULL);
	neon_start(thumb, 0xEE5D0BF0U);
	ArmDWrite(core, 29U, 0x1234567880ABCDEFULL);
	step();
	CHECK(ArmR(core, 0U), 0xFFFFFF80U);
	neon_start(thumb, 0xEE2D0BB0U);
	ArmRWrite(core, 0U, 0x87654321U);
	step();
	CHECK(ArmD(core, 29U), 0x0101432101010101ULL);
}

static void test_neon_fp(bool thumb)
{
	neon_start(thumb, 0xF242DD86U);	/* VADD.F32 */
	ArmDWrite(core, 18U, 0x7FC012343F800000ULL);
	ArmDWrite(core, 6U, 0x0000000133800000ULL);
	step();
	CHECK(ArmD(core, 29U), 0x7FC000003F800000ULL);
	CHECK(ArmFPSCR(core), 0x00800090U);
	neon_start(thumb, 0xF242DD96U);	/* VMLA.F32 */
	ArmDWrite(core, 29U, 0xBF800000BF800000ULL);
	ArmDWrite(core, 18U, 0x3F8000013F800001ULL);
	ArmDWrite(core, 6U, 0x3F7FFFFE3F7FFFFEULL);
	step();
	CHECK(ArmD(core, 29U), 0U);
	CHECK(REG(FPSR), ARM_FPSCR_IXC);
	neon_start(thumb, 0xF242DC96U);	/* VFMA.F32 */
	ArmDWrite(core, 29U, 0xBF800000BF800000ULL);
	ArmDWrite(core, 18U, 0x3F8000013F800001ULL);
	ArmDWrite(core, 6U, 0x3F7FFFFE3F7FFFFEULL);
	step();
	CHECK(ArmD(core, 29U), 0xA8800000A8800000ULL);
	CHECK(REG(FPSR), 0U);
	neon_start(thumb, 0xF242DF96U);	/* VRECPS */
	ArmDWrite(core, 18U, 0x7F8000003F800001ULL);
	ArmDWrite(core, 6U, 0x000000013FFFFFFEULL);
	step();
	CHECK(ArmD(core, 29U), 0x4000000000000000ULL);
	CHECK(REG(FPSR), ARM_FPSCR_IDC | ARM_FPSCR_IXC);
	neon_start(thumb, 0xF262DF96U);	/* VRSQRTS */
	ArmDWrite(core, 18U, 0x7F8000003F800000ULL);
	ArmDWrite(core, 6U, 0x000000003F800000ULL);
	step();
	CHECK(ArmD(core, 29U), 0x3FC000003F800000ULL);
	CHECK(REG(FPSR), 0U);
	neon_start(thumb, 0xF3FBD606U);	/* VCVT.F32.S32 */
	ArmDWrite(core, 6U, 0xFFFFFFFE00000001ULL);
	step();
	CHECK(ArmD(core, 29U), 0xC00000003F800000ULL);
	neon_start(thumb, 0xF3FBD706U);	/* VCVT.S32.F32 */
	ArmDWrite(core, 6U, 0xBFC000003FE00000ULL);
	step();
	CHECK(ArmD(core, 29U), 0xFFFFFFFF00000001ULL);
	CHECK(REG(FPSR), ARM_FPSCR_IXC);
	neon_start(thumb, 0xF3F6C706U);	/* VCVT.F32.F16 */
	ArmFPSCRWrite(core, ARM_FPSCR_AHP);
	ArmDWrite(core, 6U, 0x7C00BC003C000000ULL);
	step();
	CHECK(ArmD(core, 28U), 0x3F80000000000000ULL);
	CHECK(ArmD(core, 29U), 0x47800000BF800000ULL);
	neon_start(thumb, 0xF3F6D606U);	/* VCVT.F16.F32 */
	ArmDWrite(core, 6U, 0x3F80000000000000ULL);
	ArmDWrite(core, 7U, 0x7F800000BF800000ULL);
	step();
	CHECK(ArmD(core, 29U), 0x7C00BC003C000000ULL);
	neon_start(thumb, 0xF3F9D586U);	/* VCLE.F32 */
	ArmDWrite(core, 6U, 0xBF8000003F800000ULL);
	step();
	CHECK(ArmD(core, 29U), 0xFFFFFFFF00000000ULL);
	neon_start(thumb, 0xF3FAD406U);	/* VRINTN */
	ArmDWrite(core, 6U, 0x402000003FC00000ULL);
	step();
	CHECK(ArmD(core, 29U), 0x4000000040000000ULL);
	CHECK(REG(FPSR), 0U);
	neon_start(thumb, 0xF342DD86U);	/* VPADD.F32 */
	ArmDWrite(core, 18U, 0x3F8000003F800000ULL);
	ArmDWrite(core, 6U, 0x4000000040000000ULL);
	step();
	CHECK(ArmD(core, 29U), 0x4080000040000000ULL);
	neon_start(thumb, 0xF342DD96U);	/* VMUL.F32 */
	ArmDWrite(core, 18U, 0x8080000000800000ULL);
	ArmDWrite(core, 6U, 0x3F0000003F000000ULL);
	step();
	CHECK(ArmD(core, 29U), 0x8000000000000000ULL);
	CHECK(REG(FPSR), ARM_FPSCR_UFC);
	neon_start(thumb, 0xF242DD86U);
	ArmDWrite(core, 18U, 0x0080000000000001ULL);
	ArmDWrite(core, 6U, 0x807FFFFF00000000ULL);
	step();
	CHECK(ArmD(core, 29U), 0x0080000000000000ULL);
	CHECK(REG(FPSR), ARM_FPSCR_IDC);
}

static void test_neon_access(bool thumb)
{
	static const uint32 invalid[] = {
		0xF242D8C6U, 0xF243C8C6U, 0xF242C8C7U,	/* odd D, N, M */
		0xF2320004U, 0xF242DB86U, 0xF3F2D2A7U, 0xF3F0DC06U, 0xF3F4D5A6U,
		0xF3F2D1C7U, 0xF2F2D886U, 0xF3FFD986U,
		0xF3C0DF38U, 0xF4E14BFFU, 0xF4E14CDFU, 0xF46147AFU,
		0xF4E1442FU, 0xF4E1484FU, 0xF4E1492FU,
		0xF4614B4FU, 0xF461F10FU, 0xF46F470FU, 0xEEC00B30U,
		0xEE800B10U | 0xF000U, 0xEE100B50U, 0xEE900B10U,
	};
	uint32 i;

	for (i = 0U; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		fp_start(thumb, neon_word(thumb, invalid[i]));
		REG(CPACR_EL1) = 0U;
		step();
		exception(0x02000000U, USER, thumb ? THUMB : A32);
	}
	fp_start(thumb, neon_word(thumb, 0xF242D886U));
	REG(CPACR_EL1) = 0U;
	step();
	exception(0x1FE00000U, USER, thumb ? THUMB : A32);
	if (thumb) {
		system_start(0xEF42D886U, TRUE, 0x18U);
		REG(CPACR_EL1) = 0U;
		step();
		CHECK(core->reg.pc, USER + 6U);
		CHECK(core->reg.pstate.it, 0U);
		system_start(0xEF42D886U, TRUE, 8U);
		REG(CPACR_EL1) = 0U;
		step();
		exception(0x1FE00000U, USER + 2U, 0x480A0830U);
	}
}

static void test_neon_memory(bool thumb, bool load, bool big)
{
	uint32 insn = load ? 0xF461488DU : 0xF441488DU;
	uint32 status = (thumb ? THUMB : A32) | (big ? 0x200U : 0U);
	uint32 values[] = { 0x11223344U, 0x55667788U, 0x99AABBCCU, 0xDDEEFF00U };
	uint32 i;

	fp_start(thumb, neon_word(thumb, insn));
	core->reg.pstate.big_endian = big;
	translation();
	map(4U, 0x7000U, A64_DESC_AP1);
	core->reg.x[1] = 0x4FF8U;
	ArmDWrite(core, 20U, load ? 0U : 0x99AABBCC11223344ULL);
	ArmDWrite(core, 21U, load ? 0U : 0xDDEEFF0055667788ULL);
	for (i = 0U; i < 4U; i++) {
		word(i < 2U ? 0x7FF8U + 4U * i : 0x9000U + 4U * (i - 2U),
			load ? (big ? __builtin_bswap32(values[i]) : values[i]) : 0U);
	}
	step();
	exception(load ? 0x92000007U : 0x92000047U, USER, status);
	CHECK(REG(FAR_EL1), 0x5000U);
	CHECK(core->reg.x[1], 0x4FF8U);
	map(5U, 0x9000U, A64_DESC_AP1);
	map(2U, VBAR, 0U);
	armv8a_tlb_flush(core);
	word(VBAR + 0x600U, 0xD69F03E0U);
	step();
	step();
	CHECK(core->reg.x[1], 0x5008U);
	CHECK(ArmD(core, 20U), 0x99AABBCC11223344ULL);
	CHECK(ArmD(core, 21U), 0xDDEEFF0055667788ULL);
	for (i = 0U; i < 4U; i++) {
		uint32 value;
		memcpy(&value, memory + (i < 2U ? 0x7FF8U + 4U * i : 0x9000U + 4U * (i - 2U)), 4U);
		CHECK(value, big ? __builtin_bswap32(values[i]) : values[i]);
	}
}

static void test_neon_structures(bool thumb)
{
	uint32 status = thumb ? THUMB : A32;

	fp_start(thumb, neon_word(thumb, 0xF4E145F2U));	/* VLD2.16 into lane 3 */
	ArmDWrite(core, 20U, 0x1122334455667788ULL);
	ArmDWrite(core, 22U, 0x99AABBCCDDEEFF00ULL);
	word(0x5000U, 0x12345678U);
	core->reg.x[1] = 0x5000U;
	core->reg.x[2] = 23U;
	step();
	CHECK(ArmD(core, 20U), 0x5678334455667788ULL);
	CHECK(ArmD(core, 22U), 0x1234BBCCDDEEFF00ULL);
	CHECK(core->reg.x[1], 0x5017U);
	fp_start(thumb, neon_word(thumb, 0xF4E14FFDU));	/* VLD4.32 all lanes */
	core->reg.x[1] = 0x5000U;
	word(0x5000U, 1U);
	word(0x5004U, 2U);
	word(0x5008U, 3U);
	word(0x500CU, 4U);
	step();
	CHECK(ArmD(core, 20U), 0x100000001ULL);
	CHECK(ArmD(core, 22U), 0x200000002ULL);
	CHECK(ArmD(core, 24U), 0x300000003ULL);
	CHECK(ArmD(core, 26U), 0x400000004ULL);
	CHECK(core->reg.x[1], 0x5010U);
	fp_start(thumb, neon_word(thumb, 0xF461416DU));
	core->reg.x[1] = 0x5008U;
	step();
	exception(0x92000021U, USER, status);
	CHECK(core->reg.x[1], 0x5008U);
	fp_start(thumb, neon_word(thumb, 0xF441416DU));
	core->reg.x[1] = 0x5008U;
	step();
	exception(0x92000061U, USER, status);
	CHECK(core->reg.x[1], 0x5008U);
	fp_start(thumb, neon_word(thumb, 0xF461423DU));	/* VLD1.8, 256-bit alignment */
	core->reg.x[1] = 0x5010U;
	step();
	exception(0x92000021U, USER, status);
	fp_start(thumb, neon_word(thumb, 0xF4C1445FU));	/* VST1.16 */
	core->reg.x[1] = 0x5001U;
	step();
	exception(0x92000061U, USER, status);
	fp_start(thumb, neon_word(thumb, 0xF4614ACDU));
	core->reg.pstate.big_endian = TRUE;
	core->reg.x[1] = 0x5000U;
	word(0x5000U, 0x44332211U);
	word(0x5004U, 0x88776655U);
	step();
	CHECK(ArmD(core, 20U), 0x1122334455667788ULL);
}

static void test_neon(bool thumb)
{
	test_neon_integer(thumb);
	test_neon_widths(thumb);
	test_neon_moves(thumb);
	test_neon_fp(thumb);
	test_neon_access(thumb);
	test_neon_structures(thumb);
	test_neon_memory(thumb, FALSE, FALSE);
	test_neon_memory(thumb, TRUE, FALSE);
	test_neon_memory(thumb, FALSE, TRUE);
	test_neon_memory(thumb, TRUE, TRUE);
}


static void test_fp(bool thumb)
{
	test_neon(thumb);
	test_fp_access(thumb);
	test_fp_status(thumb);
	test_fp_conversion(thumb);
	test_fp_interrupts(thumb);
	test_fp_aliases(thumb);
	test_fp_transfers(thumb);
	test_fp_memory(thumb, FALSE, FALSE);
	test_fp_memory(thumb, TRUE, FALSE);
	test_fp_memory(thumb, FALSE, TRUE);
	test_fp_memory(thumb, TRUE, TRUE);
}

static void test_decode(void)
{
	uint32 word = 0U;
	uint32 i;
	bool seen[THUMB_ID_NUM] = { FALSE };
	bool arm_seen[ARM_ID_NUM] = { FALSE };

	for (i = 0U; i < sizeof(narrow_cases) / sizeof(narrow_cases[0]); i++) {
		CHECK(word, narrow_cases[i].first);
		for (; word <= narrow_cases[i].last; word++) {
			CHECK(thumb_decode16((uint16)word), narrow_cases[i].id);
		}
		seen[narrow_cases[i].id] = TRUE;
	}
	CHECK(word, 65536U);
	for (i = 0U; i < sizeof(thumb_cases) / sizeof(thumb_cases[0]); i++) {
		CHECK(thumb_decode32(thumb_cases[i].word), thumb_cases[i].id);
		seen[thumb_cases[i].id] = TRUE;
	}
	for (i = 0U; i < THUMB_ID_NUM; i++) {
		CHECK(seen[i], TRUE);
		CHECK(thumb_executors[i] != NULL, i != THUMB_UNDEFINED && i != THUMB_WIDE);
	}
	for (i = 0U; i < sizeof(arm_cases) / sizeof(arm_cases[0]); i++) {
		CHECK(arm_decode32(arm_cases[i].word), arm_cases[i].id);
		arm_seen[arm_cases[i].id] = TRUE;
	}
	for (i = 1U; i < ARM_ID_NUM; i++) {
		CHECK(arm_seen[i], TRUE);
		CHECK(arm_executors[i] != NULL, TRUE);
	}
	CHECK(thumb_decode32(0xEE300A00U), THUMB_VADD_f_T2_S);
	CHECK(arm_decode32(0xEE300A00U), ARM_VADD_f_A2_S);
	CHECK(arm_decode32(0xF2000840U), ARM_VADD_i_A1_Q);
	CHECK(arm_decode32(0xF420070FU), ARM_VLD1_m_A1_nowb);
	CHECK(thumb_decode32(0xF920070FU), THUMB_VLD1_m_T1_nowb);
	CHECK(arm_decode32(0xEE300900U), ARM_UNDEFINED);
	CHECK(thumb_decode32(0xEE300900U), THUMB_UNDEFINED);
	CHECK(arm_decode32(0xEE000B10U), ARM_VMOV_rs_A1);
	CHECK(thumb_decode32(0xEE800B10U), THUMB_VDUP_r_T1_D);
	CHECK(thumb_decode32(0xEF000840U), THUMB_VADD_i_T1_Q);	/* NEON */
	static const uint32 extensions[] = {
		0xF3B00302U, 0xF3B00342U, 0xF3B00382U, 0xF3B003C2U,
		0xF2020C44U, 0xF3B902C2U, 0xF3020C44U, 0xF3BA03C2U,
		0xF2A10E02U, 0xF2120D44U, 0xF3120B54U, 0xFC220D44U,
	};
	for (i = 0U; i < sizeof(extensions) / sizeof(extensions[0]); i++) {
		CHECK(arm_decode32(extensions[i]), ARM_UNDEFINED);
		CHECK(thumb_decode32(neon_word(TRUE, extensions[i])), THUMB_UNDEFINED);
	}
	CHECK(thumb_decode32(0xEE1D0F70U), THUMB_UNDEFINED);	/* CP15 uses the system dispatcher. */
}

static const struct {
	const char *name;
	uint32 status;
	uint32 r[4];
	uint32 code[5];
} programs[] = {
#define CASE(name, status, r0, r1, r2, r3, a, b, c, d, e) { #name, status, { r0, r1, r2, r3 }, { a, b, c, d, e } },
#include "insn_cases.inc"
#undef CASE
};

static void run_program(uint32 index)
{
	uint32 i;
	uint32 ec;
	uint32 expected = A64_EC_SVC32;
	const char *name = programs[index].name;
	bool skipped;

	memcpy(&memory[USER], programs[index].code, sizeof(programs[index].code));
	start(programs[index].status, USER);
	for (i = 0U; i < 32U; i++) {
		word(0x5000U + 4U * i, 32U - i);
	}
	word(0x5040U, 2U);
	for (i = 0U; i < 4U; i++) {
		core->reg.x[i] = programs[index].r[i];
	}
	if (core->reg.x[1] >= 0x40220000U) {
		core->reg.x[1] -= 0x4021B000U;
	}
	if (core->reg.x[3] == 15U || core->reg.x[3] == 16U) {
		core->reg.x[3] += USER;
	}
	core->reg.x[4] = 0x5040U;
	for (i = 5U; i <= 12U; i++) {
		core->reg.x[i] = 0x7CU + i;
	}
	core->reg.x[13] = 0x5080U;
	core->reg.x[14] = USER + 15U;
	for (i = 0U; (i < 8U) && (core->reg.pstate.el == 0U); i++) {
		step();
	}
	skipped = (programs[index].status & 0x20U) ? (programs[index].code[1] & 0xFFFFU) == 0xBF18U
		: (programs[index].code[1] >> 28U) == 1U;

	if (!skipped && (strstr(name, "UDF") || strstr(name, "HLT") || strstr(name, "HVC")
		|| strstr(name, "SMC") || strstr(name, "ERET") || strstr(name, "DCPS")
		|| strstr(name, "SRS") || strstr(name, "RFE") || strstr(name, "SUBS_PC")
		|| strstr(name, "_u_") || strstr(name, "_e_") || strstr(name, "_br_"))) {
		expected = A64_EC_UNKNOWN;
	}
	else if (strstr(name, "BKPT")) {
		expected = A64_EC_BKPT32;
	}
	else if (!skipped && strstr(name, "WFI")) {
		expected = A64_EC_WFX;
	}
	ec = (uint32)(REG(ESR_EL1) >> 26U);
	if (core->reg.pstate.el != 1U || ec != expected) {
		fprintf(stderr, "case %u %s: PC %llx, ESR %llx, expected EC %x\n",
			index, name, core->reg.pc, REG(ESR_EL1), expected);
		failures++;
	}
}

static void test_programs(void)
{
	uint32 i;

	for (i = 0U; i < sizeof(programs) / sizeof(programs[0]); i++) {
		run_program(i);
	}
}

int main(void)
{
	virtual_cpu.core_id_num = 1U;
	cpu_init();
	core = &virtual_cpu.cores[0].core;
	test_decode();
	test_return();
	test_fp(FALSE);
	test_fp(TRUE);
	test_instructions();
	test_faults();
	test_arithmetic();
	test_arm_arithmetic();
	test_arm_control();
	test_endian();
	test_pair(FALSE, FALSE);
	test_pair(FALSE, TRUE);
	test_pair(TRUE, FALSE);
	test_pair(TRUE, TRUE);
	test_thumb_control();
	test_exclusive();
	test_exclusive_mapping();
#ifdef ATHRILL_ENABLE_PARALLEL_CORES
	test_parallel_exclusive();
#endif
	test_crossing();
	test_multiple_retry(TRUE, FALSE, FALSE);
	test_multiple_retry(FALSE, FALSE, FALSE);
	test_multiple_retry(TRUE, TRUE, FALSE);
	test_multiple_retry(FALSE, TRUE, FALSE);
	test_multiple_retry(TRUE, TRUE, TRUE);
	test_multiple_retry(FALSE, TRUE, TRUE);
	test_interrupts();
	test_cp_access(FALSE);
	test_cp_access(TRUE);
	test_cp_traps(FALSE);
	test_cp_traps(TRUE);
	test_wait();
	test_order();
	test_remembered();
	test_programs();
	test_interrupt_boundaries();
#ifdef ATHRILL_ENABLE_JIT
	test_jit();
#endif
	armv8a_cpu_destroy();
	return failures ? 1 : 0;
}
