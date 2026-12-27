/* QEMU virt, starting at Non-secure EL2. The user instructions are raw
 * encodings so the A64 toolchain can link the whole probe in one ELF. */
	.section .text.entry, "ax"
	.globl _start
_start:
	mov	x0, #0x80000000
	msr	hcr_el2, x0
	mrs	x0, sctlr_el1
	orr	x0, x0, #2			/* alignment checks */
	msr	sctlr_el1, x0
	adr	x0, vectors
	msr	vbar_el1, x0
	ldr	x0, =0x40302000
	msr	sp_el1, x0
	ldr	x0, =0x40301000
	msr	sp_el0, x0
	mov	x0, #0x3c5
	msr	spsr_el2, x0
	adr	x0, kernel
	msr	elr_el2, x0
	eret

kernel:
	mov	x21, #0x09000000		/* PL011 */
	mov	x20, #0
	mov	x0, #10
	adr	x3, thumb
	orr	x3, x3, #1
	adr	x4, data
	add	x6, x4, #1
	ldr	x13, =0x40303000
	adr	x16, arm
	ldr	x17, =0x480a0010
enter:
	msr	elr_el1, x16
	msr	spsr_el1, x17
	eret

	.macro print reg
	mov	x17, \reg
	bl	hex
	.endm

handler:
	/* Vector, SPSR, ELR, ESR, R0, R1, R2, R5, R13, R14, SP, SP_EL0. */
	print	x15
	mrs	x17, spsr_el1
	bl	hex
	mrs	x17, elr_el1
	bl	hex
	mrs	x17, esr_el1
	bl	hex
	print	x0
	print	x1
	print	x2
	print	x5
	print	x13
	print	x14
	mov	x17, sp
	bl	hex
	mrs	x17, sp_el0
	bl	hex
	cmp	x20, #4
	b.ne	1f
	mrs	x17, far_el1
	bl	hex
1:	mov	w22, #10
	str	w22, [x21]
	add	x20, x20, #1
	cmp	x20, #5
	b.eq	done
	adr	x16, cases
	add	x16, x16, x20, lsl #3
	ldp	w16, w17, [x16]
	b	enter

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

done:
	mov	w22, #'e'
	str	w22, [x21]
	mov	w22, #'n'
	str	w22, [x21]
	mov	w22, #'d'
	str	w22, [x21]
	mov	w22, #10
	str	w22, [x21]
1:	b	1b

	.balign 8
cases:
	.word	arm, 0x480a0010
	.word	thumb_svc + 1, 0x880a0030
	.word	undefined, 0x30
	.word	breakpoint, 0x30
	.word	fault, 0x40000830
	.ltorg

	.org	0x800
vectors:
	.org	0xe00
lower32:
	adr	x15, lower32
	b	handler

	.org	0x1000
arm:
	.word	0x12800001		/* ADDNE r0, r0, #1 */
	.word	0xe2800001		/* ADD r0, r0, #1 */
	.word	0xe5941000		/* LDR r1, [r4] */
	.word	0xea000000		/* B to BLX */
	.word	0xe7f000f0		/* UDF */
	.word	0xe12fff33		/* BLX r3 */
	.word	0xef001234		/* SVC #0x1234 */

	.org	0x1100
thumb:
	.hword	0x3002			/* ADDS r0, #2 */
	.hword	0x6862			/* LDR r2, [r4, #4] */
	.hword	0xe000			/* B to ADD.W */
	.hword	0xde00
	.hword	0xf100, 0x0010		/* ADD.W r0, r0, #16 */
	.hword	0xf8d4, 0x5008		/* LDR.W r5, [r4, #8] */
	.hword	0xf000, 0xb801		/* B.W to BX */
	.hword	0xde00
	.hword	0x4770			/* BX lr */

	.org	0x1200
thumb_svc:
	.hword	0xbf08			/* IT EQ */
	.hword	0x6830			/* LDREQ r0, [r6] */
	.hword	0xdf56			/* SVC #0x56 */
undefined:
	.hword	0xde00			/* UDF */
breakpoint:
	.hword	0xbe12			/* BKPT #0x12 */
fault:
	.hword	0x6830			/* LDREQ r0, [r6], with ITSTATE restored by ERET */

	.org	0x1300
data:
	.word	0x11223344, 0x55667788, 0x99aabbcc
