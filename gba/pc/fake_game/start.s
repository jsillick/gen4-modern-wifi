@ SPDX-License-Identifier: GPL-3.0-or-later
@ SPDX-FileCopyrightText: 2026 Jake Sillick
.section .start, "ax"
.arm
	b start
	.space 0xBC @ Filled in by gbafix.
start:
	ldr r0, =main
	bx r0
.pool
