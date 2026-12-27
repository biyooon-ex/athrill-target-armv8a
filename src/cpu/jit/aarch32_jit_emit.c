/*
 * The translation of single A32 and T32 instructions. The comments of the
 * pseudo-code are in athrill-arm-common (arm_pseudo_*.h).
 *
 * Addresses and results have 32 bits: a register's upper half becomes zero as
 * with the executors. The data is little-endian (a64_jit_run()).
 */
#include "aarch32_jit.h"
#include "a64_exec.h"
#include "cpu.h"
#include "cpu_config_ops.h"

typedef char aarch32_state_is_a_word[((offsetof(TargetCoreType, reg.pstate.il) % 4U) == 0U) ? 1 : -1];

/* PSTATE's bytes that a64_jit_state() has */
#define STATE athrill_jit_core((uint32)offsetof(TargetCoreType, reg.pstate.il), 4U)

/* ------------------------------------------------------------------ */
/* Instructions of a block */

static Armv8aInsnKind kind_of(const A64JitEmitter *e)
{
	if ((e->state & A64_JIT_STATE_THUMB) == 0U) {
		return Armv8aInsn_A32;
	}
	return (e->size == 2U) ? Armv8aInsn_T32 : Armv8aInsn_T32_WIDE;
}

A64Executor aarch32_jit_executor(const A64JitEmitter *e)
{
	Armv8aDecodedInsn32 decoded;

	aarch32_decode(e->insn, kind_of(e), &decoded);
	return decoded.execute;
}

static A64JitTranslator translator_of(uint32 insn, Armv8aInsnKind kind)
{
	if (kind == Armv8aInsn_A32) {
		return arm_jit_translators[arm_decode32(insn)];
	}
	return thumb_jit_translators[(kind == Armv8aInsn_T32) ? thumb_decode16((uint16)insn) : thumb_decode32(insn)];
}

void aarch32_jit_read(A64JitEmitter *e, const uint8 *page)
{
	Armv8aInsnKind kind = aarch32_read_insn(page, (uint32)e->pc & ARMV8A_PAGE_MASK, e->state & A64_JIT_STATE_THUMB, &e->insn);

	e->size = (kind == Armv8aInsn_T32) ? 2U : 4U;
	e->next_it = ArmITAdvance(e->it);
}

uint32 aarch32_jit_condition(const A64JitEmitter *e)
{
	if (a32_jit_in_it(e)) {
		return ArmITCondition(e->it);
	}
	return ((e->state & A64_JIT_STATE_THUMB) == 0U) ? (e->insn >> 28U) : ARM_COND_AL;
}

A64JitResult aarch32_jit_translate(A64JitEmitter *e)
{
	return translator_of(e->insn, kind_of(e))(e, e->insn);
}

/* The usual ends of a block; after others the clocks may seem not to be enough for it, which is no error. */
static std_bool is_last_instruction(uint32 insn, Armv8aInsnKind kind)
{
	if (kind == Armv8aInsn_A32) {
		switch (arm_decode32(insn)) {
		case ARM_B_A1:
		case ARM_BL_i_A1:
		case ARM_BX_A1:
		case ARM_BLX_r_A1:
			return (insn >> 28U) == ARM_COND_AL;
		case ARM_BL_i_A2:
			return TRUE;
		default:
			return FALSE;
		}
	}
	switch ((kind == Armv8aInsn_T32) ? thumb_decode16((uint16)insn) : thumb_decode32(insn)) {
	case THUMB_B_T2:
	case THUMB_BX_T1:
	case THUMB_BLX_r_T1:
	case THUMB_B_T4:
	case THUMB_BL_i_T1:
	case THUMB_BL_i_T2:
	case THUMB_TBB_T1:
	case THUMB_TBH_T1:
		return TRUE;
	case THUMB_POP_T1:
		return (insn & 0x100U) != 0U;
	default:
		return FALSE;
	}
}

uint32 aarch32_jit_block_length(const uint8 *page, uint32 state, uint32 pc, uint32 available)
{
	uint64 idle_pc = athrill_idle_spin_halt_idle_pc();
	uint32 offset = pc & ARMV8A_PAGE_MASK;
	uint32 count = 0U;
	uint32 conditional = 0U;	/* instructions of an IT block that follow */
	Armv8aInsnKind kind;
	uint32 insn;

	while ((count < available) && (offset < ARMV8A_PAGE_SIZE)
		&& ((idle_pc == 0U) || (((pc & ~ARMV8A_PAGE_MASK) + offset) != idle_pc))) {
		kind = aarch32_read_insn(page, offset, state & A64_JIT_STATE_THUMB, &insn);
		if ((kind == Armv8aInsn_NONE) || (translator_of(insn, kind) == NULL)) {
			break;
		}
		count++;
		offset += (kind == Armv8aInsn_T32) ? 2U : 4U;
		if ((conditional == 0U) && is_last_instruction(insn, kind)) {
			break;
		}
		if (conditional != 0U) {
			conditional--;
		}
		else if ((kind == Armv8aInsn_T32) && (thumb_decode16((uint16)insn) == THUMB_IT_T1)) {
			conditional = 4U - (uint32)__builtin_ctz((insn & 0xFU) | 0x10U);
		}
	}
	return count;
}

/* ------------------------------------------------------------------ */
/* Operands */

static uint32 pc_value(const A64JitEmitter *e)
{
	return (uint32)e->pc + (((e->state & A64_JIT_STATE_THUMB) != 0U) ? 4U : 8U);
}

/* R[n]; 15 is a constant, for athrill_jit_mov() and as one of the operands of others. */
static AthrillJitOperand source(const A64JitEmitter *e, uint32 n)
{
	uint32 mode = (e->state >> 8U) & 0xFFU;

	if (n == ARM_REG_PC) {
		return IMM(pc_value(e));
	}
	return athrill_jit_core((uint32)(offsetof(TargetCoreType, reg.x) + (8U * armv8a_register_place(mode, n))), 4U);
}

/* R[d] = value, a 4-byte operand */
static void write_register(A64JitEmitter *e, uint32 d, AthrillJitOperand value)
{
	AthrillJitOperand place = source(e, d);

	place.width = 8U;
	athrill_jit_mov(e->b, place, is_immediate(value) ? IMM((uint32)value.value) : value);
}

/* S1 = R[m]<bit> */
static void take_carry(A64JitEmitter *e, uint32 m, uint32 bit)
{
	athrill_jit_alu(e->b, ATHRILL_JIT_SHR, S1(4U), source(e, m), IMM(bit));
	athrill_jit_alu(e->b, ATHRILL_JIT_AND, S1(4U), S1(4U), IMM(1));
}

/* Where the carry of an operand is */
typedef enum {
	Carry_KEPT,	/* APSR.C stays */
	Carry_CLEAR,
	Carry_SET,
	Carry_S1,
} Carry;

/* Shift(R[m], type, amount): the register itself without a shift, else T1. T0 is lost. */
static AthrillJitOperand shifted_register(A64JitEmitter *e, uint32 m, SRType type, uint32 amount)
{
	AthrillJitOperand value = source(e, m);

	if (amount == 0U) {
		return value;
	}
	if (is_immediate(value)) {
		athrill_jit_mov(e->b, T1(4U), value);
		value = T1(4U);
	}
	switch (type) {
	case SRType_LSL:
		athrill_jit_alu(e->b, ATHRILL_JIT_SHL, T1(4U), value, IMM(amount));
		break;
	case SRType_LSR:
		if (amount == 32U) {
			athrill_jit_mov(e->b, T1(4U), IMM(0));
			break;
		}
		athrill_jit_alu(e->b, ATHRILL_JIT_SHR, T1(4U), value, IMM(amount));
		break;
	case SRType_ASR:
		athrill_jit_alu(e->b, ATHRILL_JIT_SAR, T1(4U), value, IMM((amount == 32U) ? 31U : amount));
		break;
	case SRType_ROR:
		athrill_jit_alu(e->b, ATHRILL_JIT_SHL, T0(4U), value, IMM(32U - amount));
		athrill_jit_alu(e->b, ATHRILL_JIT_SHR, T1(4U), value, IMM(amount));
		athrill_jit_alu(e->b, ATHRILL_JIT_OR, T1(4U), T1(4U), T0(4U));
		break;
	default:	/* RRX */
		athrill_jit_alu(e->b, ATHRILL_JIT_AND, T0(4U), FLAGS, IMM(FLAG_C));
		athrill_jit_alu(e->b, ATHRILL_JIT_SHL, T0(4U), T0(4U), IMM(31U - SHIFT_C));
		athrill_jit_alu(e->b, ATHRILL_JIT_SHR, T1(4U), value, IMM(1U));
		athrill_jit_alu(e->b, ATHRILL_JIT_OR, T1(4U), T1(4U), T0(4U));
		break;
	}
	return T1(4U);
}

/* The carry of the same shift */
static Carry shift_carry(A64JitEmitter *e, uint32 m, SRType type, uint32 amount)
{
	if (amount == 0U) {
		return Carry_KEPT;
	}
	take_carry(e, m, (type == SRType_LSL) ? (32U - amount) : (amount - 1U));
	return Carry_S1;
}

/* N and Z of the result in T0, and C; V stays. */
static void write_flags(A64JitEmitter *e, Carry carry)
{
	athrill_jit_alu(e->b, ATHRILL_JIT_AND, FLAGS, FLAGS, IMM((carry == Carry_KEPT) ? (FLAG_C | FLAG_V) : FLAG_V));
	athrill_jit_alu(e->b, ATHRILL_JIT_SHR, S0(4U), T0(4U), IMM(31U));
	athrill_jit_alu(e->b, ATHRILL_JIT_OR, FLAGS, FLAGS, S0(4U));
	athrill_jit_set_if(e->b, ATHRILL_JIT_EQ, S0(4U), T0(4U), IMM(0));
	a64_jit_add_flag(e, SHIFT_Z);
	if (carry == Carry_S1) {
		athrill_jit_mov(e->b, S0(4U), S1(4U));
		a64_jit_add_flag(e, SHIFT_C);
	}
	else if (carry == Carry_SET) {
		athrill_jit_alu(e->b, ATHRILL_JIT_OR, FLAGS, FLAGS, IMM(FLAG_C));
	}
}

/* ------------------------------------------------------------------ */
/* Leaving the block */

/* The run goes on at the address in T0, in the state. */
static void leave_to(A64JitEmitter *e, uint32 state)
{
	uint32 aligned = ((state & A64_JIT_STATE_THUMB) != 0U) ? ~1U : ~3U;

	athrill_jit_alu(e->b, ATHRILL_JIT_AND, T0(8U), T0(8U), IMM(aligned));
	if (state != e->state) {
		athrill_jit_mov(e->b, STATE, IMM(state));
	}
	athrill_jit_count(e->b, e->count);
	athrill_jit_alu(e->b, ATHRILL_JIT_OR, T1(8U), T0(8U), IMM(a64_jit_key(state, 0U)));
	athrill_jit_chain_indirect(e->b, T1(8U));
	athrill_jit_mov(e->b, PC, T0(8U));
	athrill_jit_mov(e->b, athrill_jit_ctx((uint32)offsetof(A64JitContext, look_up), 8U), IMM(1));
	athrill_jit_exit(e->b);
}

/* BXWritePC(T0): bit 0 chooses A32 or T32. */
static A64JitResult branch_and_exchange(A64JitEmitter *e)
{
	AthrillJitLabel *thumb = athrill_jit_label_new(e->b);

	athrill_jit_alu(e->b, ATHRILL_JIT_AND, T1(4U), T0(4U), IMM(1));
	athrill_jit_jump_if(e->b, ATHRILL_JIT_NE, T1(4U), IMM(0), thumb);
	leave_to(e, e->state & ~A64_JIT_STATE_THUMB);
	athrill_jit_label_place(e->b, thumb);
	leave_to(e, e->state | A64_JIT_STATE_THUMB);
	return A64_JIT_END;
}

/* ALUWritePC(T0) */
static A64JitResult branch_to_result(A64JitEmitter *e)
{
	if ((e->state & A64_JIT_STATE_THUMB) != 0U) {
		leave_to(e, e->state);
		return A64_JIT_END;
	}
	return branch_and_exchange(e);
}

void aarch32_jit_leave_in_it(A64JitEmitter *e)
{
	athrill_jit_mov(e->b, STATE, IMM(e->state | A64_JIT_STATE_IT(e->it)));
	athrill_jit_mov(e->b, PC, IMM(e->pc));
	athrill_jit_count(e->b, e->count);
	athrill_jit_exit(e->b);
}

/* ------------------------------------------------------------------ */
/* Data processing */

static A64JitResult data_processing(A64JitEmitter *e, A32JitOp op, uint32 d, uint32 n, std_bool setflags,
	AthrillJitOperand operand2, Carry carry)
{
	AthrillJitOperand operand1 = source(e, n);

	if (is_immediate(operand1) && (op != A32Jit_MOV) && (op != A32Jit_MVN)) {	/* R15 */
		if (setflags) {
			return A64_JIT_CALL;
		}
		athrill_jit_mov(e->b, T0(4U), operand1);
		operand1 = T0(4U);
	}
	switch (op) {
	case A32Jit_ADD:
		athrill_jit_alu(e->b, ATHRILL_JIT_ADD, T0(4U), operand1, operand2);
		break;
	case A32Jit_SUB:
		athrill_jit_alu(e->b, ATHRILL_JIT_SUB, T0(4U), operand1, operand2);
		break;
	case A32Jit_RSB:
		athrill_jit_alu(e->b, ATHRILL_JIT_SUB, T0(4U), operand2, operand1);
		break;
	case A32Jit_AND:
		athrill_jit_alu(e->b, ATHRILL_JIT_AND, T0(4U), operand1, operand2);
		break;
	case A32Jit_ORR:
		athrill_jit_alu(e->b, ATHRILL_JIT_OR, T0(4U), operand1, operand2);
		break;
	case A32Jit_EOR:
		athrill_jit_alu(e->b, ATHRILL_JIT_XOR, T0(4U), operand1, operand2);
		break;
	case A32Jit_BIC:
	case A32Jit_ORN:
		athrill_jit_alu(e->b, ATHRILL_JIT_XOR, T1(4U), operand2, IMM(-1));
		athrill_jit_alu(e->b, (op == A32Jit_BIC) ? ATHRILL_JIT_AND : ATHRILL_JIT_OR, T0(4U), operand1, T1(4U));
		break;
	case A32Jit_MVN:
		athrill_jit_alu(e->b, ATHRILL_JIT_XOR, T0(4U), operand2, IMM(-1));
		break;
	default:
		if (!setflags && (d != ARM_REG_PC)) {
			write_register(e, d, operand2);
			return A64_JIT_DONE;
		}
		athrill_jit_mov(e->b, T0(4U), operand2);
		break;
	}
	if (d == ARM_REG_PC) {
		return setflags ? A64_JIT_CALL : branch_to_result(e);
	}
	if (setflags) {
		if (op == A32Jit_RSB) {
			a64_jit_write_sum_flags(e, 4U, TRUE, operand2, operand1);
		}
		else if ((op == A32Jit_ADD) || (op == A32Jit_SUB)) {
			a64_jit_write_sum_flags(e, 4U, op == A32Jit_SUB, operand1, operand2);
		}
		else {
			write_flags(e, carry);
		}
	}
	if (d != AARCH32_JIT_NO_REG) {
		write_register(e, d, T0(4U));
	}
	return A64_JIT_DONE;
}

/* Whether ARMExpandImm_C() or ThumbExpandImm_C() has a carry of its own; the narrow T32 instructions have none. */
static std_bool immediate_has_carry(const A64JitEmitter *e)
{
	if ((e->state & A64_JIT_STATE_THUMB) == 0U) {
		return (e->insn & 0xF00U) != 0U;
	}
	return (e->size == 4U) && ((e->insn & 0x04004000U) != 0U);
}

A64JitResult a32_jit_dp_imm(A64JitEmitter *e, const arm_dp_imm_input_type *in, A32JitOp op)
{
	Carry carry = Carry_KEPT;

	if (immediate_has_carry(e)) {
		carry = in->carry ? Carry_SET : Carry_CLEAR;
	}
	return data_processing(e, op, in->Rd.regId, in->Rn.regId, in->setflags, IMM((sint32)in->imm32), carry);
}

A64JitResult a32_jit_dp_reg(A64JitEmitter *e, const arm_dp_reg_input_type *in, A32JitOp op)
{
	Carry carry = Carry_KEPT;
	AthrillJitOperand operand2;

	if (in->setflags) {
		if (in->Rm.regId == ARM_REG_PC) {
			return A64_JIT_CALL;
		}
		if (op >= A32Jit_AND) {
			carry = shift_carry(e, in->Rm.regId, in->shift_t, in->shift_n);
		}
	}
	operand2 = shifted_register(e, in->Rm.regId, in->shift_t, in->shift_n);
	if (is_immediate(operand2)) {
		athrill_jit_mov(e->b, T1(4U), operand2);
		operand2 = T1(4U);
	}
	return data_processing(e, op, in->Rd.regId, in->Rn.regId, in->setflags, operand2, carry);
}

/* A shift by more than 31, and with the flags one by 0, too, is a rare case. */
A64JitResult a32_jit_mov_rsr(A64JitEmitter *e, const arm_dp_rsr_input_type *in)
{
	AthrillJitOperand value = source(e, in->Rm.regId);
	const A64JitRareCase *rare;

	if (in->shift_t == SRType_ROR) {
		return A64_JIT_CALL;
	}
	rare = a64_jit_new_rare_case(e);
	athrill_jit_alu(e->b, ATHRILL_JIT_AND, T1(4U), source(e, in->Rs.regId), IMM(0xFFU));
	if (in->setflags) {
		athrill_jit_alu(e->b, ATHRILL_JIT_SUB, S1(4U), T1(4U), IMM(1));
		athrill_jit_jump_if(e->b, ATHRILL_JIT_GTU, S1(4U), IMM(30), rare->label);
		if (in->shift_t == SRType_LSL) {
			athrill_jit_mov(e->b, T0(4U), IMM(32));
			athrill_jit_alu(e->b, ATHRILL_JIT_SUB, S1(4U), T0(4U), T1(4U));
		}
		athrill_jit_alu(e->b, ATHRILL_JIT_SHR, S1(4U), value, S1(4U));
		athrill_jit_alu(e->b, ATHRILL_JIT_AND, S1(4U), S1(4U), IMM(1));
	}
	else {
		athrill_jit_jump_if(e->b, ATHRILL_JIT_GTU, T1(4U), IMM(31), rare->label);
	}
	athrill_jit_alu(e->b, (in->shift_t == SRType_LSL) ? ATHRILL_JIT_SHL
		: ((in->shift_t == SRType_LSR) ? ATHRILL_JIT_SHR : ATHRILL_JIT_SAR), T0(4U), value, T1(4U));
	if (in->setflags) {
		write_flags(e, Carry_S1);
	}
	write_register(e, in->Rd.regId, T0(4U));
	athrill_jit_label_place(e->b, rare->resume);
	return A64_JIT_DONE;
}

A64JitResult a32_jit_movt(A64JitEmitter *e, const arm_dp_imm_input_type *in)
{
	athrill_jit_alu(e->b, ATHRILL_JIT_AND, T0(4U), source(e, in->Rd.regId), IMM(0xFFFFU));
	athrill_jit_alu(e->b, ATHRILL_JIT_OR, T0(4U), T0(4U), IMM((sint32)(in->imm32 << 16U)));
	write_register(e, in->Rd.regId, T0(4U));
	return A64_JIT_DONE;
}

A64JitResult a32_jit_adr(A64JitEmitter *e, const arm_adr_input_type *in)
{
	uint32 base = Align(pc_value(e), 4U);

	if (in->Rd.regId == ARM_REG_PC) {
		return A64_JIT_CALL;
	}
	write_register(e, in->Rd.regId, IMM(in->add ? (base + in->imm32) : (base - in->imm32)));
	return A64_JIT_DONE;
}

/* T0 = T0<bits-1:0>, extended; the field is at the top of T0 before, shifted by 32 - bits. */
static void take_field(A64JitEmitter *e, uint32 bits, std_bool is_signed)
{
	if (bits < 32U) {
		athrill_jit_alu(e->b, is_signed ? ATHRILL_JIT_SAR : ATHRILL_JIT_SHR, T0(4U), T0(4U), IMM(32U - bits));
	}
}

A64JitResult a32_jit_extend(A64JitEmitter *e, const arm_extend_input_type *in, uint32 bits, std_bool is_signed)
{
	uint32 left = 32U - bits;

	if (in->rotation > left) {	/* the field goes around */
		return A64_JIT_CALL;
	}
	athrill_jit_mov(e->b, T0(4U), source(e, in->Rm.regId));
	if (left != in->rotation) {
		athrill_jit_alu(e->b, ATHRILL_JIT_SHL, T0(4U), T0(4U), IMM(left - in->rotation));
	}
	take_field(e, bits, is_signed);
	if (in->Rn.regId != AARCH32_JIT_NO_REG) {
		if (in->Rn.regId == ARM_REG_PC) {
			return A64_JIT_CALL;
		}
		athrill_jit_alu(e->b, ATHRILL_JIT_ADD, T0(4U), T0(4U), source(e, in->Rn.regId));
	}
	write_register(e, in->Rd.regId, T0(4U));
	return A64_JIT_DONE;
}

A64JitResult a32_jit_bfx(A64JitEmitter *e, const arm_bfx_input_type *in, std_bool is_signed)
{
	uint32 bits = in->widthminus1 + 1U;
	uint32 left = 32U - bits - in->lsbit;

	athrill_jit_mov(e->b, T0(4U), source(e, in->Rn.regId));
	if (left != 0U) {
		athrill_jit_alu(e->b, ATHRILL_JIT_SHL, T0(4U), T0(4U), IMM(left));
	}
	take_field(e, bits, is_signed);
	write_register(e, in->Rd.regId, T0(4U));
	return A64_JIT_DONE;
}

/* BFI, and BFC without Rn */
A64JitResult a32_jit_bfi(A64JitEmitter *e, const arm_bfi_input_type *in)
{
	uint32 mask = ZeroExtend(0xFFFFFFFFU, in->msbit - in->lsbit + 1U) << in->lsbit;

	athrill_jit_alu(e->b, ATHRILL_JIT_AND, T0(4U), source(e, in->Rd.regId), IMM((sint32)~mask));
	if (in->Rn.regId != AARCH32_JIT_NO_REG) {
		athrill_jit_mov(e->b, T1(4U), source(e, in->Rn.regId));
		athrill_jit_alu(e->b, ATHRILL_JIT_SHL, T1(4U), T1(4U), IMM(in->lsbit));
		athrill_jit_alu(e->b, ATHRILL_JIT_AND, T1(4U), T1(4U), IMM((sint32)mask));
		athrill_jit_alu(e->b, ATHRILL_JIT_OR, T0(4U), T0(4U), T1(4U));
	}
	write_register(e, in->Rd.regId, T0(4U));
	return A64_JIT_DONE;
}

/* MUL, MLA, MLS: C and V stay. */
A64JitResult a32_jit_mul(A64JitEmitter *e, const arm_mul_input_type *in, std_bool subtract)
{
	athrill_jit_alu(e->b, ATHRILL_JIT_MUL, T0(4U), source(e, in->Rn.regId), source(e, in->Rm.regId));
	if (in->Ra.regId != AARCH32_JIT_NO_REG) {
		athrill_jit_alu(e->b, subtract ? ATHRILL_JIT_SUB : ATHRILL_JIT_ADD, T0(4U), source(e, in->Ra.regId), T0(4U));
	}
	if (in->setflags) {
		write_flags(e, Carry_KEPT);
	}
	write_register(e, in->Rd.regId, T0(4U));
	return A64_JIT_DONE;
}

A64JitResult a32_jit_mul_long(A64JitEmitter *e, const arm_mul_long_input_type *in, std_bool is_signed, std_bool accumulate)
{
	if (in->setflags) {
		return A64_JIT_CALL;
	}
	if (is_signed) {
		athrill_jit_movs(e->b, T0(8U), source(e, in->Rn.regId));
		athrill_jit_movs(e->b, T1(8U), source(e, in->Rm.regId));
	}
	else {
		athrill_jit_mov(e->b, T0(8U), source(e, in->Rn.regId));
		athrill_jit_mov(e->b, T1(8U), source(e, in->Rm.regId));
	}
	athrill_jit_alu(e->b, ATHRILL_JIT_MUL, T0(8U), T0(8U), T1(8U));
	if (accumulate) {
		athrill_jit_mov(e->b, T1(8U), source(e, in->RdHi.regId));
		athrill_jit_alu(e->b, ATHRILL_JIT_SHL, T1(8U), T1(8U), IMM(32));
		athrill_jit_alu(e->b, ATHRILL_JIT_ADD, T0(8U), T0(8U), T1(8U));
		athrill_jit_mov(e->b, T1(8U), source(e, in->RdLo.regId));
		athrill_jit_alu(e->b, ATHRILL_JIT_ADD, T0(8U), T0(8U), T1(8U));
	}
	write_register(e, in->RdLo.regId, T0(4U));
	athrill_jit_alu(e->b, ATHRILL_JIT_SHR, T0(8U), T0(8U), IMM(32));
	write_register(e, in->RdHi.regId, T0(4U));
	return A64_JIT_DONE;
}

/* With 64 bits the smallest number divided by -1 is no exception. The result is 0 for a divisor of 0. */
A64JitResult a32_jit_div(A64JitEmitter *e, const arm_mul_input_type *in, std_bool is_signed)
{
	AthrillJitLabel *end = athrill_jit_label_new(e->b);

	if (is_signed) {
		athrill_jit_movs(e->b, S0(8U), source(e, in->Rn.regId));
		athrill_jit_movs(e->b, S1(8U), source(e, in->Rm.regId));
	}
	else {
		athrill_jit_mov(e->b, S0(8U), source(e, in->Rn.regId));
		athrill_jit_mov(e->b, S1(8U), source(e, in->Rm.regId));
	}
	athrill_jit_mov(e->b, T0(8U), IMM(0));
	athrill_jit_jump_if(e->b, ATHRILL_JIT_EQ, S1(8U), IMM(0), end);
	athrill_jit_alu(e->b, is_signed ? ATHRILL_JIT_DIVS : ATHRILL_JIT_DIVU, T0(8U), S0(8U), S1(8U));
	athrill_jit_label_place(e->b, end);
	write_register(e, in->Rd.regId, T0(4U));
	return A64_JIT_DONE;
}

/* ------------------------------------------------------------------ */
/* Branches */

/* The conditions are known from here on. SCTLR_EL1.ITD may forget the longer blocks: the executor sees to that. */
A64JitResult a32_jit_it(A64JitEmitter *e, uint32 firstcond, uint32 mask)
{
	uint32 sctlr = (uint32)(offsetof(TargetCoreType, reg.system) + (8U * A64_SYSREG_SCTLR_EL1));
	const A64JitRareCase *rare;

	if (a32_jit_in_it(e) || (firstcond == 15U) || ((firstcond == ARM_COND_AL) && (BitCount(mask) != 1U))) {
		return A64_JIT_STOP;
	}
	if ((mask & 7U) != 0U) {
		rare = a64_jit_new_rare_case(e);
		athrill_jit_alu(e->b, ATHRILL_JIT_AND, T1(8U), athrill_jit_core(sctlr, 8U), IMM(0x80U));
		athrill_jit_jump_if(e->b, ATHRILL_JIT_NE, T1(8U), IMM(0), rare->label);
		athrill_jit_label_place(e->b, rare->resume);
	}
	e->next_it = (firstcond << 4U) | mask;
	return A64_JIT_DONE;
}

static uint32 target_of(const A64JitEmitter *e, uint32 offset)
{
	return (pc_value(e) + offset) & (((e->state & A64_JIT_STATE_THUMB) != 0U) ? ~1U : ~3U);
}

static void write_link(A64JitEmitter *e)
{
	uint32 thumb = ((e->state & A64_JIT_STATE_THUMB) != 0U) ? 1U : 0U;

	write_register(e, ARM_REG_LR, IMM(((uint32)e->pc + e->size) | thumb));
}

/* A branch to itself may halt the core: the interpreter's loop sees to that. */
A64JitResult a32_jit_b(A64JitEmitter *e, const arm_b_input_type *in)
{
	uint32 target = target_of(e, in->imm32);

	if (target == (uint32)e->pc) {
		return A64_JIT_STOP;
	}
	if (in->cond < ARM_COND_AL) {
		a64_jit_jump_if_holds(e, in->cond, a64_jit_new_exit(e, TRUE, target));
		return A64_JIT_DONE;
	}
	a64_jit_exit_to(e, e->state, target);
	return A64_JIT_END;
}

A64JitResult a32_jit_bl(A64JitEmitter *e, const arm_b_input_type *in)
{
	write_link(e);
	a64_jit_exit_to(e, e->state, target_of(e, in->imm32));
	return A64_JIT_END;
}

A64JitResult a32_jit_blx_imm(A64JitEmitter *e, const arm_b_input_type *in)
{
	uint32 state = e->state ^ A64_JIT_STATE_THUMB;
	uint32 target = Align(pc_value(e), 4U) + in->imm32;

	write_link(e);
	athrill_jit_mov(e->b, STATE, IMM(state));
	a64_jit_exit_to(e, state, target & (((state & A64_JIT_STATE_THUMB) != 0U) ? ~1U : ~3U));
	return A64_JIT_END;
}

/* The target is read first: it may be in the link register. */
A64JitResult a32_jit_bx(A64JitEmitter *e, const arm_blx_reg_input_type *in, std_bool link)
{
	athrill_jit_mov(e->b, T0(8U), source(e, in->Rm.regId));
	if (link) {
		write_link(e);
	}
	return branch_and_exchange(e);
}

A64JitResult a32_jit_cb(A64JitEmitter *e, const arm_cb_input_type *in)
{
	athrill_jit_jump_if(e->b, in->nonzero ? ATHRILL_JIT_NE : ATHRILL_JIT_EQ, source(e, in->Rn.regId), IMM(0),
		a64_jit_new_exit(e, TRUE, target_of(e, in->imm32)));
	return A64_JIT_DONE;
}

/* ------------------------------------------------------------------ */
/* Loads and stores */

/*
 * A store ends the reservations of all cores for the place (clear_monitors() in
 * aarch32_memory.c): with any that is valid it is a rare case. Beside other
 * threads no store looks at them.
 */
static void check_monitors(A64JitEmitter *e, const A64JitRareCase *rare)
{
	int i;

	for (i = 0; !a64_uses_parallel_executors() && (i < cpu_config_get_core_id_num()); i++) {
		athrill_jit_alu(e->b, ATHRILL_JIT_AND, T1(4U), athrill_jit_abs(&virtual_cpu.cores[i].core.exclusive.valid, 4U), IMM(0xFFU));
		athrill_jit_jump_if(e->b, ATHRILL_JIT_NE, T1(4U), IMM(0), rare->label);
	}
}

/* The address of the access in T0: T1 = what to add to get the host's */
static void find_memory(A64JitEmitter *e, uint32 size, uint32 count, std_bool write, const A64JitRareCase *rare)
{
	athrill_jit_mov(e->b, T0(8U), T0(4U));		/* the sum has 32 bits */
	if (write) {
		check_monitors(e, rare);
	}
	a64_jit_find_host_memory(e, size, count, A64AccessType_NORMAL, write, rare);
}

/* R[t] = Extend(the memory at T0 + T1); R[15] goes to S0 */
static void load_register(A64JitEmitter *e, uint32 t, uint32 size, std_bool is_signed)
{
	AthrillJitOperand place = S0(8U);

	if (t != ARM_REG_PC) {
		place = source(e, t);
		place.width = 8U;
	}
	if (is_signed) {
		athrill_jit_load_host(e->b, T1(8U), T0(8U), T1(8U), (uint8)size, TRUE);
		athrill_jit_mov(e->b, place, T1(4U));
	}
	else {
		athrill_jit_load_host(e->b, place, T0(8U), T1(8U), (uint8)size, FALSE);
	}
}

/* After the access: the pc is loaded into S0. */
static A64JitResult after_load(A64JitEmitter *e, std_bool to_pc, const A64JitRareCase *rare)
{
	if (!to_pc) {
		athrill_jit_label_place(e->b, rare->resume);
		return A64_JIT_DONE;
	}
	athrill_jit_mov(e->b, T0(8U), S0(8U));
	(void)branch_and_exchange(e);
	athrill_jit_label_place(e->b, rare->resume);	/* the executor loaded the address of the next instruction */
	athrill_jit_count(e->b, e->count);
	athrill_jit_exit(e->b);
	return A64_JIT_END;
}

/* One access of size bytes at R[n] and the offset, a constant or T1 */
typedef struct {
	uint32 t;
	uint32 n;
	AthrillJitOperand offset;
	std_bool index;
	std_bool add;
	std_bool wback;
	uint32 size;
	std_bool is_signed;
	std_bool write;
} Access;

static A64JitResult access_memory(A64JitEmitter *e, const Access *access, const A64JitRareCase *rare)
{
	AthrillJitAluOp op = access->add ? ATHRILL_JIT_ADD : ATHRILL_JIT_SUB;
	std_bool post = access->wback && !access->index;

	athrill_jit_mov(e->b, T0(4U), (access->n == ARM_REG_PC) ? IMM(Align(pc_value(e), 4U)) : source(e, access->n));
	if (post) {
		athrill_jit_alu(e->b, op, S1(4U), T0(4U), access->offset);
	}
	else if (!is_immediate(access->offset) || (access->offset.value != 0)) {
		athrill_jit_alu(e->b, op, T0(4U), T0(4U), access->offset);
	}
	find_memory(e, access->size, 1U, access->write, rare);
	if (access->write) {
		athrill_jit_store_host(e->b, source(e, access->t), T0(8U), T1(8U), (uint8)access->size);
	}
	else {
		load_register(e, access->t, access->size, access->is_signed);
	}
	if (access->wback) {
		write_register(e, access->n, post ? S1(4U) : T0(4U));
	}
	return after_load(e, !access->write && (access->t == ARM_REG_PC), rare);
}

static A64JitResult access_imm(A64JitEmitter *e, const arm_ls_imm_input_type *in, uint32 size, std_bool is_signed, std_bool write)
{
	Access access = { in->Rt.regId, in->Rn.regId, IMM(in->imm32), in->index, in->add, in->wback, size, is_signed, write };

	return access_memory(e, &access, a64_jit_new_rare_case(e));
}

static A64JitResult access_reg(A64JitEmitter *e, const arm_ls_reg_input_type *in, uint32 size, std_bool is_signed, std_bool write)
{
	const A64JitRareCase *rare = a64_jit_new_rare_case(e);
	AthrillJitOperand offset = shifted_register(e, in->Rm.regId, in->shift_t, in->shift_n);
	Access access = { in->Rt.regId, in->Rn.regId, offset, in->index, in->add, in->wback, size, is_signed, write };

	return access_memory(e, &access, rare);
}

A64JitResult a32_jit_ldr_imm(A64JitEmitter *e, const arm_ls_imm_input_type *in, uint32 size, std_bool is_signed)
{
	return access_imm(e, in, size, is_signed, FALSE);
}

A64JitResult a32_jit_str_imm(A64JitEmitter *e, const arm_ls_imm_input_type *in, uint32 size)
{
	return access_imm(e, in, size, FALSE, TRUE);
}

A64JitResult a32_jit_ldr_reg(A64JitEmitter *e, const arm_ls_reg_input_type *in, uint32 size, std_bool is_signed)
{
	return access_reg(e, in, size, is_signed, FALSE);
}

A64JitResult a32_jit_str_reg(A64JitEmitter *e, const arm_ls_reg_input_type *in, uint32 size)
{
	return access_reg(e, in, size, FALSE, TRUE);
}

A64JitResult a32_jit_ldr_lit(A64JitEmitter *e, const arm_ls_lit_input_type *in, uint32 size, std_bool is_signed)
{
	Access access = { in->Rt.regId, ARM_REG_PC, IMM(in->imm32), TRUE, in->add, FALSE, size, is_signed, FALSE };

	return access_memory(e, &access, a64_jit_new_rare_case(e));
}

/* T0 = R[n] and the offset, S1 = what R[n] becomes; one access of 8 bytes, others are rare cases. */
static const A64JitRareCase *dual_address(A64JitEmitter *e, const arm_ls_dual_input_type *in, std_bool write)
{
	const A64JitRareCase *rare = a64_jit_new_rare_case(e);
	AthrillJitAluOp op = in->add ? ATHRILL_JIT_ADD : ATHRILL_JIT_SUB;

	athrill_jit_mov(e->b, T0(4U), (in->Rn.regId == ARM_REG_PC) ? IMM(Align(pc_value(e), 4U)) : source(e, in->Rn.regId));
	athrill_jit_alu(e->b, op, S1(4U), T0(4U), IMM(in->imm32));
	if (in->index) {
		athrill_jit_mov(e->b, T0(4U), S1(4U));
	}
	find_memory(e, 8U, 1U, write, rare);
	return rare;
}

static A64JitResult after_dual(A64JitEmitter *e, const arm_ls_dual_input_type *in, const A64JitRareCase *rare)
{
	if (in->wback) {
		write_register(e, in->Rn.regId, S1(4U));
	}
	athrill_jit_label_place(e->b, rare->resume);
	return A64_JIT_DONE;
}

A64JitResult a32_jit_ldrd(A64JitEmitter *e, const arm_ls_dual_input_type *in)
{
	const A64JitRareCase *rare = dual_address(e, in, FALSE);

	athrill_jit_load_host(e->b, T1(8U), T0(8U), T1(8U), 8U, FALSE);
	write_register(e, in->Rt.regId, T1(4U));
	athrill_jit_alu(e->b, ATHRILL_JIT_SHR, T1(8U), T1(8U), IMM(32));
	write_register(e, in->Rt2.regId, T1(4U));
	return after_dual(e, in, rare);
}

A64JitResult a32_jit_strd(A64JitEmitter *e, const arm_ls_dual_input_type *in)
{
	const A64JitRareCase *rare = dual_address(e, in, TRUE);

	athrill_jit_mov(e->b, S0(8U), source(e, in->Rt2.regId));
	athrill_jit_alu(e->b, ATHRILL_JIT_SHL, S0(8U), S0(8U), IMM(32));
	athrill_jit_alu(e->b, ATHRILL_JIT_OR, S0(8U), S0(8U), source(e, in->Rt.regId));
	athrill_jit_store_host(e->b, S0(8U), T0(8U), T1(8U), 8U);
	return after_dual(e, in, rare);
}

/* LDM, STM and the like; all words in one page, or it is a rare case. */
A64JitResult a32_jit_multiple(A64JitEmitter *e, const arm_ls_multiple_input_type *in, std_bool load, std_bool increment, std_bool before)
{
	const A64JitRareCase *rare = a64_jit_new_rare_case(e);
	uint32 n = in->Rn.regId;
	uint32 count = BitCount(in->registers);
	uint32 first = increment ? 0U : (0U - (4U * count));
	uint32 updated = increment ? (4U * count) : first;
	std_bool begun = FALSE;
	uint32 i;

	if (increment == before) {
		first += 4U;
	}
	athrill_jit_alu(e->b, ATHRILL_JIT_ADD, T0(4U), source(e, n), IMM((sint32)first));
	find_memory(e, 4U, count, !load, rare);
	for (i = 0U; i < 16U; i++) {
		if (ARM_BIT(in->registers, i) == 0U) {
			continue;
		}
		if (begun) {
			athrill_jit_alu(e->b, ATHRILL_JIT_ADD, T1(8U), T1(8U), IMM(4));
		}
		begun = TRUE;
		if (load) {
			load_register(e, i, 4U, FALSE);
		}
		else {
			athrill_jit_store_host(e->b, source(e, i), T0(8U), T1(8U), 4U);
		}
	}
	if (in->wback && (!load || (ARM_BIT(in->registers, n) == 0U))) {
		athrill_jit_alu(e->b, ATHRILL_JIT_ADD, T0(4U), T0(4U), IMM((sint32)(updated - first)));
		write_register(e, n, T0(4U));
	}
	return after_load(e, load && (ARM_BIT(in->registers, 15U) != 0U), rare);
}

/* TBB, TBH: the pc plus twice the table's entry */
A64JitResult a32_jit_tb(A64JitEmitter *e, const arm_tb_input_type *in, std_bool is_tbh)
{
	const A64JitRareCase *rare = a64_jit_new_rare_case(e);
	uint32 size = is_tbh ? 2U : 1U;

	athrill_jit_mov(e->b, T1(4U), source(e, in->Rm.regId));
	if (is_tbh) {
		athrill_jit_alu(e->b, ATHRILL_JIT_SHL, T1(4U), T1(4U), IMM(1));
	}
	athrill_jit_mov(e->b, T0(4U), source(e, in->Rn.regId));
	athrill_jit_alu(e->b, ATHRILL_JIT_ADD, T0(4U), T0(4U), T1(4U));
	find_memory(e, size, 1U, FALSE, rare);
	athrill_jit_load_host(e->b, T0(8U), T0(8U), T1(8U), (uint8)size, FALSE);
	athrill_jit_alu(e->b, ATHRILL_JIT_SHL, T0(4U), T0(4U), IMM(1));
	athrill_jit_alu(e->b, ATHRILL_JIT_ADD, T0(4U), T0(4U), IMM((sint32)pc_value(e)));
	leave_to(e, e->state);
	athrill_jit_label_place(e->b, rare->resume);	/* an entry of 0 */
	athrill_jit_count(e->b, e->count);
	athrill_jit_exit(e->b);
	return A64_JIT_END;
}

A64JitResult a32_jit_coprocessor(A64JitEmitter *e, uint32 insn)
{
	return ((e->size == 4U) && ((insn & 0x0F100F10U) == 0x0E100F10U)) ? A64_JIT_CALL : A64_JIT_STOP;
}
