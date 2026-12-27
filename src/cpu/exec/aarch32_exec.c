#include "thumb_exec.h"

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
	if ((size == 2U) && (thumb_decode16((uint16)*insn) == THUMB_WIDE)) {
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

Std_ReturnType aarch32_svc(TargetCoreType *core, uint32 imm)
{
	core->reg.pstate.it = (uint8)ArmITAdvance(core->reg.pstate.it);
	return a64_synchronous_exception(core, a64_exception_target(core), A64_EC_SVC32, imm, core->next_pc);
}

static Std_ReturnType execute_arm(TargetCoreType *core, uint32 insn)
{
	ArmId id = arm_decode32(insn);
	uint32 cond = insn >> 28U;

	if (id == ARM_BKPT_A1 && cond != ARM_COND_AL) {
		return STD_E_DECODE;
	}
	if (!ConditionHolds(cond, ArmAPSR(core))) {
		return STD_E_OK;
	}
	if (id == ARM_UNDEFINED) {
		return aarch32_coprocessor(core, insn);
	}
	return arm_executors[id](core, insn);
}

static Std_ReturnType execute_thumb(TargetCoreType *core, uint32 insn)
{
	ThumbId id = (A64InstructionLength(core) == 2U) ? thumb_decode16((uint16)insn) : thumb_decode32(insn);
	uint32 it = core->reg.pstate.it;
	Std_ReturnType err;

	if (id == THUMB_BKPT_T1) {
		return thumb_executors[id](core, insn);
	}
	if (ArmInITBlock(it) && !ConditionHolds(ArmITCondition(it), ArmAPSR(core))) {
		core->reg.pstate.it = (uint8)ArmITAdvance(it);
		return STD_E_OK;
	}
	if (id == THUMB_UNDEFINED) {
		if (A64InstructionLength(core) != 4U) {
			return STD_E_DECODE;
		}
		err = aarch32_coprocessor(core, insn);
	}
	else {
		err = thumb_executors[id](core, insn);
	}
	if ((err == STD_E_OK) && ArmInITBlock(it)) {
		core->reg.pstate.it = (uint8)ArmITAdvance(it);
	}
	return err;
}

Std_ReturnType aarch32_execute(TargetCoreType *core, uint32 insn)
{
	Std_ReturnType err = core->reg.pstate.thumb ? execute_thumb(core, insn) : execute_arm(core, insn);

	return (err == STD_E_INVALID) ? STD_E_DECODE : err;
}
