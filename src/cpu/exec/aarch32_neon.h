#ifndef ATHRILL_ARMV8A_AARCH32_NEON_H
#define ATHRILL_ARMV8A_AARCH32_NEON_H

#include "aarch32_fp.h"
#include "arm_common/arm_neon.h"
#include "arm_common/a64_pseudo_simd_ls.h"

static inline A64VectorType neon_read(const TargetCoreType *core, uint32 d, bool q)
{
	return q ? A64V(core, d / 2U) : A64VectorScalar(ArmD(core, d));
}

static inline void neon_write(TargetCoreType *core, uint32 d, bool q, A64VectorType result)
{
	if (q) {
		A64VWrite(core, d / 2U, result);
	}
	else {
		ArmDWrite(core, d, result.part[0]);
	}
}

static inline uint32 neon_status(const TargetCoreType *core)
{
	return (ArmFPSCR(core) & ARM_FPSCR_AHP) | ARM_FPSCR_DN | ARM_FPSCR_FZ;
}

static inline void neon_duplicate(TargetCoreType *core, uint32 d, bool q, uint32 size, uint64 value)
{
	uint64 part = A64Replicate(value, 8U << size);
	A64VectorType result = { { part, part } };

	neon_write(core, d, q, result);
}

static inline void neon_scalar(TargetCoreType *core, uint32 d, uint32 rt, uint32 size, uint32 index,
	bool read, bool unsign)
{
	uint32 bits = 8U << size;
	A64VectorType value = neon_read(core, d, FALSE);

	if (read) {
		ArmRWrite(core, rt, (uint32)A64Extend(A64Elem(&value, index, bits), bits, unsign));
	}
	else {
		A64ElemWrite(&value, index, bits, ArmR(core, rt));
		ArmDWrite(core, d, value.part[0]);
	}
}

static inline void neon_permute(TargetCoreType *core, a64_simd_permute_input_type in)
{
	A64VectorType a = neon_read(core, in.d, in.Q);
	A64VectorType b = neon_read(core, in.m, in.Q);
	A64VectorType first = A64SimdPermute(&in, a, b);

	in.part = 1U;
	neon_write(core, in.d, in.Q, first);
	neon_write(core, in.m, in.Q, A64SimdPermute(&in, a, b));
}

static inline void neon_swap(TargetCoreType *core, uint32 d, uint32 m, bool q)
{
	A64VectorType a = neon_read(core, d, q);
	A64VectorType b = neon_read(core, m, q);

	neon_write(core, d, q, b);
	neon_write(core, m, q, a);
}

static inline void neon_table(TargetCoreType *core, uint32 d, uint32 n, uint32 m, uint32 count, bool extend)
{
	uint64 table[4];
	A64VectorType old = extend ? neon_read(core, d, FALSE) : A64VectorZero();
	uint32 i;

	for (i = 0U; i < count; i++) {
		table[i] = ArmD(core, n + i);
	}
	ArmDWrite(core, d, ArmNeonTable(table, count, neon_read(core, m, FALSE), old).part[0]);
}

typedef struct {
	bool load;
	uint32 d;
	uint32 rn;
	uint32 rm;
	uint32 count;
	uint32 size;
	uint32 step;
	uint32 align;
	uint32 index;
} NeonTransfer;

static inline uint64 neon_order(const TargetCoreType *core, uint64 value, uint32 bytes)
{
	if (bytes == 8U && core->reg.pstate.big_endian) {
		return __builtin_bswap64(value);
	}
	return ArmDataOrder(core, value, bytes);
}

static inline Std_ReturnType neon_element(TargetCoreType *core, bool load, uint32 address, uint32 d,
	uint32 index, uint32 bytes, bool replicate)
{
	A64VectorType value = neon_read(core, d, FALSE);
	uint64 element;
	Std_ReturnType err;

	if (!load) {
		element = A64Elem(&value, index, bytes * 8U);
		return armv8a_user_write(core, address, bytes, neon_order(core, element, bytes));
	}
	if (address > UINT32_MAX - (bytes - 1U)) {
		err = armv8a_user_wrap(core, address, bytes, FALSE, &element);
	}
	else {
		err = armv8a_memory_read(core, address, bytes, A64AccessType_NORMAL, &element);
	}
	if (err != STD_E_OK) {
		return err;
	}
	element = neon_order(core, element, bytes);
	if (replicate) {
		ArmDWrite(core, d, A64Replicate(element, bytes * 8U));
	}
	else {
		A64ElemWrite(&value, index, bytes * 8U, element);
		ArmDWrite(core, d, value.part[0]);
	}
	return STD_E_OK;
}

static inline Std_ReturnType neon_transfer(TargetCoreType *core, const NeonTransfer *in, uint32 repeat,
	uint32 lanes, bool replicate)
{
	uint32 base = ArmR(core, in->rn);
	uint32 address = base;
	uint32 bytes = 1U << in->size;
	uint32 r;
	uint32 e;
	uint32 s;

	if (in->align && (base & (in->align - 1U))) {
		return A64AlignmentFault(core, base, !in->load);
	}
	for (r = 0U; r < repeat; r++) {
		for (e = 0U; e < lanes; e++) {
			for (s = 0U; s < in->count; s++) {
				uint32 d = A64StructureRegister(in->d, r, s, in->step);
				Std_ReturnType err = neon_element(core, in->load, address, d, in->index + e, bytes, replicate);

				if (err != STD_E_OK) {
					return err;
				}
				address += bytes;
				if (replicate && in->count == 1U && in->step == 2U) {
					ArmDWrite(core, d + 1U, ArmD(core, d));
				}
			}
		}
	}
	if (in->rm != 15U) {
		ArmRWrite(core, in->rn, in->rm == 13U ? address : base + ArmR(core, in->rm));
	}
	return STD_E_OK;
}

static inline Std_ReturnType neon_multiple(TargetCoreType *core, NeonTransfer in, uint32 type, uint32 align)
{
	static const struct {
		uint32 repeat;
		uint32 step;
		uint32 max_align;
	} formats[] = {
		[0] = { .repeat = 1, .step = 1, .max_align = 3 },
		[1] = { .repeat = 1, .step = 2, .max_align = 3 },
		[2] = { .repeat = 4, .step = 1, .max_align = 3 },
		[3] = { .repeat = 2, .step = 2, .max_align = 3 },
		[4] = { .repeat = 1, .step = 1, .max_align = 1 },
		[5] = { .repeat = 1, .step = 2, .max_align = 1 },
		[6] = { .repeat = 3, .step = 1, .max_align = 1 },
		[7] = { .repeat = 1, .step = 1, .max_align = 1 },
		[8] = { .repeat = 1, .step = 1, .max_align = 2 },
		[9] = { .repeat = 1, .step = 2, .max_align = 2 },
		[10] = { .repeat = 2, .step = 1, .max_align = 2 },
	};
	uint32 repeat = formats[type].repeat;
	Std_ReturnType err;

	in.step = formats[type].step;
	in.align = align ? 4U << align : 0U;
	if (align > formats[type].max_align || (in.size == 3U && in.count != 1U)
		|| in.d + (in.count - 1U) * in.step + repeat > 32U) {
		return STD_E_DECODE;
	}
	err = ArmExecuteFPCheck(core);
	if (err != STD_E_OK) {
		return err;
	}
	return neon_transfer(core, &in, repeat, 8U >> in.size, FALSE);
}

static inline Std_ReturnType neon_lane(TargetCoreType *core, NeonTransfer in, uint32 index_align)
{
	static const uint32 alignment[3][4][4] = {
		{ {0}, {0, 2}, {0}, {0, 4} },
		{ {0, 2}, {0, 4}, {0}, {0, 8} },
		{ {0, 0, 0, 4}, {0, 8}, {0}, {0, 8, 16} },
	};
	uint32 low = index_align & ((2U << in.size) - 1U);
	uint32 code = low & (in.size == 2U ? 3U : 1U);
	Std_ReturnType err;

	in.index = index_align >> (in.size + 1U);
	in.step = (in.size == 0U) ? 1U : (1U + (low >> in.size));
	in.align = alignment[in.size][in.count - 1U][code];
	if ((code && !in.align) || (in.count == 1U && in.step != 1U)
		|| in.d + (in.count - 1U) * in.step >= 32U) {
		return STD_E_DECODE;
	}
	err = ArmExecuteFPCheck(core);
	if (err != STD_E_OK) {
		return err;
	}
	return neon_transfer(core, &in, 1U, 1U, FALSE);
}

static inline Std_ReturnType neon_all(TargetCoreType *core, NeonTransfer in, uint32 t, uint32 a)
{
	Std_ReturnType err;

	in.step = t + 1U;
	if (in.size == 3U) {
		if (in.count != 4U || !a) {
			return STD_E_DECODE;
		}
		in.size = 2U;
		in.align = 16U;
	}
	else if (a) {
		if (in.count == 1U && in.size == 0U) {
			return STD_E_DECODE;
		}
		in.align = in.count << in.size;
		if (in.align > 8U) {
			in.align = 8U;
		}
	}
	if (in.d + (in.count == 1U ? t : (in.count - 1U) * in.step) >= 32U) {
		return STD_E_DECODE;
	}
	err = ArmExecuteFPCheck(core);
	if (err != STD_E_OK) {
		return err;
	}
	return neon_transfer(core, &in, 1U, 1U, TRUE);
}

#endif
