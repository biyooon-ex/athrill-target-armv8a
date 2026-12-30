/* Two machines on an Ethernet bus, each with a virtio network card (VIRTIO 1.2, sections 2.7, 4.2 and 5.1). Each sends
 * numbered frames of different sizes, and checks those of the other. The counts are in x19 to x21, as in uart.S.
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>

register uint64_t right __asm__("x19");
register uint64_t wrong __asm__("x20");
register uint64_t sent __asm__("x21");

#define CARD 0x0A000000UL
#define REG(offset) (*(volatile uint32_t *)(CARD + (offset)))
enum { SLOTS = 4, HEAD = 12, LONGEST = 1530 };

typedef struct { uint64_t address; uint32_t size; uint16_t flags, next; } Descriptor;
static struct Queue {
	_Alignas(16) Descriptor descriptors[SLOTS];
	_Alignas(16) volatile uint16_t driver[2 + SLOTS + 1];
	_Alignas(16) struct { volatile uint16_t flags, index; struct { volatile uint32_t id, size; } ring[SLOTS]; } device;
	_Alignas(16) volatile uint8_t buffer[SLOTS][1536];
} queues[2];		/* 0 receives, 1 sends */

static uint64_t now(void)
{
	uint64_t value;
	__asm__ volatile("mrs %0, cntpct_el0" : "=r"(value));
	return value;
}

static uint32_t size_of(uint64_t number, uint32_t node) { return 60U + (uint32_t)(number * (37U + 14U * node) % 500U); }
static uint8_t byte_of(uint64_t number, uint32_t i, uint32_t node) { return (uint8_t)(number * 7U + i * (3U + 2U * node)); }

static void start_card(void)
{
	REG(0x70) = 0;
	REG(0x70) = 3;
	REG(0x24) = 1;
	REG(0x20) = 1;			/* VERSION_1 */
	REG(0x70) = 11;
	for (uint32_t n = 0; n < 2U; n++) {
		struct Queue *q = &queues[n];
		for (uint32_t i = 0; i < SLOTS; i++) {
			q->descriptors[i] = (Descriptor){(uint64_t)q->buffer[i], LONGEST, n == 0U ? 2U : 0U, 0U};
			q->driver[2U + i] = (uint16_t)i;
		}
		q->driver[1] = n == 0U ? SLOTS : 0U;
		REG(0x30) = n;
		REG(0x38) = SLOTS;
		REG(0x80) = (uint32_t)(uint64_t)q->descriptors;
		REG(0x90) = (uint32_t)(uint64_t)q->driver;
		REG(0xA0) = (uint32_t)(uint64_t)&q->device;
		REG(0x44) = 1;
	}
	REG(0x70) = 15;
}

static void receive(uint16_t *seen)
{
	struct Queue *q = &queues[0];
	while (*seen != q->device.index) {
		uint32_t slot = q->device.ring[*seen % SLOTS].id, size = q->device.ring[*seen % SLOTS].size;
		uint64_t number = right + wrong;
		uint32_t good = size == HEAD + size_of(number, 1U - NODE);
		for (uint32_t i = 14; i < size - HEAD; i += 5U) {
			good &= q->buffer[slot][HEAD + i] == byte_of(number, i, 1U - NODE);
		}
		right += good;
		wrong += !good;
		q->driver[2U + q->driver[1] % SLOTS] = (uint16_t)slot;
		q->driver[1]++;
		(*seen)++;
	}
}

static void send(void)
{
	struct Queue *q = &queues[1];
	uint32_t slot = (uint32_t)(sent % SLOTS), size = size_of(sent, NODE);
	for (uint32_t i = 0; i < 6U; i++) {
		q->buffer[slot][HEAD + i] = 0xFF;	/* to all */
		q->buffer[slot][HEAD + 6U + i] = i == 0U ? 2U : i == 5U ? NODE + 1U : 0U;
	}
	for (uint32_t i = 14; i < size; i++) {
		q->buffer[slot][HEAD + i] = byte_of(sent, i, NODE);
	}
	q->descriptors[slot].size = HEAD + size;
	q->driver[1]++;
	sent++;
	REG(0x50) = 1;
}

void run(void)
{
	uint64_t rate, next = now();
	uint16_t seen = 0;
	__asm__ volatile("mrs %0, cntfrq_el0" : "=r"(rate));
	right = wrong = sent = 0;
	start_card();
	next += rate / 5000U;		/* both cards have started */
	for (;;) {
		receive(&seen);
		if (now() >= next) {
			next += rate / (14000U + 5000U * NODE);
			send();
		}
	}
}

__asm__(".section .text.start, \"ax\"\n.globl _start\n_start:\n\tldr x0, =0x40210000\n\tmov sp, x0\n\tb run\n");
