/* SPDX-License-Identifier: GPL-3.0-or-later */
/* SPDX-FileCopyrightText: 2026 Jake Sillick */
SECTIONS
{
	. = 0x08000000;
	.start : { KEEP(*(.start)) }
	.text : { *(.text*) *(.rodata*) *(.data*) }
	.slot3 0x0800A468 : { KEEP(*(.slot3)) }
	.slot1 0x0800B638 : { KEEP(*(.slot1)) }
	.slot2 0x0800B9B8 : { KEEP(*(.slot2)) }
	/DISCARD/ : { *(.comment) *(.ARM*) }
}
