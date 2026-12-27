/* The EL2 loop sets the access controls. EL1 runs the user cases and
   acknowledges the pending SGI or the timer that wakes WFI. */
	.section .text.entry, "ax"
	.globl _start
_start:
	adr	x0, vectors
	msr	vbar_el1, x0
	adr	x0, hyp_vectors
	msr	vbar_el2, x0
	msr	cntvoff_el2, xzr
	mov	x21, #0x09000000
	mov	x22, #0x08010000
	mov	x23, #0x08000000
	mov	w0, #1
	str	w0, [x23]
	str	w0, [x22]
	mov	w0, #0xf0
	str	w0, [x22, #4]
	mov	w0, #0xa0
	strb	w0, [x23, #4 * 256 + 1]
	strb	w0, [x23, #4 * 256 + 27]
	mov	w0, #(1 << 27)
	str	w0, [x23, #0x100]
	adr	x19, cases
	adr	x24, cases_end
	mov	x20, #0
next:
	mov	x0, #3
	msr	cntp_ctl_el0, x0
	msr	cntv_ctl_el0, x0
	ldr	x0, =0x1234567820000000
	msr	cntp_cval_el0, x0
	msr	cntv_cval_el0, x0
	ldr	w0, [x19, #28]
	orr	x0, x0, #0x80000000
	msr	hcr_el2, x0
	ldr	w0, [x19, #24]
	msr	cnthctl_el2, x0
	ldr	w0, [x19, #20]
	msr	hstr_el2, x0
	ldr	w0, [x19, #12]
	msr	mdcr_el2, x0
	ldr	w0, [x19, #16]
	msr	mdscr_el1, x0
	ldr	w0, [x19, #4]
	msr	cntkctl_el1, x0
	ldr	w0, [x19, #8]
	ldr	x1, =0x30d00800
	orr	x0, x0, x1
	msr	sctlr_el1, x0
	ldr	w0, [x19, #32]
	msr	pmuserenr_el0, x0
	msr	pmselr_el0, xzr
	msr	pmccntr_el0, xzr
	ldr	x0, =0xdeadbeef11223344
	msr	tpidr_el0, x0
	ldr	x0, =0x5566778899aabbcc
	msr	tpidrro_el0, x0
	msr	esr_el1, xzr
	msr	esr_el2, xzr
	mov	x0, #0x3c5
	msr	spsr_el2, x0
	adr	x0, kernel
	msr	elr_el2, x0
	eret

kernel:
	adr	x4, data
	mov	w0, #0x1234
	str	w0, [x4]
	str	w0, [x4, #4]
	ldr	w0, [x19, #40]
	cbz	w0, 1f
	ldr	w0, =0x02000001
	str	w0, [x23, #0xf00]
	dsb	sy
1:	ldr	w25, [x19, #36]
	cmp	w25, #8
	b.ne	2f
	mov	x0, #10000
	msr	cntv_tval_el0, x0
	mov	x0, #1
	msr	cntv_ctl_el0, x0
	isb
2:	ldr	w16, [x19]
	msr	spsr_el1, x16
	add	x16, x19, #48
	msr	elr_el1, x16
	ldr	w0, =0x10000003
	ldr	w1, =0x12345678
	mov	w2, #2
	mov	w3, #3
	.irp n,5,6,7,8,9,10,11,12,13,14
	mov	w\n, #\n
	.endr
	ldr	w16, [x19, #24]
	tbz	w16, #0, 1f
	mrs	x26, cntpct_el0
1:	mrs	x27, cntvct_el0
	eret

irq:
	ldr	w16, [x22, #12]
	cmp	w16, #27
	b.ne	1f
	msr	cntv_ctl_el0, xzr
	str	w16, [x22, #16]
	dsb	sy
	eret
1:	str	w16, [x22, #16]
	dsb	sy
	adr	x15, irq_vector
	mrs	x28, spsr_el1
	mrs	x29, elr_el1
	mrs	x16, esr_el1
	bl	record
	eret

sync:
	adr	x15, sync_vector
	mrs	x28, spsr_el1
	mrs	x29, elr_el1
	mrs	x16, esr_el1
	lsr	w17, w16, #26
	cmp	w17, #0x11
	b.ne	1f
	cbz	w25, 1f
	cmp	w25, #8
	b.eq	1f
	bl	properties
1:	bl	record
	hvc	#0

hyp_sync:
	mrs	x16, esr_el2
	lsr	w17, w16, #26
	cmp	w17, #0x16
	b.eq	advance
	adr	x15, hyp_vector
	mrs	x28, spsr_el2
	mrs	x29, elr_el2
	bl	record
advance:
	add	x20, x20, #1
	add	x19, x19, #64
	cmp	x19, x24
	b.lo	next
	mov	w0, #'e'
	str	w0, [x21]
	mov	w0, #'n'
	str	w0, [x21]
	mov	w0, #'d'
	str	w0, [x21]
	mov	w0, #10
	str	w0, [x21]
1:	b	1b

/* Time fields are replaced by the result of the corresponding check.
   Compare counters with readings on either side of the user access. */
properties:
	cmp	w25, #1
	b.eq	frequency
	cmp	w25, #4
	b.lo	counter
	cmp	w25, #6
	b.lo	tval
	cmp	w25, #11
	b.hs	cval
	cmp	w25, #9
	b.hs	tval_write
	mrs	x17, pmccntr_el0
	cmp	w25, #7
	b.eq	paired
	cmp	w0, w17
	cset	w0, eq
	ret
frequency:
	mrs	x17, cntfrq_el0
	cmp	w0, w17
	cset	w0, eq
	ret
counter:
	cmp	w25, #2
	b.ne	1f
	mrs	x17, cntpct_el0
	mov	x18, x26
	b	2f
1:	mrs	x17, cntvct_el0
	mov	x18, x27
2:	orr	x0, x0, x1, lsl #32
	cmp	x0, x18
	cset	w1, hi
	cmp	x17, x0
	cset	w0, hi
	sub	x17, x17, x18
	cmp	x17, #0x100000
	cset	w18, lo
	and	w0, w0, w18
	ret
tval:
	cmp	w25, #4
	b.ne	1f
	mrs	x17, cntp_tval_el0
	b	2f
1:	mrs	x17, cntv_tval_el0
2:	sub	w17, w0, w17
	cmp	w17, #0x100000
	cset	w0, lo
	ret

tval_write:
	cmp	w25, #9
	b.ne	1f
	mrs	x17, cntp_tval_el0
	b	2f
1:	mrs	x17, cntv_tval_el0
2:	sub	w17, w0, w17
	cmp	w17, #0x100000
	cset	w1, lo
	ret

cval:
	tbnz	w25, #0, 1f
	mrs	x17, cntv_cval_el0
	b	2f
1:	mrs	x17, cntp_cval_el0
2:	cmp	w25, #13
	b.lo	paired
	orr	x18, x0, x1, lsl #32
	cmp	x18, x17
	cset	w1, eq
	ret
paired:
	orr	x18, x0, x1, lsl #32
	cmp	x18, x17
	cset	w0, eq
	mov	w1, #0
	ret

	.macro print reg
	mov	x17, \reg
	bl	hex
	.endm

record:
	mov	x26, x30
	print	x15
	print	x20
	print	x28
	print	x29
	print	x16
	.irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14
	print	x\n
	.endr
	ldr	w17, [x4]
	bl	hex
	ldr	w17, [x4, #4]
	bl	hex
	mrs	x17, tpidr_el0
	bl	hex
	mrs	x17, tpidr_el0
	lsr	x17, x17, #32
	bl	hex
	mov	w17, #10
	str	w17, [x21]
	ret	x26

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
	.ltorg

	.org	0x800
vectors:
	.org	0xe00
sync_vector:
	b	sync
	.org	0xe80
irq_vector:
	b	irq
	.org	0x1000
hyp_vectors:
	.org	0x1400
hyp_vector:
	b	hyp_sync
	.org	0x1800
data:
	.space	32
cases:
#include "system_cases.inc"
cases_end:
