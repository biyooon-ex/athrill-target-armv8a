/* Two SPI0 controllers on one CAN bus. The first request is simultaneous.
 * SPDX-License-Identifier: MIT
 */
	.text
	.globl _start
_start:
	ldr x19, =0x3f200000
	ldr x20, =0x3f204000
	ldr x21, =0x3f201000
	mov w22, #0x80			/* CE1 on GPIO 7 */
	mov w0, #0x70
	str w0, [x21, #0x2c]
	mov w0, #0x301
	str w0, [x21, #0x30]
	mov w0, #0x200000
	str w0, [x19]
	str w22, [x19, #0x1c]
	mov w0, #0x80
	str w0, [x20]

	/* Write CNF3, CNF2, CNF1, CANINTE. 16 MHz, 500 kbit/s. */
	bl select
	mov w0, #2
	bl byte
	mov w0, #0x28
	bl byte
	mov w0, #1
	bl byte
	mov w0, #0xb5
	bl byte
	mov w0, #0
	bl byte
	mov w0, #1
	bl byte
	bl release
	bl select
	mov w0, #2
	bl byte
	mov w0, #0x0f
	bl byte
	mov w0, #0
	bl byte
	bl release

	bl select
	mov w0, #0x40
	bl byte
	mov w0, #(0x20 + NODE)
	bl byte
	mov w0, #0
	bl byte
	bl byte
	bl byte
	mov w0, #1
	bl byte
	mov w0, #(65 + NODE)
	bl byte
	bl release
	bl select
	mov w0, #0x81
	bl byte
	bl release

	/* Read the peer's ID and data after INT. */
1:	ldr w0, [x19, #0x34]
	tbnz w0, #24, 1b
	bl select
	mov w0, #0x90
	bl byte
	mov w0, #0
	bl byte
	cmp w0, #(0x21 - NODE)
	b.ne failed
	mov w0, #0
	bl byte
	bl byte
	bl byte
	bl byte
	cmp w0, #1
	b.ne failed
	mov w0, #0
	bl byte
	cmp w0, #(66 - NODE)
	b.ne failed
	str w0, [x21]
	bl release
3:	bl select
	mov w0, #0xa0
	bl byte
	mov w0, #0
	bl byte
	bl release
	cmp w0, #4
	b.eq 3b
	cmp w0, #8
	b.ne failed
	mov w0, #10
	str w0, [x21]
2:	wfi
	b 2b
failed:
	mov w0, #33
	str w0, [x21]
	b 2b
select:
	str w22, [x19, #0x28]
	ret
release:
	str w22, [x19, #0x1c]
	ret
byte:
	str w0, [x20, #4]
	ldr w0, [x20, #4]
	ret
	.ltorg
