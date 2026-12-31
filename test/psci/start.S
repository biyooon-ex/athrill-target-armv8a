/* The first instructions at EL2 keep the firmware's X0 and record the entry state. */
	.section .text.entry, "ax"
	.globl	_start
_start:
	mrs	x0, mpidr_el1
	and	x0, x0, #0xff
	bl	set_stack
	b	primary

	.globl	secondary
secondary:
	mov	x5, #0
	b	record

	.globl	restarted
restarted:
	mov	x5, #1
record:
	mrs	x1, CurrentEL
	mrs	x2, daif
	mrs	x3, sctlr_el2
	and	x3, x3, #1
	bl	set_stack
	b	secondary_main

set_stack:
	mrs	x4, mpidr_el1
	and	x4, x4, #0xff
	adrp	x6, __stacks
	add	x6, x6, :lo12:__stacks
	add	x7, x4, #1
	add	x6, x6, x7, lsl #14
	mov	sp, x6
	ret

	.globl	enter_el1
enter_el1:
	mov	x0, sp
	msr	sp_el1, x0
	adr	x0, finish
	msr	elr_el2, x0
	mov	x0, #0x3c5	/* EL1h, DAIF masked */
	msr	spsr_el2, x0
	eret

	/* IRQ at EL2h. Only the restarted core unmasks it. */
	.balign	2048
	.globl	vectors
vectors:
	.space	0x280
	b	irq
irq:
	stp	x0, x1, [sp, #-16]!
	mov	x0, #0x08010000
	ldr	w1, [x0, #0xc]
	str	w1, [x0, #0x10]
	adrp	x0, received
	add	x0, x0, :lo12:received
	stlr	w1, [x0]
	ldp	x0, x1, [sp], #16
	eret
