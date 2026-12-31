/* LDAPR in the middle of a block, at EL2 with the MMU off. */
#include "../cpu_fixture.h"
#include "std_cpu_ops.h"
#include "a64_jit.h"
#include "armv8a_memory.h"
#include "armv8a_system.h"
#include <stdio.h>
#include <string.h>

#define CODE 0x1000U
#define VECTORS 0x2000U
#define DATA 0x4000U
#define VALUE 0xFEDCBA98876543A5ULL
#define CLOCK 0x89ABCDE0U
#define SCTLR_A 2U

static uint8 initial_memory[RAM_SIZE];
static CpuRegisterType reset;
static uint32 failures;

static uint32 ldapr(uint32 size, uint32 n, uint32 t)
{
	return 0x38BFC000U | (size << 30U) | (n << 5U) | t;
}

/* Only a translated block can return a count here. A fault or a device
 * access ends it at LDAPR, before the second ADD. */
static uint64 run_block(TargetCoreType *core)
{
	std_bool start = TRUE;
	Std_ReturnType err = STD_E_OK;
	uint64 count;

	if (armv8a_fetch_page(core) != STD_E_OK) {
		return 0U;
	}
	count = a64_jit_run(core, 3U, &test_clock, &start, &err);
	return (err == STD_E_OK) ? count : 0U;
}

static uint64 interpret(uint32 count)
{
	uint32 i;

	for (i = 0U; i < count; i++) {
		test_clock++;
		if (cpu_supply_clock(0U) != STD_E_OK) {
			return 0U;
		}
	}
	return count;
}

static void check(Armv8aProcessor processor, uint32 word, uint32 address, uint32 align)
{
	TargetCoreType *core = &virtual_cpu.cores[0].core;
	CpuRegisterType initial;
	CpuRegisterType expected;
	uint32 size = word >> 30U;
	uint32 n = (word >> 5U) & 31U;
	uint32 t = word & 31U;
	std_bool undefined = processor != ARMV8A_CORTEX_A76;
	std_bool fault = (address & ((1U << size) - 1U)) != 0U;
	std_bool device = address == DEVICE;
	uint32 count = (undefined || fault || device) ? 2U : 3U;
	uint32 code[] = {
		0x91000400U,	/* ADD X0, X0, #1 */
		word,
		0x91000421U,	/* ADD X1, X1, #1 */
		0xD4200000U,	/* BRK: end of the block */
	};
	uint32 i;

	memcpy(&core->reg, &reset, sizeof(reset));
	armv8a_system_set_processor(core, processor);
	core->reg.pc = CODE;
	core->reg.system[A64_SYSREG_VBAR_EL2] = VECTORS;
	core->reg.system[A64_SYSREG_SCTLR_EL2] &= ~SCTLR_A;
	core->reg.system[A64_SYSREG_SCTLR_EL2] |= align;
	core->reg.pstate.daif = 5U;
	core->reg.flags.n = 1U;
	core->reg.flags.c = 1U;
	core->reg.sp = address;
	core->reg.sp_el2 = address;
	for (i = 0U; i < 31U; i++) {
		core->reg.x[i] = 0xFFFFFFFF00000000ULL | i;
	}
	if (n != 31U) {
		core->reg.x[n] = address;
	}
	core->reg.x[0]--;
	memcpy(&initial, &core->reg, sizeof(initial));
	memcpy(&expected, &initial, sizeof(expected));
	expected.x[0]++;
	if (undefined || fault) {
		expected.pc = VECTORS + 0x200U;
		expected.pstate.daif = 0xFU;
		expected.system[A64_SYSREG_ELR_EL2] = CODE + 4U;
		expected.system[A64_SYSREG_SPSR_EL2] = 0xA0000149U;	/* N, C, DAIF, EL2h */
		expected.system[A64_SYSREG_ESR_EL2] = 0x02000000U;	/* EC 0, IL 1 */
		if (fault) {
			expected.system[A64_SYSREG_ESR_EL2] = 0x96000021U;	/* same EL, alignment, read */
			expected.system[A64_SYSREG_FAR_EL2] = address;
		}
	}
	else {
		uint64 value = device ? CLOCK + 2U : VALUE;

		/* The device returns the clock for each of the two word reads. */
		if (device && (size == 3U)) {
			value |= value << 32U;
		}
		if (t != 31U) {
			expected.x[t] = value & (~0ULL >> (64U - (8U << size)));
		}
		if (!device) {
			expected.x[1]++;
		}
		expected.pc += count * 4U;
	}

	memcpy(&initial_memory[CODE], code, sizeof(code));
	a64_jit_memory_written(CODE, sizeof(code));
	for (i = 0U; i < 2U; i++) {
		uint64 ran;

		memcpy(memory, initial_memory, RAM_SIZE);
		memcpy(&core->reg, &initial, sizeof(initial));
		core->vector = 0U;
		core->device_accessed = FALSE;
		device_clock = 0U;
		device_writes = 0U;
		test_clock = CLOCK;
		ran = (i == 0U) ? interpret(count) : run_block(core);
		if ((ran != count) || (test_clock != CLOCK + count) || (device_clock != (device ? CLOCK + 2U : 0U))
			|| (core->device_accessed != device) || (device_writes != 0U)
			|| (core->vector != ((undefined || fault) ? expected.pc : 0U))
			|| memcmp(&core->reg, &expected, sizeof(expected)) || memcmp(memory, initial_memory, RAM_SIZE)) {
			fprintf(stderr, "processor %u, %s, %08x at %x, SCTLR.A=%u: ran %u, pc=%llx, ESR=%llx\n",
				(uint32)processor, i ? "JIT" : "interpreter", word, address, align / SCTLR_A, (uint32)ran,
				(unsigned long long)core->reg.pc, (unsigned long long)core->reg.system[A64_SYSREG_ESR_EL2]);
			failures++;
		}
	}
}

static void check_undefined(uint32 word)
{
	check(ARMV8A_CORTEX_A53, word, DATA, 0U);
	check(ARMV8A_CORTEX_A72, word, DATA, 0U);
}

/* Sample distinct combinations of size, Rn and Rt with a fixed seed. */
static void random_words(void)
{
	std_bool seen[4096] = { FALSE };
	uint32 state = 1U;
	uint32 count = 0U;

	while (count < 2000U) {
		uint32 bits;

		state ^= state << 13U;
		state ^= state >> 17U;
		state ^= state << 5U;
		bits = state & 0xFFFU;
		if (!seen[bits]) {
			seen[bits] = TRUE;
			check_undefined(ldapr(bits >> 10U, (bits >> 5U) & 31U, bits & 31U));
			count++;
		}
	}
}

int main(void)
{
	uint64 value = VALUE;
	uint32 size;

	cpu_init();
	memcpy(&reset, &virtual_cpu.cores[0].core.reg, sizeof(reset));
	memcpy(&initial_memory[DATA], &value, sizeof(value));
	for (size = 0U; size < 4U; size++) {
		uint32 word = ldapr(size, 2U, 3U);

		check_undefined(word);
		check(ARMV8A_CORTEX_A76, word, DATA, 0U);
		check(ARMV8A_CORTEX_A76, ldapr(size, 31U, 3U), DATA, 0U);
		check(ARMV8A_CORTEX_A76, ldapr(size, 2U, 31U), DATA, 0U);
		check(ARMV8A_CORTEX_A76, word, DEVICE, 0U);
		check(ARMV8A_CORTEX_A76, ldapr(size, 2U, 31U), DEVICE, 0U);
		if (size != 0U) {
			check(ARMV8A_CORTEX_A76, word, DATA + 1U, 0U);
			check(ARMV8A_CORTEX_A76, word, DATA + 1U, SCTLR_A);
		}
	}
	random_words();
	armv8a_cpu_destroy();
	return failures ? 1 : 0;
}
