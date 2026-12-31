/*
 * The generated decoder targets Armv8.0-A. The Cortex-A76 also executes
 * the LSE read-modify-write instructions and the RCpc acquire loads.
 */
#include "a64_exec.h"
#include "arm_common/a64_pseudo_ls.h"

/* Invert the sign bit for signed comparisons in the operand's own width. */
static uint64 result(uint32 op, uint64 old, uint64 value, uint32 bits)
{
	uint64 sign = 1ULL << (bits - 1U);

	switch (op) {
	case 0U: return old + value;					/* LDADD */
	case 1U: return old & ~value;					/* LDCLR */
	case 2U: return old ^ value;					/* LDEOR */
	case 3U: return old | value;					/* LDSET */
	case 4U: return ((old ^ sign) > (value ^ sign)) ? old : value;	/* LDSMAX */
	case 5U: return ((old ^ sign) < (value ^ sign)) ? old : value;	/* LDSMIN */
	case 6U: return (old > value) ? old : value;			/* LDUMAX */
	case 7U: return (old < value) ? old : value;			/* LDUMIN */
	default: return value;						/* SWP */
	}
}

/*
 * The interpreter and the JIT both get here for words outside the base ISA.
 * Run the whole operation in order, with other cores stopped. This gives
 * all four acquire/release variants the same, stronger ordering.
 */
Std_ReturnType exec_a76_atomic(TargetCoreType *core, uint32 insn)
{
	uint32 s = (insn >> 16U) & 31U;
	uint32 n = (insn >> 5U) & 31U;
	uint32 t = insn & 31U;
	uint32 bytes = 1U << (insn >> 30U);
	uint32 op = (insn >> 12U) & 15U;
	std_bool cas = (insn & 0x3FA07C00U) == 0x08A07C00U;
	std_bool pair = (insn & 0xBFA07C00U) == 0x08207C00U;
	uint64 address;
	uint8 *host;
	uint64 old;
	uint64 value;
	uint32 bits;
	Std_ReturnType err;

	if (core->processor != ARMV8A_CORTEX_A76) {
		return STD_E_DECODE;
	}
	if ((insn & 0x3FFFFC00U) == 0x38BFC000U) {
		/* LDAPR[BH]: LDAR of the same size and registers also satisfies RCpc. */
		uint32 ldar = (insn & 0xC00003FFU) | 0x08DFFC00U;
		return a64_find_executor(ldar)(core, ldar);
	}
	if (pair) {
		/* CASP: bit 30 selects two W or two X registers. */
		if (((s | t) & 1U) != 0U) {
			return STD_E_DECODE;
		}
		bytes *= 4U;
	}
	else if (!cas && (((insn & 0x3F200C00U) != 0x38200000U) || (op > 8U))) {
		return STD_E_DECODE;
	}

	err = A64LoadStoreBase(core, n, &address);
	if (err != STD_E_OK) {
		return err;
	}
	err = armv8a_atomic_destination(core, address, pair ? 2U * bytes : bytes, &host);
	if (err != STD_E_OK) {
		return err;
	}
	bits = bytes * 8U;
	old = armv8a_host_read(host, bytes);
	value = A64XZR(core, s, bits);
	if (pair) {
		uint64 high = armv8a_host_read(host + bytes, bytes);

		if ((old == value) && (high == A64XZR(core, s + 1U, bits))) {
			armv8a_host_write(host, bytes, A64XZR(core, t, bits));
			armv8a_host_write(host + bytes, bytes, A64XZR(core, t + 1U, bits));
		}
		A64XZRWrite(core, s + 1U, bits, high);
	}
	else if (cas) {
		if (old == value) {
			armv8a_host_write(host, bytes, A64XZR(core, t, bits));
		}
	}
	else {
		armv8a_host_write(host, bytes, result(op, old, value, bits));
	}
	A64XZRWrite(core, (cas || pair) ? s : t, bits, old);
	return STD_E_OK;
}
