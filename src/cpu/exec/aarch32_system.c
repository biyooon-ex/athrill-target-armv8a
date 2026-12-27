#include "thumb_exec.h"
#include "arm_common/a64_pseudo_interrupt.h"
#include "arm_common/a64_pseudo_system.h"

#define CP15BEN (1U << 5U)
#define TDCC (1U << 12U)
#define TDA (1U << 9U)
#define TDRA (1U << 11U)
#define TPM (1U << 6U)
#define TPMCR (1U << 5U)
#define TID0 (1U << 15U)
#define PM_EN 1U
#define PM_SW 2U
#define PM_CR 4U
#define PM_ER 8U

/*
 * A trapped instruction has passed its condition. The architecture lets the
 * syndrome then have the condition or "always", which is what QEMU reports, too.
 */
Std_ReturnType aarch32_wait(TargetCoreType *core, bool wfe)
{
	uint32 iss = A64_ISS_COND_ALWAYS | (wfe ? 1U : 0U);
	uint32 target = 0U;

	if (wfe && A64EventRegister(core)) {
		A64EventRegisterWrite(core, FALSE);
		return STD_E_OK;
	}
	if (!wfe && a64_interrupt_pending(core)) {
		return STD_E_OK;
	}
	if (!(A64SysReg(core, A64_SYSREG_SCTLR_EL1) & (wfe ? A64_SCTLR_NTWE : A64_SCTLR_NTWI))) {
		target = a64_exception_target(core);
	}
	else if (A64SysReg(core, A64_SYSREG_HCR_EL2) & (wfe ? A64_HCR_TWE : A64_HCR_TWI)) {
		target = 2U;
	}
	if (target) {
		return a64_synchronous_exception(core, target, A64_EC_WFX, iss, A64PC(core));
	}
	if (wfe) {
		A64WaitForEvent(core);
	}
	else {
		A64WaitForInterrupt(core);
	}
	return STD_E_OK;
}

typedef struct {
	uint32 insn;
	uint32 rt;
	uint32 rt2;
	uint32 crn;
	uint32 crm;
	uint32 opc1;
	uint32 opc2;
	bool read;
	bool pair;
} Transfer;

static Std_ReturnType trap(TargetCoreType *core, const Transfer *t, uint32 target, uint32 ec)
{
	uint32 iss = A64_ISS_COND_ALWAYS | (t->rt << 5U) | (t->crm << 1U) | t->read;

	if (t->pair) {
		iss |= (t->opc1 << 16U) | (t->rt2 << 10U);
	}
	else {
		iss |= (t->opc2 << 17U) | (t->opc1 << 14U) | (t->crn << 10U);
	}
	return a64_synchronous_exception(core, target, ec, iss, A64PC(core));
}

static void result(TargetCoreType *core, const Transfer *t, uint64 value)
{
	if (t->rt == 15U) {
		ArmAPSRWrite(core, (ArmAPSR(core) & 0x0FFFFFFFU) | ((uint32)value & 0xF0000000U));
		return;
	}
	ArmRWrite(core, t->rt, (uint32)value);
	if (t->pair) {
		ArmRWrite(core, t->rt2, (uint32)(value >> 32U));
	}
}

static Std_ReturnType transfer(TargetCoreType *core, const Transfer *t, uint32 id)
{
	uint64 value;
	Std_ReturnType err;

	if (t->read) {
		err = A64SystemRead(core, id, &value);
		if (err == STD_E_OK) {
			result(core, t, value);
		}
		return err;
	}
	value = ArmR(core, t->rt);
	if (t->pair) {
		value |= (uint64)ArmR(core, t->rt2) << 32U;
	}
	else if (id == A64_SYSREG_TPIDR_EL0 || id == A64_SYSREG_PMCCNTR_EL0) {
		value |= A64SysReg(core, id) & 0xFFFFFFFF00000000ULL;
	}
	return A64SystemWrite(core, id, value);
}

/* Single transfers use CRn:CRm:Opc2, pairs use Opc1:CRm. */
#define SINGLE(n, m, op) (((n) << 7U) | ((m) << 3U) | (op))
#define PAIR(op, m) (0x800U | ((op) << 4U) | (m))

typedef enum {
	THREAD_ID,
	BARRIER,
	TIMER,
	COUNTER
} RegisterKind;

#define RO 1U
#define WO 2U
#define RW 3U

typedef struct {
	uint32 key;
	RegisterKind kind;
	uint32 access;
	uint32 id;
	uint32 enable;	/* the bits of CNTKCTL_EL1 or PMUSERENR_EL0 of which one permits it */
} Register;

static const Register cp15[] = {
	{ SINGLE(13, 0, 2), THREAD_ID, RW, A64_SYSREG_TPIDR_EL0, 0U },
	{ SINGLE(13, 0, 3), THREAD_ID, RO, A64_SYSREG_TPIDRRO_EL0, 0U },
	{ SINGLE(7, 10, 5), BARRIER, WO, 0U, 0U },
	{ SINGLE(7, 10, 4), BARRIER, WO, 0U, 0U },
	{ SINGLE(7, 5, 4), BARRIER, WO, 0U, 0U },
	{ SINGLE(14, 0, 0), TIMER, RO, A64_SYSREG_CNTFRQ_EL0, 3U },
	{ PAIR(0, 14), TIMER, RO, A64_SYSREG_CNTPCT_EL0, 1U },
	{ PAIR(1, 14), TIMER, RO, A64_SYSREG_CNTVCT_EL0, 2U },
	{ SINGLE(14, 2, 0), TIMER, RW, A64_SYSREG_CNTP_TVAL_EL0, 0x200U },
	{ SINGLE(14, 2, 1), TIMER, RW, A64_SYSREG_CNTP_CTL_EL0, 0x200U },
	{ PAIR(2, 14), TIMER, RW, A64_SYSREG_CNTP_CVAL_EL0, 0x200U },
	{ SINGLE(14, 3, 0), TIMER, RW, A64_SYSREG_CNTV_TVAL_EL0, 0x100U },
	{ SINGLE(14, 3, 1), TIMER, RW, A64_SYSREG_CNTV_CTL_EL0, 0x100U },
	{ PAIR(3, 14), TIMER, RW, A64_SYSREG_CNTV_CVAL_EL0, 0x100U },
	{ SINGLE(9, 12, 0), COUNTER, RW, A64_SYSREG_PMCR_EL0, PM_EN },
	{ SINGLE(9, 12, 1), COUNTER, RW, A64_SYSREG_PMCNTENSET_EL0, PM_EN },
	{ SINGLE(9, 12, 2), COUNTER, RW, A64_SYSREG_PMCNTENCLR_EL0, PM_EN },
	{ SINGLE(9, 12, 3), COUNTER, RW, A64_SYSREG_PMOVSCLR_EL0, PM_EN },
	{ SINGLE(9, 12, 4), COUNTER, WO, A64_SYSREG_PMSWINC_EL0, PM_EN | PM_SW },
	{ SINGLE(9, 12, 5), COUNTER, RW, A64_SYSREG_PMSELR_EL0, PM_EN | PM_ER },
	{ SINGLE(9, 12, 6), COUNTER, RO, A64_SYSREG_PMCEID0_EL0, PM_EN },
	{ SINGLE(9, 12, 7), COUNTER, RO, A64_SYSREG_PMCEID1_EL0, PM_EN },
	{ SINGLE(9, 13, 0), COUNTER, RW, A64_SYSREG_PMCCNTR_EL0, PM_EN | PM_CR },
	{ PAIR(0, 9), COUNTER, RW, A64_SYSREG_PMCCNTR_EL0, PM_EN | PM_CR },
	{ SINGLE(9, 13, 1), COUNTER, RW, A64_SYSREG_PMXEVTYPER_EL0, PM_EN },
	{ SINGLE(9, 13, 2), COUNTER, RW, A64_SYSREG_PMXEVCNTR_EL0, PM_EN | PM_ER },
	{ SINGLE(9, 14, 0), COUNTER, RO, A64_SYSREG_PMUSERENR_EL0, 0U },
	{ SINGLE(9, 14, 3), COUNTER, RW, A64_SYSREG_PMOVSSET_EL0, PM_EN },
	{ SINGLE(14, 15, 7), COUNTER, RW, A64_SYSREG_PMCCFILTR_EL0, PM_EN },
};

static bool hstr(const TargetCoreType *core, const Transfer *t)
{
	return (A64SysReg(core, A64_SYSREG_HSTR_EL2) & (1U << (t->pair ? t->crm : t->crn))) != 0U;
}

static Std_ReturnType timer(TargetCoreType *core, const Transfer *t, const Register *reg)
{
	uint64 host = A64SysReg(core, A64_SYSREG_CNTHCTL_EL2);
	uint32 ec = t->pair ? 4U : 3U;

	if (!(A64SysReg(core, A64_SYSREG_CNTKCTL_EL1) & reg->enable)) {
		return trap(core, t, a64_exception_target(core), ec);
	}
	if ((reg->enable == 1U && !(host & 1U)) || (reg->enable == 0x200U && !(host & 2U))) {
		return trap(core, t, 2U, ec);
	}
	return transfer(core, t, reg->id);
}

static Std_ReturnType pmu(TargetCoreType *core, const Transfer *t, uint32 id, uint32 enable)
{
	uint32 mdcr = (uint32)A64SysReg(core, A64_SYSREG_MDCR_EL2);
	uint32 sel = (uint32)A64SysReg(core, A64_SYSREG_PMSELR_EL0);
	uint32 ec = t->pair ? 4U : 3U;

	if ((id == A64_SYSREG_PMXEVCNTR_EL0 && sel >= 6U)
		|| (id == A64_SYSREG_PMXEVTYPER_EL0 && sel >= 6U && sel != 31U)) {
		return STD_E_DECODE;
	}
	if (!t->read && id != A64_SYSREG_PMSELR_EL0 && id != A64_SYSREG_PMSWINC_EL0) {
		enable = PM_EN;
	}
	if (enable && !(A64SysReg(core, A64_SYSREG_PMUSERENR_EL0) & enable)) {
		return trap(core, t, a64_exception_target(core), ec);
	}
	if ((mdcr & TPM) || (id == A64_SYSREG_PMCR_EL0 && (mdcr & TPMCR))
		|| ((t->pair || t->crn == 9U) && hstr(core, t))) {
		return trap(core, t, 2U, ec);
	}
	if (id == A64_SYSREG_PMXEVTYPER_EL0 && sel == 31U) {
		id = A64_SYSREG_PMCCFILTR_EL0;
	}
	if (id == A64_SYSREG_PMCCFILTR_EL0) {
		if (t->read) {
			result(core, t, A64SysReg(core, id) & 0xC0000000U);
		}
		else {
			uint64 old = A64SysReg(core, id);
			A64SysRegWrite(core, id, (old & ~0xC0000000ULL) | (ArmR(core, t->rt) & 0xC0000000U));
		}
		return STD_E_OK;
	}
	return transfer(core, t, id);
}

static Std_ReturnType barrier(TargetCoreType *core, const Transfer *t)
{
	if (!(A64SysReg(core, A64_SYSREG_SCTLR_EL1) & CP15BEN)) {
		return STD_E_DECODE;
	}
	if (hstr(core, t)) {
		return trap(core, t, 2U, 3U);
	}
	__atomic_thread_fence(__ATOMIC_SEQ_CST);
	return STD_E_OK;
}

static const Register *find_register(const Transfer *t)
{
	uint32 key = t->pair ? PAIR(t->opc1, t->crm) : SINGLE(t->crn, t->crm, t->opc2);
	uint32 i;

	for (i = 0U; i < sizeof(cp15) / sizeof(cp15[0]); i++) {
		if (cp15[i].key == key) {
			return &cp15[i];
		}
	}
	return NULL;
}

static Std_ReturnType cp15_access(TargetCoreType *core, const Transfer *t)
{
	const Register *reg;

	if (!t->pair && t->opc1 != 0U) {
		return STD_E_DECODE;
	}
	if (!t->pair && t->crn == 14U && (t->crm == 8U || t->crm == 12U) && t->opc2 < 6U) {
		uint32 base = t->crm == 8U ? A64_SYSREG_PMEVCNTR0_EL0 : A64_SYSREG_PMEVTYPER0_EL0;

		return pmu(core, t, base + t->opc2, t->crm == 8U ? PM_EN | PM_ER : PM_EN);
	}
	reg = find_register(t);
	if (reg == NULL || !(reg->access & (t->read ? RO : WO))) {
		return STD_E_DECODE;
	}
	switch (reg->kind) {
	case THREAD_ID:
		return hstr(core, t) ? trap(core, t, 2U, 3U) : transfer(core, t, reg->id);
	case BARRIER:
		return barrier(core, t);
	case TIMER:
		return timer(core, t, reg);
	default:
		return pmu(core, t, reg->id, reg->enable);
	}
}

static uint32 debug_target(const TargetCoreType *core, bool rom)
{
	uint64 mdcr = A64SysReg(core, A64_SYSREG_MDCR_EL2);

	if (A64SysReg(core, A64_SYSREG_MDSCR_EL1) & TDCC) {
		return a64_exception_target(core);
	}
	if ((A64SysReg(core, A64_SYSREG_HCR_EL2) & A64_HCR_TGE) || (mdcr & (A64_MDCR_TDE | (rom ? TDRA : TDA)))) {
		return 2U;
	}
	return 0U;
}

static uint32 debug_id(const TargetCoreType *core)
{
	uint32 dfr = (uint32)A64SysReg(core, A64_SYSREG_ID_AA64DFR0_EL1);

	return ((dfr & 0x00F00000U) << 8U) | ((dfr & 0xF000U) << 12U)
		| ((dfr & 0xF0000000U) >> 8U) | ((dfr & 15U) << 16U) | 0x8000U;
}

static Std_ReturnType cp14_access(TargetCoreType *core, const Transfer *t)
{
	uint32 target;

	if (!t->pair && t->opc1 == 7U && t->crn == 0U && t->crm == 0U && t->opc2 == 0U && t->read) {
		if (A64SysReg(core, A64_SYSREG_HCR_EL2) & TID0) {
			return trap(core, t, 2U, 5U);
		}
		result(core, t, 0U);
		return STD_E_OK;
	}
	if (t->opc1 || t->opc2) {
		return STD_E_DECODE;
	}
	if (t->read && ((t->pair && (t->crm == 1U || t->crm == 2U))
		|| (!t->pair && t->crm == 0U && (t->crn == 1U || t->crn == 2U)))) {
		target = debug_target(core, TRUE);
		if (target) {
			return trap(core, t, target, t->pair ? 12U : 5U);
		}
		result(core, t, 0U);
		return STD_E_OK;
	}
	if (t->pair || t->crn || (t->crm != 5U && (!t->read || t->crm > 1U))) {
		return STD_E_DECODE;
	}
	target = debug_target(core, FALSE);
	if (target) {
		return trap(core, t, target, 5U);
	}
	if (t->crm == 5U) {
		return transfer(core, t, A64_SYSREG_DBGDTR_EL0);
	}
	if (t->crm == 0U) {
		result(core, t, debug_id(core));
	}
	else {
		uint32 status = (uint32)A64SysReg(core, A64_SYSREG_MDSCR_EL1);
		result(core, t, (status & 0x6000903CU) | 0x40000U);
	}
	return STD_E_OK;
}

static Std_ReturnType debug_memory(TargetCoreType *core, const Transfer *t)
{
	uint32 imm = t->insn & 255U;
	uint32 base = t->crn;
	uint32 offset = (t->insn >> 23U) & 1U;
	uint32 pre = (t->insn >> 24U) & 1U;
	uint32 wb = (t->insn >> 21U) & 1U;
	uint32 am = (pre << 1U) | wb;
	uint32 target;
	uint32 address;
	uint32 updated;
	uint32 value;
	Std_ReturnType err;

	if (t->rt != 5U || (t->insn & (1U << 22U)) || (!am && !offset)
		|| (base == 15U && (!t->read || wb || (!pre && core->reg.pstate.thumb)))) {
		return STD_E_DECODE;
	}
	if (base == 15U) {
		am |= 4U;
	}
	target = debug_target(core, FALSE);
	if (target) {
		uint32 iss = A64_ISS_COND_ALWAYS | (imm << 12U) | (base << 5U)
			| (offset << 4U) | (am << 1U) | t->read;

		return a64_synchronous_exception(core, target, 6U, iss, A64PC(core));
	}
	address = base == 15U ? ArmPC(core) & ~3U : ArmR(core, base);
	updated = offset ? address + 4U * imm : address - 4U * imm;
	if (pre) {
		address = updated;
	}
	if (t->read) {
		err = ArmMemA_R(core, address, 4U, &value);
		if (err == STD_E_OK) {
			err = A64SystemWrite(core, A64_SYSREG_DBGDTR_EL0, value);
		}
	}
	else {
		err = ArmMemA_W(core, address, 4U, (uint32)A64SysReg(core, A64_SYSREG_DBGDTR_EL0));
	}
	if (err == STD_E_OK && wb) {
		ArmRWrite(core, base, updated);
	}
	return err;
}

Std_ReturnType aarch32_coprocessor(TargetCoreType *core, uint32 insn)
{
	uint32 cp = (insn >> 8U) & 15U;
	uint32 group = (insn >> 24U) & 15U;
	Transfer t = {
		.insn = insn,
		.rt = (insn >> 12U) & 15U,
		.crn = (insn >> 16U) & 15U,
		.crm = insn & 15U,
		.read = (insn & (1U << 20U)) != 0U,
	};

	/* The unconditional coprocessor space has no EL0 accessors. */
	if (cp < 14U || (insn >> 28U) == 15U) {
		return STD_E_DECODE;
	}
	if (group == 14U && (insn & 16U)) {
		t.opc1 = (insn >> 21U) & 7U;
		t.opc2 = (insn >> 5U) & 7U;
		if (!t.read && t.rt == 15U) {
			return STD_E_DECODE;
		}
	}
	else if ((insn & 0x0FE00000U) == 0x0C400000U) {
		t.pair = TRUE;
		t.opc1 = (insn >> 4U) & 15U;
		t.rt2 = t.crn;
		if (t.rt == 15U || t.rt2 == 15U || (t.read && t.rt == t.rt2)) {
			return STD_E_DECODE;
		}
	}
	else if (cp == 14U && (group == 12U || group == 13U)) {
		return debug_memory(core, &t);
	}
	else {
		return STD_E_DECODE;
	}
	return cp == 15U ? cp15_access(core, &t) : cp14_access(core, &t);
}
