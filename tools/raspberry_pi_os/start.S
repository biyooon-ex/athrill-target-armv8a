/*
 * What the firmware of a Raspberry Pi leaves for the first core and the others, at
 * the start of the memory. boot.py puts it there and the Devicetree, the kernel and
 * the initramfs at the addresses below.
 *
 * The kernel starts at EL2 with the Devicetree's address in x0 (Linux:
 * Documentation/arch/arm64/booting.rst), the UART is on. The other cores wait until
 * Linux writes where they start (the Devicetree's "spin-table" with cpu-release-addr).
 * On the Raspberry Pi 5 only core 0 comes here. PSCI starts the others.
 *
 * start.bin is made from it by
 *   aarch64-linux-gnu-gcc -c -o start.o start.S
 *   aarch64-linux-gnu-objcopy -O binary -j .text start.o start.bin
 * For start-bt.bin compile with -DBLUETOOTH, for start-pi4.bin with -DRASPI4.
 * For start-pi5.bin compile with -DRASPI5.
 */
#ifdef RASPI5
	.equ	UART, 0x107d001000
#elif defined(RASPI4)
	.equ	UART, 0xfe201000
#else
	.equ	UART, 0x3f201000
#endif
	.equ	DEVICETREE, 0x100000
	.equ	KERNEL, 0x200000

	.text
	.globl	_start
_start:
	mrs	x0, CurrentEL
	cmp	x0, #(3 << 2)
	b.ne	el2
	mov	x0, #0x531			/* RW, HCE, NS */
	msr	scr_el3, x0
	msr	cptr_el3, xzr
	mov	x0, #0x3c9			/* EL2h, all masked */
	msr	spsr_el3, x0
	adr	x0, el2
	msr	elr_el3, x0
	isb
	eret
el2:
	mov	x1, xzr
	mov	x2, xzr
	mov	x3, xzr
	mrs	x5, mpidr_el1
	and	x5, x5, #3
	cbnz	x5, others
#ifdef BLUETOOTH
	ldr	x6, =0x3f215000
	mov	w7, #1
	str	w7, [x6, #4]
	str	wzr, [x6, #0x60]
	mov	w7, #3
	str	w7, [x6, #0x4c]
	mov	w7, #270			/* 250 MHz / (8 * 271) */
	str	w7, [x6, #0x68]
	mov	w7, #3
	str	w7, [x6, #0x60]
#else
	ldr	x6, =UART
	mov	w7, #0x70			/* 8 bits, FIFO */
	str	w7, [x6, #0x2c]
	mov	w7, #0x301			/* the UART, its transmitter and receiver */
	str	w7, [x6, #0x30]
#endif
	ldr	x0, =DEVICETREE
	ldr	x4, =KERNEL
	br	x4
others:
	adr	x6, release
	mov	x0, xzr
1:	wfe
	ldr	x4, [x6, x5, lsl #3]
	cbz	x4, 1b
	br	x4
	.ltorg
	.org	0xd8
release:
	.quad	0, 0, 0, 0
