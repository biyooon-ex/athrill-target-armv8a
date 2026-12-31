/*
 * Each result half depends only on the same half of the sources. Read it
 * into temporaries before storing it, even when Vd is Vn or Vm. For Q = 0
 * (including the scalar D forms) clear the upper half after the low one.
 */
#include "a64_jit_parts.h"

static AthrillJitOperand half(uint32 reg, uint32 part)
{
	return athrill_jit_core((uint32)offsetof(TargetCoreType, reg.v[reg].part[part]), 8U);
}

static AthrillJitOperand system_register(uint32 id)
{
	return athrill_jit_core((uint32)offsetof(TargetCoreType, reg.system[id]), 8U);
}

/* The block fixes EL. Check the live controls before touching Vd, leaving
 * the exception, including HCR_EL2.TGE routing, to a64_check_fp_enabled(). */
static const A64JitRareCase *check_access(A64JitEmitter *e)
{
	const A64JitRareCase *rare = a64_jit_new_rare_case(e);

	if (e->el < 2U) {
		uint64 required = (e->el == 0U) ? 3ULL << 20U : 1ULL << 20U;

		athrill_jit_alu(e->b, ATHRILL_JIT_AND, T0(8U), system_register(A64_SYSREG_CPACR_EL1), IMM(required));
		athrill_jit_jump_if(e->b, ATHRILL_JIT_NE, T0(8U), IMM(required), rare->label);
	}
	athrill_jit_alu(e->b, ATHRILL_JIT_AND, T0(8U), system_register(A64_SYSREG_CPTR_EL2), IMM(A64_CPTR_TFP));
	athrill_jit_jump_if(e->b, ATHRILL_JIT_NE, T0(8U), IMM(0), rare->label);
	return rare;
}

static A64JitResult finish(A64JitEmitter *e, const A64JitRareCase *rare, uint32 d, uint32 Q)
{
	if (Q == 0U) {
		athrill_jit_mov(e->b, half(d, 1U), IMM(0));
	}
	athrill_jit_label_place(e->b, rare->resume);
	return A64_JIT_DONE;
}

static void logical(AthrillJitBuilder *b, A64VectorLogic op, AthrillJitOperand d, AthrillJitOperand n, AthrillJitOperand m)
{
	if ((op == A64VectorLogic_BIC) || (op == A64VectorLogic_ORN) || (op == A64VectorLogic_BIF)) {
		athrill_jit_alu(b, ATHRILL_JIT_XOR, T1(8U), m, IMM(~0ULL));
		m = T1(8U);
	}
	switch (op) {
	case A64VectorLogic_AND:
	case A64VectorLogic_BIC:
		athrill_jit_alu(b, ATHRILL_JIT_AND, d, n, m);
		break;
	case A64VectorLogic_ORR:
	case A64VectorLogic_ORN:
		athrill_jit_alu(b, ATHRILL_JIT_OR, d, n, m);
		break;
	case A64VectorLogic_EOR:
		athrill_jit_alu(b, ATHRILL_JIT_XOR, d, n, m);
		break;
	default: {
		/* Select n where mask is set, otherwise base. */
		AthrillJitOperand base = (op == A64VectorLogic_BSL) ? m : d;
		AthrillJitOperand mask = (op == A64VectorLogic_BSL) ? d : m;

		athrill_jit_alu(b, ATHRILL_JIT_XOR, T0(8U), base, n);
		athrill_jit_alu(b, ATHRILL_JIT_AND, T0(8U), T0(8U), mask);
		athrill_jit_alu(b, ATHRILL_JIT_XOR, d, base, T0(8U));
		break;
	}
	}
}

A64JitResult a64_jit_simd_logical(A64JitEmitter *e, const a64_simd_logical_input_type *in)
{
	const A64JitRareCase *rare = check_access(e);
	uint32 i;

	for (i = 0U; i <= in->Q; i++) {
		logical(e->b, in->op, half(in->d, i), half(in->n, i), half(in->m, i));
	}
	return finish(e, rare, in->d, in->Q);
}

/* Repeat a lane mask across a half. */
static uint64 repeat(uint64 mask, uint32 bits)
{
	return mask * (~0ULL / A64Ones(bits));
}

/*
 * Reserve the high bit of each lane for the carry or borrow. Adding the
 * low bits cannot carry out of the lane. For subtraction, set the high
 * bit of the minuend so a borrow stops there, then invert that bit to
 * get the borrow. In both cases XOR in the two original high bits.
 */
static void arithmetic(AthrillJitBuilder *b, AthrillJitOperand d, AthrillJitOperand n, AthrillJitOperand m,
	uint32 bits, std_bool sub)
{
	uint64 high = repeat(1ULL << (bits - 1U), bits);

	if (bits == 64U) {
		athrill_jit_alu(b, sub ? ATHRILL_JIT_SUB : ATHRILL_JIT_ADD, d, n, m);
		return;
	}
	athrill_jit_alu(b, sub ? ATHRILL_JIT_OR : ATHRILL_JIT_AND, T0(8U), n, IMM(sub ? high : ~high));
	athrill_jit_alu(b, ATHRILL_JIT_AND, T1(8U), m, IMM(~high));
	athrill_jit_alu(b, sub ? ATHRILL_JIT_SUB : ATHRILL_JIT_ADD, T0(8U), T0(8U), T1(8U));
	if (sub) {
		athrill_jit_alu(b, ATHRILL_JIT_XOR, T0(8U), T0(8U), IMM(high));
	}
	athrill_jit_alu(b, ATHRILL_JIT_XOR, T1(8U), n, m);
	athrill_jit_alu(b, ATHRILL_JIT_AND, T1(8U), T1(8U), IMM(high));
	athrill_jit_alu(b, ATHRILL_JIT_XOR, d, T0(8U), T1(8U));
}

A64JitResult a64_jit_simd_integer(A64JitEmitter *e, const a64_simd_integer_input_type *in)
{
	const A64JitRareCase *rare;
	uint32 i;

	if (((in->op != A64IntegerOp_ADD) && (in->op != A64IntegerOp_SUB)) || in->pairwise || in->by_element
		|| ((in->sizes & (1U << in->size)) == 0U) || A64IsReservedArrangement(in->scalar, in->Q, in->size)) {
		return A64_JIT_CALL;
	}
	rare = check_access(e);
	for (i = 0U; i <= in->Q; i++) {
		arithmetic(e->b, half(in->d, i), half(in->n, i), half(in->m, i), 8U << in->size, in->op == A64IntegerOp_SUB);
	}
	return finish(e, rare, in->d, in->Q);
}

/* The shifted operand in T0 has no lane high bits, so only the original
 * destination contributes high bits to the sum. */
static void accumulate(AthrillJitBuilder *b, AthrillJitOperand d, uint32 bits)
{
	uint64 high = repeat(1ULL << (bits - 1U), bits);

	if (bits == 64U) {
		athrill_jit_alu(b, ATHRILL_JIT_ADD, d, d, T0(8U));
		return;
	}
	athrill_jit_alu(b, ATHRILL_JIT_AND, T1(8U), d, IMM(~high));
	athrill_jit_alu(b, ATHRILL_JIT_ADD, T0(8U), T0(8U), T1(8U));
	athrill_jit_alu(b, ATHRILL_JIT_AND, T1(8U), d, IMM(high));
	athrill_jit_alu(b, ATHRILL_JIT_XOR, d, T0(8U), T1(8U));
}

A64JitResult a64_jit_simd_shift(A64JitEmitter *e, const a64_simd_shift_input_type *in)
{
	uint32 size = A64ShiftSize(in->immh);
	uint32 bits = 8U << size;
	uint32 immediate = (in->immh << 3U) | in->immb;
	std_bool left = (in->op == A64ShiftOp_SHL) || (in->op == A64ShiftOp_SLI);
	std_bool insert = (in->op == A64ShiftOp_SLI) || (in->op == A64ShiftOp_SRI);
	uint32 amount = left ? immediate - bits : (2U * bits) - immediate;
	const A64JitRareCase *rare;
	uint64 mask;
	uint32 i;

	if ((!left && !insert && ((in->op != A64ShiftOp_SHR) || !in->is_unsigned || in->rounding))
		|| ((in->sizes & (1U << size)) == 0U) || A64IsReservedArrangement(in->scalar, in->Q, size)) {
		return A64_JIT_CALL;
	}
	rare = check_access(e);
	/* Keep only the bits that stayed in their lane. A full-width right
	 * shift contributes zero, including when the host would mask 64 to 0. */
	mask = repeat(A64Ones(bits - amount), bits);
	if (left) {
		mask <<= amount;
	}
	for (i = 0U; i <= in->Q; i++) {
		AthrillJitOperand d = half(in->d, i);
		AthrillJitOperand n = half(in->n, i);

		if (mask == 0U) {
			if (!insert && !in->accumulate) {
				athrill_jit_mov(e->b, d, IMM(0));
			}
			continue;
		}
		if (amount == 0U) {
			athrill_jit_mov(e->b, d, n);
			continue;
		}
		athrill_jit_alu(e->b, left ? ATHRILL_JIT_SHL : ATHRILL_JIT_SHR, T0(8U), n, IMM(amount));
		if (bits != 64U) {
			athrill_jit_alu(e->b, ATHRILL_JIT_AND, T0(8U), T0(8U), IMM(mask));
		}
		if (insert) {
			athrill_jit_alu(e->b, ATHRILL_JIT_AND, T1(8U), d, IMM(~mask));
			athrill_jit_alu(e->b, ATHRILL_JIT_OR, d, T0(8U), T1(8U));
		}
		else if (in->accumulate) {
			accumulate(e->b, d, bits);
		}
		else {
			athrill_jit_mov(e->b, d, T0(8U));
		}
	}
	return finish(e, rare, in->d, in->Q);
}
