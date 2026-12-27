#ifndef ATHRILL_ARMV8A_AARCH32_FP_H
#define ATHRILL_ARMV8A_AARCH32_FP_H

#include "arm_common/arm_profile.h"
#include "arm_common/a64_pseudo_fp.h"

static inline uint32 ArmS(const TargetCoreType *core, uint32 n)
{
	return (uint32)A64Elem(&core->reg.v[n / 4U], n % 4U, 32U);
}

static inline void ArmSWrite(TargetCoreType *core, uint32 n, uint32 value)
{
	A64ElemWrite(&core->reg.v[n / 4U], n % 4U, 32U, value);
}

static inline uint64 ArmD(const TargetCoreType *core, uint32 n)
{
	return core->reg.v[n / 2U].part[n % 2U];
}

static inline void ArmDWrite(TargetCoreType *core, uint32 n, uint64 value)
{
	core->reg.v[n / 2U].part[n % 2U] = value;
}

#define A32_FPSR_MASK (0xF0000000U | A64_FPSR_QC | A64_FPSR_CUMULATIVE)

static inline uint32 ArmFPSCR(const TargetCoreType *core)
{
	return (A64SysReg(core, A64_SYSREG_FPCR) & A64_FPCR_CONTROL)
		| (A64SysReg(core, A64_SYSREG_FPSR) & A32_FPSR_MASK);
}

static inline void ArmFPSCRWrite(TargetCoreType *core, uint32 value)
{
	uint64 control = A64SysReg(core, A64_SYSREG_FPCR) & ~(uint64)A64_FPCR_CONTROL;
	uint64 status = A64SysReg(core, A64_SYSREG_FPSR) & ~(uint64)A32_FPSR_MASK;

	A64SysRegWrite(core, A64_SYSREG_FPCR, control | (value & A64_FPCR_CONTROL));
	A64SysRegWrite(core, A64_SYSREG_FPSR, status | (value & A32_FPSR_MASK));
}

static inline Std_ReturnType ArmExecuteFPCheck(TargetCoreType *core)
{
	return a64_check_fp_enabled(core);
}

static inline bool ArmFPHostFast(const TargetCoreType *core)
{
	(void)core;
	return FALSE;
}

static inline bool ArmFPBigEndian(const TargetCoreType *core)
{
	return core->reg.pstate.big_endian;
}

#define ARM_PROFILE_FP_A
#include "arm_common/arm_pseudo_fp_ls.h"
#include "arm_common/arm_pseudo_fp_convert.h"

#endif
