/* Each record contains a CPSR, input pool, access policy and alias flag,
   followed by the user instruction, SVC and a literal. */
	.section .text.entry, "ax"
	.globl _start
	.set hash, 256
_start:
	mov	x0, #0x80000000
	msr	hcr_el2, x0
	adr	x0, vectors
	msr	vbar_el1, x0
	adr	x0, hyp_vectors
	msr	vbar_el2, x0
	mov	x21, #0x09000000
	adr	x19, cases
	adr	x23, cases_end
	adr	x22, data
	mov	x20, #0
next:
	ldr	w0, [x19, #8]
	cmp	w0, #2
	cset	x0, eq
	lsl	x0, x0, #10
	msr	cptr_el2, x0
	mov	x0, #0x3c5
	msr	spsr_el2, x0
	adr	x0, kernel
	msr	elr_el2, x0
	eret

kernel:
	ldr	w28, [x19, #4]
	ldr	w0, [x19, #8]
	cmp	w0, #1
	mov	x0, #0x300000
	mov	x1, #0x100000
	csel	x0, x1, x0, eq
	msr	cpacr_el1, x0
	isb
	cbz	w28, simple
	mov	x27, #0
#ifdef NEON
	adr	x24, pools
	sub	w0, w28, #1
	ldr	w0, [x24, x0, lsl #2]
	add	x24, x24, x0
#else
	adr	x24, pool1
	cmp	w28, #1
	b.eq	mode
	adr	x24, pool2
	cmp	w28, #2
	b.eq	mode
	adr	x24, pool3
	cmp	w28, #3
	b.eq	mode
	adr	x24, pool4
#endif

mode:
#ifdef NEON
	add	x0, x27, #2
	lsl	x0, x0, #22
#else
	lsl	x0, x27, #22
#endif
	msr	fpcr, x0
	str	xzr, [x22, #hash]
	ldr	x26, [x24]
	add	x29, x24, #8
sample:
#ifdef NEON
	msr	fpsr, xzr
	ldp	q14, q1, [x29]
	ldr	q12, [x29, #32]
	mov	v7.16b, v12.16b
	mov	v3.16b, v12.16b
#else
	ldp	x0, x1, [x29]
	ldr	x2, [x29, #16]
	msr	fpsr, xzr
	ins	v14.d[0], x0		/* D28, D24 and D20 */
	ins	v12.d[0], x1
	ins	v10.d[0], x2
	ins	v6.s[1], w0		/* S25, S17 and S9 */
	ins	v4.s[1], w1
	ins	v2.s[1], w2
#endif
enter:
	ldr	w16, [x19]
	msr	spsr_el1, x16
	add	x16, x19, #16
	msr	elr_el1, x16
	eret

simple:
	ldr	w0, [x19, #8]
	cmp	w0, #2
	b.eq	prepare
	ldr	x0, =0x04400000
	msr	fpcr, x0
	ldr	x0, =0xa8000012
	msr	fpsr, x0
	adr	x0, patterns
	ldp	q0, q1, [x0, #0]
	ldp	q2, q3, [x0, #32]
	ldp	q4, q5, [x0, #64]
	ldp	q6, q7, [x0, #96]
	ldp	q8, q9, [x0, #128]
	ldp	q10, q11, [x0, #160]
	ldp	q12, q13, [x0, #192]
	ldp	q14, q15, [x0, #224]
#ifdef NEON
	ldr	x0, =0x201f100f080700ff
	ins	v12.d[0], x0
#endif
prepare:
	adr	x0, initial
	mov	x1, x22
	mov	x2, #16
1:	ldp	x3, x4, [x0], #16
	stp	x3, x4, [x1], #16
	subs	x2, x2, #1
	b.ne	1b
	ldr	w0, =0x5940009f
	ldr	w2, =0x87654321
	add	x1, x22, #32
	mov	x13, x1
	ldr	w3, [x19, #12]
	cmp	w3, #0
#ifndef NEON
	csel	x1, x22, x1, ne
#endif
	b	enter

sync:
	mrs	x12, esr_el1
	mrs	x11, spsr_el1
	mrs	x10, elr_el1
	mov	x14, #1
	cbz	w28, show
	lsr	w0, w12, #26
	cmp	w0, #0x11
	b.ne	failure
	umov	x0, v14.d[0]
#ifdef NEON
	umov	x1, v14.d[1]
#else
	umov	w1, v6.s[1]
#endif
	mrs	x2, fpsr
#ifdef TRACE
	cmp	w20, #TRACE
	b.ne	1f
	bl	detail
1:
#endif
	ldr	x25, [x22, #hash]	/* QEMU drops the high half of X25 in AArch32 */
	eor	x25, x0, x25, ror #13
	eor	x25, x25, x1, lsl #17
	eor	x25, x25, x2, lsl #31
	mov	x3, #0x9e37
	mul	x25, x25, x3
	str	x25, [x22, #hash]
#ifdef NEON
	add	x29, x29, #48
#else
	add	x29, x29, #24
#endif
	subs	x26, x26, #1
	b.ne	sample
	bl	header
	mov	x17, x25
	bl	hex64
	bl	newline
	add	x27, x27, #1
#ifndef NEON
	cmp	x27, #32
	b.lo	mode
#endif
	hvc	#0

hyp_sync:
	mrs	x12, esr_el2
	lsr	w16, w12, #26
	cmp	w16, #0x16
	b.eq	advance
	mrs	x11, spsr_el2
	mrs	x10, elr_el2
	mov	x14, #2
	msr	cptr_el2, xzr
	isb
show:
	ldr	w16, [x19, #8]
	cmp	w16, #1
	b.ne	1f
	mov	x16, #0x300000
	msr	cpacr_el1, x16
	isb
1:	bl	record
	cmp	w14, #2
	b.eq	advance
	hvc	#0
advance:
	add	x19, x19, #32
	add	x20, x20, #1
	cmp	x19, x23
	b.lo	next
	mov	w0, #'e'
	str	w0, [x21]
	mov	w0, #'n'
	str	w0, [x21]
	mov	w0, #'d'
	str	w0, [x21]
	bl	newline
1:	b	1b

failure:
	bl	record
	mov	w0, #'!'
	str	w0, [x21]
	bl	newline
1:	b	1b

	.macro print reg
	mov	x17, \reg
	bl	hex
	.endm

header:
	mov	x9, x30
	print	x20
	print	x27
	ret	x9

#ifdef TRACE
detail:
	mov	x8, x30
	bl	header
	print	x26
#ifdef NEON
	.irp offset,0,8,16,24,32,40
	ldr	x17, [x29, #\offset]
	bl	hex64
	.endr
	mov	x17, x0
	bl	hex64
	mov	x17, x1
	bl	hex64
#else
	ldp	x4, x5, [x29]
	ldr	x6, [x29, #16]
	.irp n,4,5,6,0
	mov	x17, x\n
	bl	hex64
	.endr
	print	x1
#endif
	print	x2
	bl	newline
	ret	x8
#endif

record:
	mov	x8, x30
	print	x20
	print	x14
	print	x11
	print	x10
	print	x12
	ldr	w16, [x19, #8]
	cbnz	w16, done
	print	x0
	print	x1
	print	x2
#ifndef NEON
	print	x13
	mrs	x17, fpcr
	bl	hex
#endif
	mrs	x17, fpsr
	bl	hex
	adr	x4, vectors_out
#ifdef NEON
	ldr	w5, [x19, #12]
	cmp	w5, #20
	b.ne	1f
	stp	q10, q11, [x4]
	stp	q12, q13, [x4, #32]
	mov	w5, #16
	bl	words
	add	x4, x22, #32
	mov	w5, #8
	bl	words
	b	done
1:	stp	q12, q14, [x4]
	str	q9, [x4, #32]
	mov	w5, #12
	bl	words
#else
	stp	q0, q1, [x4, #0]
	stp	q2, q3, [x4, #32]
	stp	q4, q5, [x4, #64]
	stp	q6, q7, [x4, #96]
	stp	q8, q9, [x4, #128]
	stp	q10, q11, [x4, #160]
	stp	q12, q13, [x4, #192]
	stp	q14, q15, [x4, #224]
	mov	w5, #64
	bl	words
	mov	x4, x22
	ldr	w5, [x19, #12]
	cmp	w5, #0
	mov	w5, #16
	mov	w6, #64
	csel	w5, w6, w5, ne
	bl	words
#endif
done:
	bl	newline
	ret	x8

words:
	mov	x7, x30
1:	ldr	w17, [x4], #4
	bl	hex
	subs	w5, w5, #1
	b.ne	1b
	ret	x7

hex64:
	mov	x7, x30
	mov	x3, x17
	lsr	x17, x17, #32
	bl	hex
	mov	x17, x3
	bl	hex
	ret	x7

hex:
	mov	w18, #32
	str	w18, [x21]
	mov	w18, #8
1:	ubfx	w15, w17, #28, #4
	cmp	w15, #10
	b.lo	2f
	add	w15, w15, #39
2:	add	w15, w15, #48
	str	w15, [x21]
	lsl	w17, w17, #4
	subs	w18, w18, #1
	b.ne	1b
	ret
newline:
	mov	w17, #10
	str	w17, [x21]
	ret
	.ltorg

	.org	0x800
vectors:
	.org	0xe00
	b	sync
	.org	0x1000
hyp_vectors:
	.org	0x1400
	b	hyp_sync
	.org	0x1800
vectors_out:
	.space	256
	.balign 32
data:
	.space	256
	.quad 0
initial:
	.set n, 0
	.rept 64
	.word 0x10203040 + n
	.set n, n + 1
	.endr
patterns:
	.set n, 0
	.rept 64
	.word 0x50607080 + n
	.set n, n + 1
	.endr
#ifdef NEON
#include "neon_pools.inc"
#else
#include "vfp_pools.inc"
#endif
	.balign 16
cases:
#ifdef NEON
#include "neon_cases.inc"
#else
#include "vfp_cases.inc"
#endif
cases_end:
