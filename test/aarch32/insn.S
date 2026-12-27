/* Each case holds the initial CPSR, r0-r3 and 20 bytes of user code. */
	.section .text.entry, "ax"
	.globl _start
_start:
	mov	x0, #0x80000000
	msr	hcr_el2, x0
	mrs	x0, sctlr_el1
	bic	x0, x0, #0x10000		/* Trap WFI at EL1. */
	msr	sctlr_el1, x0
	adr	x0, vectors
	msr	vbar_el1, x0
	mov	x0, #0x3c5
	msr	spsr_el2, x0
	adr	x0, kernel
	msr	elr_el2, x0
	eret

kernel:
	adr	x19, cases
	mov	x20, #0
	mov	x21, #0x09000000
	adr	x23, data
	adr	x24, cases_end
next:
	add	x4, x23, #64
	mov	w5, #0x81
	mov	w6, #0x82
	mov	w7, #0x83
	mov	w8, #0x84
	mov	w9, #0x85
	mov	w10, #0x86
	mov	w11, #0x87
	mov	w12, #0x88
	add	x13, x23, #128
	add	x14, x19, #15
	add	x25, x19, #20
	ldr	w16, [x25]
	ldp	w0, w1, [x25, #4]
	ldp	w2, w3, [x25, #12]
	sub	w17, w3, #15
	cmp	w17, #1
	b.hi	1f
	add	x3, x19, x3
1:	mov	w17, #32
	mov	x18, x23
2:	str	w17, [x18], #4
	subs	w17, w17, #1
	b.ne	2b
	mov	w17, #2
	str	w17, [x23, #64]
	msr	spsr_el1, x16
	msr	elr_el1, x19
	eret

	.macro print reg
	mov	x17, \reg
	bl	hex
	.endm

handler:
	print	x20
	mrs	x17, spsr_el1
	bl	hex
	mrs	x17, elr_el1
	bl	hex
	mrs	x17, esr_el1
	lsr	x17, x17, #26
	bl	hex
	.irp	reg,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14
	print	x\reg
	.endr
	ldr	w17, [x23, #56]
	bl	hex
	ldr	w17, [x23, #60]
	bl	hex
	ldr	w17, [x23, #64]
	bl	hex
	ldr	w17, [x23, #68]
	bl	hex
	ldr	w17, [x23, #72]
	bl	hex
	ldr	w17, [x23, #76]
	bl	hex
	ldr	w17, [x23, #120]
	bl	hex
	ldr	w17, [x23, #124]
	bl	hex
	mov	w22, #10
	str	w22, [x21]
	add	x20, x20, #1
	add	x19, x19, #40
	cmp	x19, x24
	b.lo	next
	mov	w22, #'e'
	str	w22, [x21]
	mov	w22, #'n'
	str	w22, [x21]
	mov	w22, #'d'
	str	w22, [x21]
	mov	w22, #10
	str	w22, [x21]
1:	b	1b

hex:
	mov	w22, #32
	str	w22, [x21]
	mov	w18, #8
1:	ubfx	w22, w17, #28, #4
	cmp	w22, #10
	b.lo	2f
	add	w22, w22, #39
2:	add	w22, w22, #48
	str	w22, [x21]
	lsl	w17, w17, #4
	subs	w18, w18, #1
	b.ne	1b
	ret

	.org	0x800
vectors:
	.org	0xe00
	b	handler

	.org	0x20000
data:
	.space	128

	.org	0x30000
cases:
#define CASE(name, status, r0, r1, r2, r3, a, b, c, d, e) .word a, b, c, d, e, status, r0, r1, r2, r3
#include "insn_cases.inc"
cases_end:
