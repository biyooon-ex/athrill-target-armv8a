#ifndef ATHRILL_ARMV8A_ATOMIC_H
#define ATHRILL_ARMV8A_ATOMIC_H

#include "target_cpu.h"

static inline uint64 armv8a_atomic_load(const uint8 *host, uint32 size)
{
	switch (size) {
	case 1U:
		return __atomic_load_n(host, __ATOMIC_SEQ_CST);
	case 2U:
		return __atomic_load_n((const uint16 *)(const void *)host, __ATOMIC_SEQ_CST);
	case 4U:
		return __atomic_load_n((const uint32 *)(const void *)host, __ATOMIC_SEQ_CST);
	default:
		return __atomic_load_n((const uint64 *)(const void *)host, __ATOMIC_SEQ_CST);
	}
}

/* Writes when the memory has what is expected; FALSE: it does not. */
static inline std_bool armv8a_compare_and_swap(uint8 *host, uint32 size, uint64 expected, uint64 value)
{
	uint8 expected8 = (uint8)expected;
	uint16 expected16 = (uint16)expected;
	uint32 expected32 = (uint32)expected;

	switch (size) {
	case 1U:
		return __atomic_compare_exchange_n(host, &expected8, (uint8)value, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
	case 2U:
		return __atomic_compare_exchange_n((uint16 *)(void *)host, &expected16, (uint16)value, 0,
			__ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
	case 4U:
		return __atomic_compare_exchange_n((uint32 *)(void *)host, &expected32, (uint32)value, 0,
			__ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
	default:
		return __atomic_compare_exchange_n((uint64 *)(void *)host, &expected, value, 0,
			__ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
	}
}

#endif
