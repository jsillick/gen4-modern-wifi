/* SPDX-License-Identifier: GPL-3.0-or-later */
/* SPDX-FileCopyrightText: 2026 Jake Sillick */
ENTRY(g_header)
SECTIONS
{
	. = 0x09FF0000;
	.all : { KEEP(*(.header)) *(.text*) *(.rodata*) . = ALIGN(4); }
	__size__ = SIZEOF(.all);
	/* It runs in the ROM, so there is no memory for variables. */
	.bad : { *(.data*) *(.bss*) *(COMMON) }
	ASSERT(SIZEOF(.bad) == 0, "Variables are not possible")
	/DISCARD/ : { *(.comment) *(.ARM*) }
}
