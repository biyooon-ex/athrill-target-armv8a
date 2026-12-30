/* Two machines on a serial bus. Each sends numbers, and checks those of the other: x19 counts the right ones, x20 the
 * wrong ones, x21 what it sent.
 * SPDX-License-Identifier: MIT
 */
	.section .text.start, "ax"
	.globl _start
_start:
	ldr	x9, =0x09000000
	mov	w0, #1			/* 24 MHz: 1 Mbit/s, a character in 10 us */
	str	w0, [x9, #0x24]
	mov	w0, #32
	str	w0, [x9, #0x28]
	mov	w0, #0x70		/* 8 bits, no parity, with the FIFO */
	str	w0, [x9, #0x2c]
	mov	w0, #0x301
	str	w0, [x9, #0x30]
	mov	x19, #0
	mov	x20, #0
	mov	x21, #0
	mrs	x22, cntpct_el0
	mrs	x23, cntfrq_el0
	mov	x24, #(20000 + 7000 * NODE)	/* one is faster than the other, so what is on the line changes */
	udiv	x23, x23, x24

1:	ldr	w0, [x9, #0x18]
	tbnz	w0, #4, 3f		/* nothing received */
	ldr	w0, [x9]
	mov	w2, #(3 + 4 * (1 - NODE))	/* the other's steps */
	add	w1, w19, w20
	mul	w1, w1, w2
	and	w1, w1, #0xff
	cmp	w0, w1
	cinc	x19, x19, eq
	cinc	x20, x20, ne
	b	1b
3:	mrs	x1, cntpct_el0
	cmp	x1, x22
	b.lo	1b
	tbnz	w0, #5, 1b
	add	x22, x22, x23
	mov	w2, #(3 + 4 * NODE)
	mul	w1, w21, w2
	and	w1, w1, #0xff
	str	w1, [x9]
	add	x21, x21, #1
	b	1b
