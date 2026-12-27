.section .start, "ax"
.arm
	b start
	.space 0xBC @ Filled in by gbafix.
start:
	ldr r0, =main
	bx r0
.pool
