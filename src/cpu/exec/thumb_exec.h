#ifndef ATHRILL_ARMV8A_THUMB_EXEC_H
#define ATHRILL_ARMV8A_THUMB_EXEC_H

#include "aarch32_exec.h"
#include "thumb_decode.h"
#include "arm_decode.h"
#include "arm_common/arm_profile.h"
#include "arm_common/arm_pseudo_it.h"

typedef Std_ReturnType (*AArch32Executor)(TargetCoreType *core, uint32 insn);
extern const AArch32Executor thumb_executors[THUMB_ID_NUM];
extern const AArch32Executor arm_executors[ARM_ID_NUM];

static inline Std_ReturnType aarch32_setend(TargetCoreType *core, uint32 e)
{
	if (core->reg.pstate.it || (core->reg.system[A64_SYSREG_SCTLR_EL1] & A64_SCTLR_SED)) {
		return STD_E_DECODE;
	}
	core->reg.pstate.big_endian = (uint8)e;
	return STD_E_OK;
}

static inline bool thumb_in_it(const TargetCoreType *core)
{
	return ArmInITBlock(core->reg.pstate.it);
}

static inline bool thumb_not_last(const TargetCoreType *core)
{
	return thumb_in_it(core) && !ArmLastInITBlock(core->reg.pstate.it);
}

static inline Std_ReturnType thumb_it(TargetCoreType *core, uint32 firstcond, uint32 mask)
{
	arm_it_input_type in = { .firstcond = firstcond, .mask = mask };

	if (thumb_in_it(core) || (firstcond == 15U) || ((firstcond == 14U) && (BitCount(mask) != 1U))) {
		return STD_E_DECODE;
	}
	if ((core->reg.system[A64_SYSREG_SCTLR_EL1] & 0x80U) && ((mask & 7U) != 0U)) {
		return STD_E_DECODE;
	}
	return arm_pseudo_it(core, &in);
}

static inline uint32 thumb_offset(uint32 s, uint32 j1, uint32 j2, uint32 imm10, uint32 imm11)
{
	uint32 i1 = 1U ^ s ^ j1;
	uint32 i2 = 1U ^ s ^ j2;

	return SignExtend((s << 24U) | (i1 << 23U) | (i2 << 22U) | (imm10 << 12U) | (imm11 << 1U), 25U);
}

#endif
