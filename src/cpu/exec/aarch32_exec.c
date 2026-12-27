#include "thumb_exec.h"
#include "arm_common/a64_helpers.h"
#include <stdlib.h>
#include <string.h>

#define THUMB_FIRST_WIDE 0xE800U	/* a first half from here on belongs to an instruction of 4 bytes */

Std_ReturnType aarch32_svc(TargetCoreType *core, uint32 imm)
{
	core->reg.pstate.it = (uint8)ArmITAdvance(core->reg.pstate.it);
	return a64_synchronous_exception(core, a64_exception_target(core), A64_EC_SVC32, imm, core->next_pc);
}

static Std_ReturnType undefined(TargetCoreType *core, uint32 insn)
{
	(void)core;
	(void)insn;
	return STD_E_DECODE;
}

static void decode(uint32 insn, Armv8aInsnKind kind, Armv8aDecodedInsn32 *decoded)
{
	ArmId arm;
	ThumbId thumb;

	decoded->insn = insn;
	decoded->kind = (uint8)kind;
	decoded->condition = ARM_COND_AL;
	if (kind == Armv8aInsn_A32) {
		arm = arm_decode32(insn);
		decoded->condition = (uint8)(insn >> 28U);
		decoded->execute = (arm == ARM_UNDEFINED) ? aarch32_coprocessor : arm_executors[arm];
		if ((arm == ARM_BKPT_A1) && (decoded->condition != ARM_COND_AL)) {
			decoded->condition = ARMV8A_CONDITION_NONE;
			decoded->execute = undefined;
		}
		return;
	}
	thumb = (kind == Armv8aInsn_T32) ? thumb_decode16((uint16)insn) : thumb_decode32(insn);
	if (thumb == THUMB_BKPT_T1) {
		decoded->condition = ARMV8A_CONDITION_NONE;
	}
	decoded->execute = thumb_executors[thumb];
	if (thumb == THUMB_UNDEFINED) {
		decoded->execute = (kind == Armv8aInsn_T32) ? undefined : aarch32_coprocessor;
	}
}

/* An instruction without a place in the decode cache */
static __attribute__((noinline)) Std_ReturnType fetch_single(TargetCoreType *core, Armv8aDecodedInsn32 *decoded)
{
	uint32 pc = (uint32)core->reg.pc;
	uint32 size = core->reg.pstate.thumb ? 2U : 4U;
	Armv8aInsnKind kind = core->reg.pstate.thumb ? Armv8aInsn_T32 : Armv8aInsn_A32;
	uint32 insn;
	uint32 second;
	Std_ReturnType err = armv8a_fetch_aarch32(core, pc, size, &insn);

	if (err != STD_E_OK) {
		return err;
	}
	if ((size == 2U) && (thumb_decode16((uint16)insn) == THUMB_WIDE)) {
		err = armv8a_fetch_aarch32(core, pc + 2U, 2U, &second);
		if (err != STD_E_OK) {
			return err;
		}
		insn = (insn << 16U) | second;
		size = 4U;
		kind = Armv8aInsn_T32_WIDE;
	}
	core->next_pc = pc + size;
	decode(insn, kind, decoded);
	return STD_E_OK;
}

/* The page's part for A32 and T32. It is the core's own: other cores do not look at it. */
static Armv8aDecodedInsn32 *entries_of(Armv8aDecodePage *page)
{
	if (page->entries32 == NULL) {
		page->entries32 = calloc(ARMV8A_DECODE_PAGE_ENTRIES32, sizeof(*page->entries32));
	}
	return page->entries32;
}

/* The instruction in the memory now, and its place; NULL: it has none */
static inline Armv8aDecodedInsn32 *find_entry(TargetCoreType *core, uint32 *insn, Armv8aInsnKind *kind)
{
	uint32 offset = (uint32)core->reg.pc & ARMV8A_PAGE_MASK;
	Armv8aDecodedInsn32 *entry = entries_of(core->code_page);
	const uint8 *code = &core->code_page->code[offset];
	uint16 half;

	if (entry == NULL) {
		return NULL;
	}
	entry += offset / 2U;
	if (core->reg.pstate.thumb == 0U) {
		*kind = Armv8aInsn_A32;
		memcpy(insn, code, 4U);
		return entry;
	}
	*kind = Armv8aInsn_T32;
	memcpy(&half, code, 2U);
	*insn = half;
	if (half < THUMB_FIRST_WIDE) {
		return entry;
	}
	if (offset == (ARMV8A_PAGE_SIZE - 2U)) {
		return NULL;
	}
	*kind = Armv8aInsn_T32_WIDE;
	memcpy(&half, &code[2], 2U);
	*insn = (*insn << 16U) | half;
	return entry;
}

Std_ReturnType aarch32_fetch(TargetCoreType *core, Armv8aDecodedInsn32 *single, const Armv8aDecodedInsn32 **found)
{
	Armv8aDecodedInsn32 *entry = NULL;
	Armv8aInsnKind kind;
	uint32 insn;
	Std_ReturnType err;

	if ((core->reg.pc & (core->reg.pstate.thumb ? 1U : 3U)) != 0U) {
		return a64_pc_alignment_fault(core);
	}
	if (core->code_address != armv8a_code_address(core)) {
		err = armv8a_fetch_page(core);
		if (err != STD_E_OK) {
			return err;
		}
	}
	if (core->code_page != NULL) {
		entry = find_entry(core, &insn, &kind);
	}
	if (entry == NULL) {
		*found = single;
		return fetch_single(core, single);
	}
	if ((entry->insn != insn) || (entry->kind != kind)) {
		decode(insn, kind, entry);
	}
	core->next_pc = (uint32)core->reg.pc + ((kind == Armv8aInsn_T32) ? 2U : 4U);
	*found = entry;
	return STD_E_OK;
}

static inline Std_ReturnType execute_thumb(TargetCoreType *core, const Armv8aDecodedInsn32 *decoded)
{
	uint32 it = core->reg.pstate.it;
	Std_ReturnType err;

	if (!ArmInITBlock(it) || (decoded->condition == ARMV8A_CONDITION_NONE)) {
		return decoded->execute(core, decoded->insn);
	}
	if (!A64ConditionHolds(ArmITCondition(it), &core->reg.flags)) {
		core->reg.pstate.it = (uint8)ArmITAdvance(it);
		return STD_E_OK;
	}
	err = decoded->execute(core, decoded->insn);
	if (err == STD_E_OK) {
		core->reg.pstate.it = (uint8)ArmITAdvance(it);
	}
	return err;
}

static inline Std_ReturnType execute_arm(TargetCoreType *core, const Armv8aDecodedInsn32 *decoded)
{
	if ((decoded->condition < ARM_COND_AL) && !A64ConditionHolds(decoded->condition, &core->reg.flags)) {
		return STD_E_OK;
	}
	return decoded->execute(core, decoded->insn);
}

Std_ReturnType aarch32_execute(TargetCoreType *core, const Armv8aDecodedInsn32 *decoded)
{
	Std_ReturnType err = (decoded->kind == Armv8aInsn_A32) ? execute_arm(core, decoded) : execute_thumb(core, decoded);

	return (err == STD_E_INVALID) ? STD_E_DECODE : err;
}
