/* SPDX-License-Identifier: GPL-3.0-or-later */
/* SPDX-FileCopyrightText: 2026 Jake Sillick */
SECTIONS
{
	. = 0x08000000;
	.start : { KEEP(*(.start)) }
	.text : { *(.text*) *(.rodata*) *(.data*) }
	.slot3 0x0800A468 : { KEEP(*(.slot3)) }
	.slot7 0x0800AF18 : { KEEP(*(.slot7)) }
	.slot1 0x0800B638 : { KEEP(*(.slot1)) }
	.slot2 0x0800B9B8 : { KEEP(*(.slot2)) }
	.slot4 0x082E3214 : { KEEP(*(.slot4)) }
	.slot5 0x082E3428 : { KEEP(*(.slot5)) }
	.slot6 0x082E6D6C : { KEEP(*(.slot6)) }
	/DISCARD/ : { *(.comment) *(.ARM*) }
}
