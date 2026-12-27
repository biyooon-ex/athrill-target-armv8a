/*
 * The translation of A32 and T32 instructions. The functions a32_jit_*() are
 * for both; arm_jit_gen.c and thumb_jit_gen.c (generated) fill them in from
 * the instruction's fields, with the input types of the pseudo-code in
 * athrill-arm-common. There regId is the register's number; regData is not used.
 */
#ifndef ATHRILL_ARMV8A_AARCH32_JIT_H
#define ATHRILL_ARMV8A_AARCH32_JIT_H

#include "a64_jit_parts.h"
#include "thumb_exec.h"
#include "arm_common/arm_pseudo_arith.h"
#include "arm_common/arm_pseudo_bitfield.h"
#include "arm_common/arm_pseudo_branch.h"
#include "arm_common/arm_pseudo_extend.h"
#include "arm_common/arm_pseudo_multiple.h"
#include "arm_common/arm_pseudo_multiply.h"

/* An operand the instruction does not have */
#define AARCH32_JIT_NO_REG 16U

/* NULL: not in a block; the ones only called are a64_jit_call */
extern const A64JitTranslator arm_jit_translators[ARM_ID_NUM];
extern const A64JitTranslator thumb_jit_translators[THUMB_ID_NUM];

/* The instructions from pc on that make a block of up to available ones; a translator may stop before the last. */
uint32 aarch32_jit_block_length(const uint8 *page, uint32 state, uint32 pc, uint32 available);

/* The instruction at e->pc: insn, size and next_it */
void aarch32_jit_read(A64JitEmitter *e, const uint8 *page);

/* Its condition: of the instruction itself, or of the IT block; ARM_COND_AL or more: it always runs */
uint32 aarch32_jit_condition(const A64JitEmitter *e);

/* Its host code; what makes no sense in a program is left to the executor (A64_JIT_CALL). */
A64JitResult aarch32_jit_translate(A64JitEmitter *e);
A64Executor aarch32_jit_executor(const A64JitEmitter *e);

/* The block's end inside an IT block: the interpreter goes on. */
void aarch32_jit_leave_in_it(A64JitEmitter *e);

static inline bool a32_jit_in_it(const A64JitEmitter *e)
{
	return ArmInITBlock(e->it);
}

static inline bool a32_jit_not_last(const A64JitEmitter *e)
{
	return ArmInITBlock(e->it) && !ArmLastInITBlock(e->it);
}

/* What the data-processing instructions do. A compare or test is one without Rd. */
typedef enum {
	A32Jit_ADD,
	A32Jit_SUB,
	A32Jit_RSB,
	A32Jit_AND,
	A32Jit_ORR,
	A32Jit_EOR,
	A32Jit_BIC,
	A32Jit_ORN,
	A32Jit_MOV,
	A32Jit_MVN,
} A32JitOp;

A64JitResult a32_jit_dp_imm(A64JitEmitter *e, const arm_dp_imm_input_type *in, A32JitOp op);
A64JitResult a32_jit_dp_reg(A64JitEmitter *e, const arm_dp_reg_input_type *in, A32JitOp op);
A64JitResult a32_jit_mov_rsr(A64JitEmitter *e, const arm_dp_rsr_input_type *in);
A64JitResult a32_jit_movt(A64JitEmitter *e, const arm_dp_imm_input_type *in);
A64JitResult a32_jit_adr(A64JitEmitter *e, const arm_adr_input_type *in);
A64JitResult a32_jit_extend(A64JitEmitter *e, const arm_extend_input_type *in, uint32 bits, std_bool is_signed);
A64JitResult a32_jit_bfx(A64JitEmitter *e, const arm_bfx_input_type *in, std_bool is_signed);
A64JitResult a32_jit_bfi(A64JitEmitter *e, const arm_bfi_input_type *in);
A64JitResult a32_jit_mul(A64JitEmitter *e, const arm_mul_input_type *in, std_bool subtract);
A64JitResult a32_jit_mul_long(A64JitEmitter *e, const arm_mul_long_input_type *in, std_bool is_signed, std_bool accumulate);
A64JitResult a32_jit_div(A64JitEmitter *e, const arm_mul_input_type *in, std_bool is_signed);
A64JitResult a32_jit_it(A64JitEmitter *e, uint32 firstcond, uint32 mask);
A64JitResult a32_jit_b(A64JitEmitter *e, const arm_b_input_type *in);
A64JitResult a32_jit_bl(A64JitEmitter *e, const arm_b_input_type *in);
A64JitResult a32_jit_blx_imm(A64JitEmitter *e, const arm_b_input_type *in);
A64JitResult a32_jit_bx(A64JitEmitter *e, const arm_blx_reg_input_type *in, std_bool link);
A64JitResult a32_jit_cb(A64JitEmitter *e, const arm_cb_input_type *in);
A64JitResult a32_jit_tb(A64JitEmitter *e, const arm_tb_input_type *in, std_bool is_tbh);
A64JitResult a32_jit_ldr_imm(A64JitEmitter *e, const arm_ls_imm_input_type *in, uint32 size, std_bool is_signed);
A64JitResult a32_jit_ldr_reg(A64JitEmitter *e, const arm_ls_reg_input_type *in, uint32 size, std_bool is_signed);
A64JitResult a32_jit_ldr_lit(A64JitEmitter *e, const arm_ls_lit_input_type *in, uint32 size, std_bool is_signed);
A64JitResult a32_jit_str_imm(A64JitEmitter *e, const arm_ls_imm_input_type *in, uint32 size);
A64JitResult a32_jit_str_reg(A64JitEmitter *e, const arm_ls_reg_input_type *in, uint32 size);
A64JitResult a32_jit_ldrd(A64JitEmitter *e, const arm_ls_dual_input_type *in);
A64JitResult a32_jit_strd(A64JitEmitter *e, const arm_ls_dual_input_type *in);
A64JitResult a32_jit_multiple(A64JitEmitter *e, const arm_ls_multiple_input_type *in, std_bool load, std_bool increment, std_bool before);

/* MRC of CP15 is called; other instructions of coprocessors, and what is undefined, are not in a block. */
A64JitResult a32_jit_coprocessor(A64JitEmitter *e, uint32 insn);

#endif
