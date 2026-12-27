/*
 * The A32 and Thumb instructions of the EL0 transition probe.
 */
#include "aarch32_exec.h"
#include "arm_common/arm_pseudo_arith.h"
#include "arm_common/arm_pseudo_branch.h"
#include "arm_common/arm_pseudo_load.h"

Std_ReturnType aarch32_fetch(TargetCoreType *core, uint32 *insn)
{
	uint32 pc = (uint32)core->reg.pc;
	uint32 size = core->reg.pstate.thumb ? 2U : 4U;
	uint32 second;
	Std_ReturnType err;

	if ((pc & (size - 1U)) != 0U) {
		return a64_pc_alignment_fault(core);
	}
	err = armv8a_fetch_aarch32(core, pc, size, insn);
	if (err != STD_E_OK) {
		return err;
	}
	if ((size == 2U) && (*insn >= 0xE800U)) {
		err = armv8a_fetch_aarch32(core, pc + 2U, 2U, &second);
		if (err != STD_E_OK) {
			return err;
		}
		*insn = (*insn << 16U) | second;
		size = 4U;
	}
	core->next_pc = pc + size;
	return STD_E_OK;
}

static Std_ReturnType add(TargetCoreType *core, uint32 cond, uint32 d, uint32 n, uint32 imm, bool setflags)
{
	arm_dp_imm_input_type in = { .cond = cond, .imm32 = imm, .setflags = setflags };
	arm_dp_output_type out;

	ARM_SET_REG(core, &in, Rd, d);
	ARM_SET_REG(core, &in, Rn, n);
	return arm_pseudo_add_imm(core, &in, &out);
}

static Std_ReturnType load(TargetCoreType *core, uint32 cond, uint32 t, uint32 n, uint32 imm, bool positive)
{
	arm_ls_imm_input_type in = { .cond = cond, .imm32 = imm, .index = TRUE, .add = positive };
	arm_ls_output_type out;

	ARM_SET_REG(core, &in, Rt, t);
	ARM_SET_REG(core, &in, Rn, n);
	if (n == ARM_REG_PC) {
		in.Rn.regData = Align(in.Rn.regData, 4U);
	}
	return arm_pseudo_ldr_imm(core, &in, &out);
}

static Std_ReturnType branch(TargetCoreType *core, uint32 cond, uint32 offset)
{
	arm_b_input_type in = { .cond = cond, .imm32 = offset };
	arm_b_output_type out;

	return arm_pseudo_b(core, &in, &out);
}

static Std_ReturnType exchange(TargetCoreType *core, uint32 cond, uint32 m, bool link)
{
	arm_blx_reg_input_type in = { .cond = cond };
	arm_b_output_type out;

	ARM_SET_REG(core, &in, Rm, m);
	return link ? arm_pseudo_blx_reg(core, &in, &out) : arm_pseudo_bx(core, &in, &out);
}

static Std_ReturnType svc(TargetCoreType *core, uint32 imm)
{
	core->reg.pstate.it = (uint8)ArmITAdvance(core->reg.pstate.it);
	return a64_synchronous_exception(core, a64_exception_target(core), A64_EC_SVC32, imm, core->next_pc);
}

static Std_ReturnType missing(TargetCoreType *core, uint32 insn)
{
	core->fault = "AArch32 instruction without an executor";
	core->fault_address = insn;
	return STD_E_EXEC;
}

static Std_ReturnType execute_arm(TargetCoreType *core, uint32 insn)
{
	uint32 cond = insn >> 28U;
	uint32 n = (insn >> 16U) & 15U;
	uint32 d = (insn >> 12U) & 15U;

	if ((insn & 0xFFF000F0U) == 0xE1200070U) {
		return a64_breakpoint(core, A64_EC_BKPT32, ((insn >> 4U) & 0xFFF0U) | (insn & 15U));
	}
	if (cond == 15U) {
		return missing(core, insn);
	}
	if ((insn & 0x0FE00000U) == 0x02800000U) {
		if ((d == ARM_REG_PC) && ARM_BIT(insn, 20U)) {
			return STD_E_DECODE;
		}
		return add(core, cond, d, n, ARMExpandImm(insn & 0xFFFU), ARM_BIT(insn, 20U));
	}
	if ((insn & 0x0F700000U) == 0x05100000U) {
		return load(core, cond, d, n, insn & 0xFFFU, ARM_BIT(insn, 23U));
	}
	if ((insn & 0x0F000000U) == 0x0A000000U) {
		return branch(core, cond, SignExtend(insn << 2U, 26U));
	}
	if ((insn & 0x0FFFFFD0U) == 0x012FFF10U) {
		return exchange(core, cond, insn & 15U, ARM_BIT(insn, 5U));
	}
	if (!ConditionHolds(cond, ArmAPSR(core))) {
		return STD_E_OK;
	}
	if ((insn & 0x0F000000U) == 0x0F000000U) {
		return svc(core, insn & 0xFFFFU);
	}
	if ((insn & 0x0FF000F0U) == 0x07F000F0U) {
		return STD_E_DECODE;
	}
	return missing(core, insn);
}

static Std_ReturnType execute_thumb16(TargetCoreType *core, uint32 insn, uint32 cond)
{
	uint32 d = (insn >> 8U) & 7U;

	if ((insn & 0xF800U) == 0x3000U) {
		return add(core, cond, d, d, insn & 0xFFU, !ArmInITBlock(core->reg.pstate.it));
	}
	if ((insn & 0xF800U) == 0x6800U) {
		return load(core, cond, insn & 7U, (insn >> 3U) & 7U, ((insn >> 6U) & 31U) << 2U, TRUE);
	}
	if ((insn & 0xF800U) == 0xE000U) {
		return branch(core, cond, SignExtend(insn << 1U, 12U));
	}
	if ((insn & 0xFF07U) == 0x4700U) {
		return exchange(core, cond, (insn >> 3U) & 15U, ARM_BIT(insn, 7U));
	}
	if ((insn & 0xFF00U) == 0xBE00U) {
		return a64_breakpoint(core, A64_EC_BKPT32, insn & 0xFFU);
	}
	if (!ConditionHolds(cond, ArmAPSR(core))) {
		return STD_E_OK;
	}
	if ((insn & 0xFF00U) == 0xDF00U) {
		return svc(core, insn & 0xFFU);
	}
	if ((insn & 0xFF00U) == 0xDE00U) {
		return STD_E_DECODE;
	}
	if ((insn & 0xF000U) == 0xD000U) {
		return branch(core, (insn >> 8U) & 15U, SignExtend(insn << 1U, 9U));
	}
	if (((insn & 0xFF00U) == 0xBF00U) && ((insn & 15U) != 0U)) {
		if (ArmInITBlock(core->reg.pstate.it) || ((insn & 0xF0U) == 0xF0U)) {
			return STD_E_INVALID;
		}
		core->reg.pstate.it = (uint8)insn;
		return STD_E_OK;
	}
	return missing(core, insn);
}

static Std_ReturnType execute_thumb32(TargetCoreType *core, uint32 insn, uint32 cond)
{
	uint32 n = (insn >> 16U) & 15U;

	if ((insn & 0xFBE08000U) == 0xF1000000U) {
		uint32 imm = ((insn >> 15U) & 0x800U) | ((insn >> 4U) & 0x700U) | (insn & 0xFFU);
		uint32 d = (insn >> 8U) & 15U;

		if ((n == ARM_REG_PC) || (d == ARM_REG_PC) || ThumbExpandImmUnpredictable(imm)) {
			return missing(core, insn);
		}
		return add(core, cond, d, n, ThumbExpandImm(imm), ARM_BIT(insn, 20U));
	}
	if ((insn & 0xFFF00000U) == 0xF8D00000U) {
		return load(core, cond, (insn >> 12U) & 15U, n, insn & 0xFFFU, TRUE);
	}
	if ((insn & 0xF800D000U) == 0xF0009000U) {
		uint32 s = ARM_BIT(insn, 26U);
		uint32 i1 = 1U ^ s ^ ARM_BIT(insn, 13U);
		uint32 i2 = 1U ^ s ^ ARM_BIT(insn, 11U);
		uint32 offset = (s << 24U) | (i1 << 23U) | (i2 << 22U) | ((insn >> 4U) & 0x3FF000U) | ((insn & 0x7FFU) << 1U);

		return branch(core, cond, SignExtend(offset, 25U));
	}
	if (!ConditionHolds(cond, ArmAPSR(core))) {
		return STD_E_OK;
	}
	if ((insn & 0xFFF0F000U) == 0xF7F0A000U) {
		return STD_E_DECODE;
	}
	return missing(core, insn);
}

Std_ReturnType aarch32_execute(TargetCoreType *core, uint32 insn)
{
	uint32 it = core->reg.pstate.it;
	uint32 cond = ArmInITBlock(it) ? ArmITCondition(it) : ARM_COND_AL;
	Std_ReturnType err;

	if (!core->reg.pstate.thumb) {
		return execute_arm(core, insn);
	}
	err = (A64InstructionLength(core) == 2U) ? execute_thumb16(core, insn, cond) : execute_thumb32(core, insn, cond);
	if ((err == STD_E_OK) && ArmInITBlock(it)) {
		core->reg.pstate.it = (uint8)ArmITAdvance(it);
	}
	return err;
}
