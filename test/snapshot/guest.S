/*
 * Four cores that a snapshot finds in the middle of something: more than half of the time between a load-exclusive
 * and its store-exclusive on a counter that all of them change, else in WFI or WFE, in an interrupt of the timer
 * or of another core, or in floating point.
 * It starts at EL2 and goes on for ever. What it counts is in the memory.
 */
#define GICD 0x08000000
#define GICC 0x08010000
#define TIMER 26			/* the hypervisor's */
#define HCR_IMO 0x10

	.section .text.start, "ax"
	.global _start
_start:
	mrs	x28, mpidr_el1
	and	x28, x28, #3
	ldr	x27, =counts		/* 64 bytes for each core */
	add	x27, x27, x28, lsl #6
	ldr	x26, =shared
	ldr	x25, =GICD
	ldr	x24, =GICC
	ldr	x0, =vectors
	msr	vbar_el2, x0
	mov	x0, #HCR_IMO
	msr	hcr_el2, x0
	mov	x0, #0x33ff		/* no trap for floating point */
	msr	cptr_el2, x0
	mov	w0, #1
	str	w0, [x25]
	mov	w0, #(1 << TIMER)
	str	w0, [x25, #0x100]
	mov	w0, #0xf0
	str	w0, [x24, #4]
	mov	w0, #1
	str	w0, [x24]
	mov	x0, #(37)
	add	x0, x0, x28, lsl #4
	msr	cnthp_tval_el2, x0
	mov	x0, #1
	msr	cnthp_ctl_el2, x0
	isb
	msr	daifclr, #2
	fmov	d0, #1.0
	fmov	d1, #1.5
	mov	x20, #0

round:	add	x20, x20, #1
	mov	x21, #9
1:	ldaxr	w0, [x26]		/* the counter of all */
	add	w1, w0, #1
	.rept	24
	eor	w2, w2, w1, ror #7
	.endr
	stlxr	w3, w1, [x26]
	cbnz	w3, 2f
	ldr	w4, [x27]		/* the ones of this core */
	add	w4, w4, #1
	str	w4, [x27]
	subs	x21, x21, #1
	b.ne	1b
	b	3f
2:	ldr	w4, [x27, #4]		/* another one was faster */
	add	w4, w4, #1
	str	w4, [x27, #4]
	b	1b

3:	fmul	d0, d0, d1
	fsqrt	d0, d0
	str	d0, [x27, #24]
	tst	x20, #3
	b.eq	4f
	tst	x20, #1
	b.eq	5f
	wfe
	b	round
4:	wfi				/* the timer comes */
	b	round
5:	sev
	add	w0, w28, #1		/* an interrupt for the next core */
	and	w0, w0, #3
	mov	w1, #(1 << 16)
	lsl	w1, w1, w0
	orr	w1, w1, #3
	str	w1, [x25, #0xf00]
	b	round

	.balign	2048
vectors:
	.rept	5			/* the IRQ from this level */
	.balign	128
	b	irq
	.endr
	.balign	128
	b	irq
	.balign	2048

irq:	/* there is no stack: x10 to x13 are the handler's */
	mrs	x13, spsr_el2
	ldr	w10, [x24, #12]		/* IAR */
	and	w11, w10, #0x3ff
	cmp	w11, #TIMER
	b.ne	1f
	mov	x12, #61
	add	x12, x12, x28, lsl #3
	msr	cnthp_tval_el2, x12
	isb
	ldr	w12, [x27, #8]
	add	w12, w12, #1
	str	w12, [x27, #8]
	b	2f
1:	ldr	w12, [x27, #12]
	add	w12, w12, #1
	str	w12, [x27, #12]
2:
	str	w10, [x24, #16]		/* EOIR */
	msr	spsr_el2, x13
	eret

	.bss
	.balign	4096
shared:	.space	64
counts:	.space	256
