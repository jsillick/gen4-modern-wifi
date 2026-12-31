@ SPDX-License-Identifier: GPL-3.0-or-later
@ SPDX-FileCopyrightText: 2026 Jake Sillick
@ G3ClientHeader, see gen3_patch.h
.section .header, "ax"
.global g_header
g_header:
	.word 0x43334731
	.word __size__
	.word linkMain1
	.word getMultiplayerId
	.word rfuCheckId
	.word rfuStartCommand
	.word rfuTimer
	.word rfuSetError
	.space 36
