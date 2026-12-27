/*
 * Work of one kind at a time, to measure the speed of the simulator. The same source is built for A32, T32 and A64
 * (docs/testing.md).
 *
 * speed <kind> <rounds>: one line before and one after the work, for the clock of the host, and the guest's time
 * and a number made from the results. speed run <name> <program> ...: the same around another program.
 * SPDX-License-Identifier: MIT
 */
#include <arm_neon.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define WORDS 4096

static uint32_t words[WORDS];
static uint32_t copy[WORDS];

/* Additions, shifts, logic and multiplications in registers */
static uint32_t integer(int rounds)
{
	uint32_t a = 1, b = 0x9E3779B9U, c = 7;

	for (int i = 0; i < rounds * 40000; i++) {
		a += b ^ (c >> 7);
		b = ((b << 5) | (b >> 27)) + a;
		c = c * 31 + (a & b);
		a ^= c << 3;
		b -= (c | 0x55) >> 2;
	}
	return a ^ b ^ c;
}

/* Decisions that depend on the numbers */
static uint32_t branches(int rounds)
{
	uint32_t steps = 0, state = 0;

	for (uint32_t n = 1; n <= (uint32_t)rounds * 400; n++) {
		uint32_t x = n * 2654435761U;

		for (int i = 0; i < 32; i++, x >>= 1) {
			switch ((state + x) & 7) {
			case 0: state = 5; steps += 3; break;
			case 1: state = (x & 16) ? 2 : 7; break;
			case 2: if (steps & 4) { state++; } else { state = 0; } break;
			case 3: steps ^= x; state = 1; break;
			case 4: state = 6; if (x > 0x10000) { steps++; } break;
			case 5: if ((int32_t)steps < 0) { steps -= 9; } state = 3; break;
			case 6: state = 4; steps += state; break;
			default: state = steps & 3; break;
			}
		}
	}
	return steps + state;
}

/* Loads and stores of words and bytes */
static uint32_t memory(int rounds)
{
	uint8_t *bytes = (uint8_t *)copy;
	uint32_t count[256];
	uint32_t sum = 0;

	for (int r = 0; r < rounds * 3; r++) {
		memset(count, 0, sizeof(count));
		for (int i = 0; i < WORDS; i++) {
			copy[(i * 7) % WORDS] = words[i] + r;
			__asm__ volatile("" ::: "memory");
		}
		for (int i = 0; i < WORDS; i++) {
			count[bytes[i]]++;
			__asm__ volatile("" ::: "memory");
		}
		sum = sum * 3 + count[r & 255] + copy[r % WORDS];
	}
	return sum;
}

/* Calls and returns, with registers on the stack */
static __attribute__((noinline)) uint32_t call(uint32_t n)
{
	__asm__ volatile("");
	return (n < 2) ? n : call(n - 1) + call(n - 2);
}

static uint32_t calls(int rounds)
{
	uint32_t sum = 0;

	for (int i = 0; i < rounds; i++) {
		sum += call(20 + (i & 1));
	}
	return sum;
}

/* Scalar floating point */
static uint32_t scalar(int rounds)
{
	uint32_t inside = 0;

	for (int n = 0; n < rounds * 600; n++) {
		double cr = (n % 97) / 40.0 - 1.9, ci = (n % 53) / 40.0 - 0.6, x = 0, y = 0;

		for (int i = 0; i < 64; i++) {
			double t = x * x - y * y + cr;

			y = 2 * x * y + ci;
			x = t;
			if (x * x + y * y > 4) {
				inside += i;
				break;
			}
		}
	}
	return inside;
}

/* Advanced SIMD: float and integer vectors, from and to memory */
static uint32_t vectors(int rounds)
{
	uint32x4_t sum = vdupq_n_u32(0);
	uint32_t out[4];

	for (int r = 0; r < rounds * 12; r++) {
		float32x4_t scale = vdupq_n_f32(1.0f + (float)r);

		for (int i = 0; i < WORDS; i += 4) {
			uint32x4_t v = vld1q_u32(&words[i]);
			float32x4_t f = vmlaq_f32(scale, vcvtq_f32_u32(vshrq_n_u32(v, 12)), scale);

			v = veorq_u32(vaddq_u32(v, vreinterpretq_u32_f32(f)), vshlq_n_u32(v, 3));
			sum = vaddq_u32(sum, vmaxq_u32(v, sum));
			vst1q_u32(&copy[i], v);
		}
	}
	vst1q_u32(out, sum);
	return out[0] ^ out[1] ^ out[2] ^ out[3];
}

static const struct {
	const char *name;
	uint32_t (*work)(int rounds);
} kinds[] = {
	{ "integer", integer }, { "branches", branches }, { "memory", memory },
	{ "calls", calls }, { "scalar", scalar }, { "vectors", vectors },
};

static uint64_t nanoseconds(void)
{
	struct timespec now;

	clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint64_t)now.tv_sec * 1000000000U + (uint64_t)now.tv_nsec;
}

static int run(char **argv)
{
	uint64_t start;
	int status = 1;
	pid_t child;

	printf("begin %s\n", argv[0]);
	start = nanoseconds();
	child = fork();
	if (child == 0) {
		execv(argv[1], &argv[1]);
		_exit(127);
	}
	(void)waitpid(child, &status, 0);
	start = nanoseconds() - start;
	printf("end %s %llu ns %08x\n", argv[0], (unsigned long long)start, (unsigned)status);
	return status != 0;
}

int main(int argc, char **argv)
{
	int rounds = (argc > 2) ? atoi(argv[2]) : 1;

	setvbuf(stdout, NULL, _IOLBF, 0);
	if ((argc > 3) && (strcmp(argv[1], "run") == 0)) {
		return run(&argv[2]);
	}
	for (uint32_t i = 0; i < WORDS; i++) {
		words[i] = i * 2654435761U;
	}
	memcpy(copy, words, sizeof(copy));
	for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); k++) {
		uint64_t start;
		uint32_t result;

		if ((argc > 1) && (strcmp(argv[1], "all") != 0) && (strcmp(argv[1], kinds[k].name) != 0)) {
			continue;
		}
		(void)kinds[k].work(1);		/* the pages are there, and the JIT has its blocks */
		printf("begin %s\n", kinds[k].name);
		start = nanoseconds();
		result = kinds[k].work(rounds);
		start = nanoseconds() - start;
		printf("end %s %llu ns %08x\n", kinds[k].name, (unsigned long long)start, (unsigned)result);
	}
	return 0;
}
