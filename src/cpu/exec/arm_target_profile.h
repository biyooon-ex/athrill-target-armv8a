/* The AArch32 User view of the core. */
#ifndef ATHRILL_ARMV8A_ARM_TARGET_PROFILE_H
#define ATHRILL_ARMV8A_ARM_TARGET_PROFILE_H

#include "arm_common/a64_pseudo_exception.h"

static inline uint32 ArmR(const TargetCoreType *core, uint32 n)
{
	return armv8a_user_register(core, n);
}

static inline void ArmRWrite(TargetCoreType *core, uint32 n, uint32 value)
{
	core->reg.x[n] = value;
}

static inline uint32 ArmPC(const TargetCoreType *core)
{
	return (uint32)core->reg.pc + (core->reg.pstate.thumb ? 4U : 8U);
}

static inline ArmInstrSet ArmCurrentInstrSet(const TargetCoreType *core)
{
	return core->reg.pstate.thumb ? InstrSet_Thumb : InstrSet_ARM;
}

static inline uint32 ArmAPSR(const TargetCoreType *core)
{
	return a32_apsr(core->reg.pstate, core->reg.flags);
}

static inline void ArmAPSRWrite(TargetCoreType *core, uint32 apsr)
{
	core->reg.flags.n = ARM_BIT(apsr, ARM_APSR_BITPOS_N);
	core->reg.flags.z = ARM_BIT(apsr, ARM_APSR_BITPOS_Z);
	core->reg.flags.c = ARM_BIT(apsr, ARM_APSR_BITPOS_C);
	core->reg.flags.v = ARM_BIT(apsr, ARM_APSR_BITPOS_V);
	core->reg.pstate.q = ARM_BIT(apsr, ARM_APSR_BITPOS_Q);
	core->reg.pstate.ge = (apsr & ARM_APSR_GE) >> ARM_APSR_BITPOS_GE;
}

static inline Std_ReturnType ArmBranchWritePC(TargetCoreType *core, uint32 address)
{
	core->next_pc = address & (core->reg.pstate.thumb ? ~1U : ~3U);
	return STD_E_OK;
}

static inline Std_ReturnType ArmBXWritePC(TargetCoreType *core, uint32 address)
{
	core->reg.pstate.thumb = address & 1U;
	return ArmBranchWritePC(core, address);
}

static inline Std_ReturnType ArmBLXWritePC(TargetCoreType *core, uint32 address)
{
	return ArmBXWritePC(core, address);
}

static inline Std_ReturnType ArmLoadWritePC(TargetCoreType *core, uint32 address)
{
	return ArmBXWritePC(core, address);
}

static inline Std_ReturnType ArmALUWritePC(TargetCoreType *core, uint32 address)
{
	return core->reg.pstate.thumb ? ArmBranchWritePC(core, address) : ArmBXWritePC(core, address);
}

static inline Std_ReturnType ArmMemU_R(TargetCoreType *core, uint32 address, uint32 size, uint32 *value)
{
	uint64 data;
	Std_ReturnType err = armv8a_memory_read(core, address, size, A64AccessType_NORMAL, &data);

	if (err == STD_E_OK) {
		*value = (uint32)data;
	}
	return err;
}

static inline Std_ReturnType ArmMemU_unpriv_R(TargetCoreType *core, uint32 address, uint32 size, uint32 *value)
{
	return ArmMemU_R(core, address, size, value);
}

#endif
