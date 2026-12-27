/* A32 and T32 at the same addresses. Each TTBR0 maps its own two user pages. */
	.section .text.entry, "ax"
	.globl _start
_start:
	mov	x0, #0x80000000
	msr	hcr_el2, x0
	msr	cntvoff_el2, xzr
	mov	x0, #3
	msr	cnthctl_el2, x0
	mov	x0, #0x3c5
	msr	spsr_el2, x0
	adr	x0, kernel
	msr	elr_el2, x0
	eret

kernel:
	mov	x0, #0x300000
	msr	cpacr_el1, x0
	isb
	adr	x0, vectors
	msr	vbar_el1, x0
	ldr	x0, =0x12b5193519
	msr	tcr_el1, x0
	mov	x0, #0x04ff
	msr	mair_el1, x0
	adr	x0, arm_context
	ldr	x1, [x0, #144]
	msr	ttbr0_el1, x1
	dsb	sy
	isb
	ldr	x1, =0x30d0181d
	msr	sctlr_el1, x1
	isb

	mov	x21, #0x09000000
	mov	x22, #0x08010000
	mov	x23, #0x08000000
	mov	w1, #1
	str	w1, [x23]
	str	w1, [x22]
	mov	w1, #0xf0
	str	w1, [x22, #4]
	mov	w1, #0xa0
	strb	w1, [x23, #0x41b]
	mov	w1, #(1 << 27)
	str	w1, [x23, #0x100]
	mov	x20, #0
	mov	x19, #10000
	mov	x24, #1
	msr	cntv_tval_el0, x19
	msr	cntv_ctl_el0, x24
	b	resume

	.macro pairs op
	\op	x0, x1, [sp, #0]
	\op	x2, x3, [sp, #16]
	\op	x4, x5, [sp, #32]
	\op	x6, x7, [sp, #48]
	\op	x8, x9, [sp, #64]
	\op	x10, x11, [sp, #80]
	\op	x12, x13, [sp, #96]
	.endm

	.macro vectors_save op
	\op	q0, q1, [sp, #192]
	\op	q2, q3, [sp, #224]
	\op	q4, q5, [sp, #256]
	\op	q6, q7, [sp, #288]
	\op	q8, q9, [sp, #320]
	\op	q10, q11, [sp, #352]
	\op	q12, q13, [sp, #384]
	\op	q14, q15, [sp, #416]
	.endm

irq:
	pairs	stp
	str	x14, [sp, #112]
	mrs	x0, elr_el1
	mrs	x1, spsr_el1
	stp	x0, x1, [sp, #120]
	mrs	x0, tpidr_el0
	str	x0, [sp, #136]
	mrs	x0, fpcr
	mrs	x1, fpsr
	stp	x0, x1, [sp, #176]
	vectors_save stp
	ldr	w1, [x22, #12]
	cmp	w1, #27
	b.ne	failure
	msr	cntv_tval_el0, x19
	isb
	str	w1, [x22, #16]
	dsb	sy
	add	x20, x20, #1
	cmp	x20, #1200
	b.eq	finish
	ldr	x0, [sp, #152]
resume:
	mov	sp, x0
	ldr	x1, [sp, #144]
	msr	ttbr0_el1, x1
	isb
	ldp	x0, x1, [sp, #120]
	msr	elr_el1, x0
	msr	spsr_el1, x1
	ldr	x0, [sp, #136]
	msr	tpidr_el0, x0
	ldr	x0, [sp, #160]
	msr	tpidrro_el0, x0
	ldp	x0, x1, [sp, #176]
	msr	fpcr, x0
	msr	fpsr, x1
	vectors_save ldp
	ldr	x14, [sp, #112]
	pairs	ldp
	eret

finish:
	adr	x0, arm_data
	ldr	w1, [x0, #72]
	cbz	w1, failure
	adr	x0, thumb_data
	ldr	w1, [x0, #72]
	cbz	w1, failure
	adr	x0, success
	b	print
failure:
	adr	x0, error
print:
	msr	cntv_ctl_el0, xzr
1:	ldrb	w1, [x0], #1
	cbz	w1, 2f
	str	w1, [x21]
	b	1b
2:	b	2b
success:
	.asciz "at least 1200 switches\nerrors 0\nend\n"
error:
	.asciz "errors 1\nend\n"
	.balign 8
	.ltorg

	.org	0x800
vectors:
	.org	0xa00
	b	failure
	.org	0xe00
	b	failure
	.org	0xe80
	b	irq

	.macro context name, other, asid, status, tag
	.balign 16
\name\()_context:
	.irp n,0,1,2,3,4,5,6,7,8,9,10,11
	.quad	\tag + \n
	.endr
	.quad	0x20000, 0x20ff0, \tag + 14
	.quad	0x10000, \status
	.quad	\tag + 0x100
	.quad	0x40200000 + (\name\()_root - _start) + (\asid << 48)
	.quad	0x40200000 + (\other\()_context - _start)
	.quad	\tag + 0x200
	.quad	0
	.quad	(\tag << 10) & 0x07c00000, ((\tag << 16) & 0xf0000000) | 0x08000010
	.irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	.quad	(\tag << 48) | (\n << 32) | (\tag + \n)
	.endr
	.endm

	.org	0x1000
	context arm, thumb, 1, 0xa80a0010, 0x1100
	context thumb, arm, 2, 0x50050030, 0x2200

	.macro tables name
	.balign 4096
\name\()_root:
	.quad	0x40200000 + (\name\()_l2 - _start) + 3
	.quad	0x0040000040000701
	.balign 4096
\name\()_l2:
	.quad	0x40200000 + (\name\()_l3 - _start) + 3
	.org	\name\()_l2 + 64 * 8
	.quad	0x0060000008000405
	.org	\name\()_l2 + 72 * 8
	.quad	0x0060000009000405
	.balign 4096
\name\()_l3:
	.org	\name\()_l3 + 16 * 8
	.quad	0x40200000 + (\name\()_code - _start) + 0x0020000000000fc3
	.org	\name\()_l3 + 32 * 8
	.quad	0x40200000 + (\name\()_data - _start) + 0x0060000000000f43
	.endm

	tables arm
	tables thumb

	.macro data name, tag, flags
	.balign 4096
\name\()_data:
	.space	128
	.irp n,0,1,2,3,4,5,6,7,8,9,10,11
	.word	\tag + \n
	.endr
	.word	\tag + 14, 0x20ff0, 0x20000, \flags
	.word	\tag + 0x200, \tag + 0x100
	.org	\name\()_data + 0x300
	.irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	.quad	(\tag << 48) | (\n << 32) | (\tag + \n)
	.endr
	.word	((\tag << 10) & 0x07c00000) | ((\tag << 16) & 0xf0000000) | 0x08000010
	.endm

	data arm, 0x1100, 0xa80a0000
	data thumb, 0x2200, 0x50050000

	/* Save R0-R14, APSR and both thread IDs, then compare against the
	   task's own data. Count completed passes and check the predicates
	   before restoring the initial registers and flags. */
	.balign 4096
arm_code:
	.word	0xe88c4fff	/* stm r12, {r0, r1, r2, r3, r4, r5, r6, r7, r8, r9, r10, r11, lr} */
	.word	0xe58cd034	/* str sp, [r12, #0x34] */
	.word	0xe58cc038	/* str r12, [r12, #0x38] */
	.word	0xe10f0000	/* mrs r0, apsr */
	.word	0xe3c000ff	/* bic r0, r0, #255 */
	.word	0xe58c003c	/* str r0, [r12, #0x3c] */
	.word	0xee1d0f70	/* mrc p15, #0x0, r0, c13, c0, #0x3 */
	.word	0xe58c0040	/* str r0, [r12, #0x40] */
	.word	0xee1d0f50	/* mrc p15, #0x0, r0, c13, c0, #0x2 */
	.word	0xe58c0044	/* str r0, [r12, #0x44] */
	.word	0xe1a0000c	/* mov r0, r12 */
	.word	0xe28c1080	/* add r1, r12, #128 */
	.word	0xe3a02012	/* mov r2, #18 */
	.word	0xe4903004	/* ldr r3, [r0], #4 */
	.word	0xe4914004	/* ldr r4, [r1], #4 */
	.word	0xe1530004	/* cmp r3, r4 */
	.word	0x1a00002c	/* bne fail */
	.word	0xe2522001	/* subs r2, r2, #1 */
	.word	0x1afffff9	/* bne check */
	.word	0xe59c0048	/* ldr r0, [r12, #0x48] */
	.word	0xe2800001	/* add r0, r0, #1 */
	.word	0xe58c0048	/* str r0, [r12, #0x48] */
	.word	0xe3a00000	/* mov r0, #0 */
	.word	0xe3500000	/* cmp r0, #0 */
	.word	0x02800001	/* addeq r0, r0, #1 */
	.word	0x12800002	/* addne r0, r0, #2 */
	.word	0x02800004	/* addeq r0, r0, #4 */
	.word	0x12800008	/* addne r0, r0, #8 */
	.word	0xe3500005	/* cmp r0, #5 */
	.word	0x1a00001f	/* bne fail */
	.word	0xe28c0c01	/* add r0, r12, #0x100 */
	.word	0xeca00b20	/* vstmia r0!, {d0-d15} */
	.word	0xece00b20	/* vstmia r0!, {d16-d31} */
	.word	0xeef11a10	/* vmrs r1, fpscr */
	.word	0xe5801000	/* str r1, [r0] */
	.word	0xe28c0c01
	.word	0xe28c1c03	/* add r1, r12, #0x300 */
	.word	0xe3a02041	/* mov r2, #65 */
	.word	0xe4903004
	.word	0xe4914004
	.word	0xe1530004
	.word	0x1a000013	/* bne fail */
	.word	0xe2522001
	.word	0x1afffff9
	.word	0xe28c0b01	/* add r0, r12, #0x400 */
	.word	0xe5101080	/* ldr r1, [r0, #-128] */
	.word	0xe2811001
	.word	0xe5001080
	.word	0xed500b20	/* vldr d16, [r0, #-128] */
	.word	0xe5901000	/* change FPSCR and the reference together */
	.word	0xe2211101	/* eor r1, r1, #0x40000000 */
	.word	0xe5801000
	.word	0xeee11a10	/* vmsr fpscr, r1 */
	.word	0xe59c0044	/* ldr r0, [r12, #0x44] */
	.word	0xe2800001	/* add r0, r0, #1 */
	.word	0xee0d0f50	/* mcr p15, #0x0, r0, c13, c0, #0x2 */
	.word	0xe58c00c4	/* str r0, [r12, #0xc4] */
	.word	0xe59c00bc	/* ldr r0, [r12, #0xbc] */
	.word	0xe12cf000	/* msr APSR_nzcvqg, r0 */
	.word	0xe28c0080	/* add r0, r12, #128 */
	.word	0xe890001f	/* ldm r0, {r0, r1, r2, r3, r4} */
	.word	0xeaffffc1	/* b loop */
	.word	0xef000001	/* svc #0x1 */
	.balign 4096
thumb_code:
	.hword	0xe88c, 0x4fff	/* stm.w r12, {r0, r1, r2, r3, r4, r5, r6, r7, r8, r9, r10, r11, lr} */
	.hword	0xf8cc, 0xd034	/* str.w sp, [r12, #0x34] */
	.hword	0xf8cc, 0xc038	/* str.w r12, [r12, #0x38] */
	.hword	0xf3ef, 0x8000	/* mrs r0, apsr */
	.hword	0xf020, 0x00ff	/* bic r0, r0, #0xff */
	.hword	0xf8cc, 0x003c	/* str.w r0, [r12, #0x3c] */
	.hword	0xee1d, 0x0f70	/* mrc p15, #0x0, r0, c13, c0, #0x3 */
	.hword	0xf8cc, 0x0040	/* str.w r0, [r12, #0x40] */
	.hword	0xee1d, 0x0f50	/* mrc p15, #0x0, r0, c13, c0, #0x2 */
	.hword	0xf8cc, 0x0044	/* str.w r0, [r12, #0x44] */
	.hword	0x4660	/* mov r0, r12 */
	.hword	0xf10c, 0x0180	/* add.w r1, r12, #0x80 */
	.hword	0xf04f, 0x0212	/* mov.w r2, #0x12 */
	.hword	0xf850, 0x3b04	/* ldr r3, [r0], #4 */
	.hword	0xf851, 0x4b04	/* ldr r4, [r1], #4 */
	.hword	0x42a3	/* cmp r3, r4 */
	.hword	0xd146	/* bne fail */
	.hword	0x1e52	/* subs r2, r2, #0x1 */
	.hword	0xd1f7	/* bne check */
	.hword	0xf8dc, 0x0048	/* ldr.w r0, [r12, #0x48] */
	.hword	0xf100, 0x0001	/* add.w r0, r0, #0x1 */
	.hword	0xf8cc, 0x0048	/* str.w r0, [r12, #0x48] */
	.hword	0xf04f, 0x0000	/* mov.w r0, #0x0 */
	.hword	0x2800	/* cmp r0, #0x0 */
	.hword	0xbf0b	/* itete eq */
	.hword	0x1c40	/* addeq r0, r0, #0x1 */
	.hword	0x1c80	/* addne r0, r0, #0x2 */
	.hword	0x1d00	/* addeq r0, r0, #0x4 */
	.hword	0x3008	/* addne r0, #0x8 */
	.hword	0x2805	/* cmp r0, #0x5 */
	.hword	0xd134	/* bne fail */
	.hword	0xf50c, 0x7080	/* add.w r0, r12, #0x100 */
	.hword	0xeca0, 0x0b20	/* vstmia r0!, {d0-d15} */
	.hword	0xece0, 0x0b20	/* vstmia r0!, {d16-d31} */
	.hword	0xeef1, 0x1a10	/* vmrs r1, fpscr */
	.hword	0x6001	/* str r1, [r0] */
	.hword	0xf50c, 0x7080
	.hword	0xf50c, 0x7140	/* add.w r1, r12, #0x300 */
	.hword	0x2241	/* movs r2, #65 */
	.hword	0xf850, 0x3b04
	.hword	0xf851, 0x4b04
	.hword	0x42a3
	.hword	0xd120	/* bne fail */
	.hword	0x1e52
	.hword	0xd1f7
	.hword	0xf50c, 0x6080	/* add.w r0, r12, #0x400 */
	.hword	0xf850, 0x1c80	/* ldr r1, [r0, #-128] */
	.hword	0x3101
	.hword	0xf840, 0x1c80
	.hword	0xed50, 0x0b20	/* vldr d16, [r0, #-128] */
	.hword	0x6801
	.hword	0xf081, 0x4180	/* eor.w r1, r1, #0x40000000 */
	.hword	0x6001
	.hword	0xeee1, 0x1a10	/* vmsr fpscr, r1 */
	.hword	0xf8dc, 0x0044	/* ldr.w r0, [r12, #0x44] */
	.hword	0xf100, 0x0001	/* add.w r0, r0, #0x1 */
	.hword	0xee0d, 0x0f50	/* mcr p15, #0x0, r0, c13, c0, #0x2 */
	.hword	0xf8cc, 0x00c4	/* str.w r0, [r12, #0xc4] */
	.hword	0xf8dc, 0x00bc	/* ldr.w r0, [r12, #0xbc] */
	.hword	0xf380, 0x8c00	/* msr APSR_nzcvqg, r0 */
	.hword	0xf10c, 0x0080	/* add.w r0, r12, #0x80 */
	.hword	0xc81f	/* ldm r0, {r0, r1, r2, r3, r4} */
	.hword	0xe799	/* b loop */
	.hword	0xdf01	/* svc #0x1 */

