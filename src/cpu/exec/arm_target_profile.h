/* The AArch32 User view of the core. */
#ifndef ATHRILL_ARMV8A_ARM_TARGET_PROFILE_H
#define ATHRILL_ARMV8A_ARM_TARGET_PROFILE_H

#include "arm_common/a64_pseudo_exception.h"
#include "device_access.h"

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

static inline uint64 ArmDataOrder(const TargetCoreType *core, uint64 value, uint32 size)
{
	if (!core->reg.pstate.big_endian || (size == 1U)) {
		return value;
	}
	if (size == 2U) {
		return __builtin_bswap16((uint16)value);
	}
	if (size == 4U) {
		return __builtin_bswap32((uint32)value);
	}
	/* The first register of an exclusive pair holds the lower-address word. */
	return ((uint64)__builtin_bswap32((uint32)(value >> 32U)) << 32U) | __builtin_bswap32((uint32)value);
}

static inline Std_ReturnType ArmMemU_R(TargetCoreType *core, uint32 address, uint32 size, uint32 *value)
{
	uint64 data;
	Std_ReturnType err;

	if (address > UINT32_MAX - (size - 1U)) {
		err = armv8a_user_wrap(core, address, size, FALSE, &data);
	}
	else {
		err = armv8a_memory_read(core, address, size, A64AccessType_NORMAL, &data);
	}

	if (err == STD_E_OK) {
		*value = (uint32)ArmDataOrder(core, data, size);
	}
	return err;
}

static inline Std_ReturnType ArmMemU_unpriv_R(TargetCoreType *core, uint32 address, uint32 size, uint32 *value)
{
	return ArmMemU_R(core, address, size, value);
}

static inline Std_ReturnType ArmMemU_W(TargetCoreType *core, uint32 address, uint32 size, uint32 value)
{
	return armv8a_user_write(core, address, size, ArmDataOrder(core, value, size));
}

static inline Std_ReturnType ArmMemU_unpriv_W(TargetCoreType *core, uint32 address, uint32 size, uint32 value)
{
	return ArmMemU_W(core, address, size, value);
}

static inline Std_ReturnType ArmMemA_R(TargetCoreType *core, uint32 address, uint32 size, uint32 *value)
{
	if ((address & (size - 1U)) != 0U) {
		return A64AlignmentFault(core, address, FALSE);
	}
	return ArmMemU_R(core, address, size, value);
}

static inline Std_ReturnType ArmMemA_W(TargetCoreType *core, uint32 address, uint32 size, uint32 value)
{
	if ((address & (size - 1U)) != 0U) {
		return A64AlignmentFault(core, address, TRUE);
	}
	return ArmMemU_W(core, address, size, value);
}

/* One access at a multiple of 8: other cores see both words or none. */
#define ARM_PROFILE_DUAL_ACCESS
static inline Std_ReturnType ArmDualRead(TargetCoreType *core, uint32 address, uint32 *data, uint32 *data2)
{
	uint64 value;
	Std_ReturnType err;

	if ((address & 7U) != 0U) {
		err = ArmMemA_R(core, address, 4U, data);
		return (err != STD_E_OK) ? err : ArmMemA_R(core, address + 4U, 4U, data2);
	}
	err = armv8a_memory_read(core, address, 8U, A64AccessType_NORMAL, &value);
	if (err == STD_E_OK) {
		*data = (uint32)ArmDataOrder(core, (uint32)value, 4U);
		*data2 = (uint32)ArmDataOrder(core, (uint32)(value >> 32U), 4U);
	}
	return err;
}

static inline Std_ReturnType ArmDualWrite(TargetCoreType *core, uint32 address, uint32 data, uint32 data2)
{
	Std_ReturnType err;

	if ((address & 7U) != 0U) {
		err = ArmMemA_W(core, address, 4U, data);
		return (err != STD_E_OK) ? err : ArmMemA_W(core, address + 4U, 4U, data2);
	}
	return armv8a_user_write(core, address, 8U, (ArmDataOrder(core, data2, 4U) << 32U) | ArmDataOrder(core, data, 4U));
}

#define ARM_PROFILE_EXCLUSIVE_ACCESS
Std_ReturnType ArmExclusiveRead(TargetCoreType *core, uint32 address, uint32 size, uint64 *value);
Std_ReturnType ArmExclusiveWrite(TargetCoreType *core, uint32 address, uint32 size, uint64 value, bool *pass);

static inline void ArmClearExclusiveLocal(TargetCoreType *core)
{
	A64ClearExclusiveLocal(core);
}

static inline void ArmITStateWrite(TargetCoreType *core, uint32 itstate)
{
	core->reg.pstate.it = (uint8)itstate;
}

static inline bool ArmIntegerZeroDivideTrappingEnabled(const TargetCoreType *core)
{
	(void)core;
	return FALSE;
}

static inline Std_ReturnType ArmGenerateIntegerZeroDivide(TargetCoreType *core)
{
	return a64_undefined(core);
}

#endif
