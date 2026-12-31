/* SPDX-License-Identifier: GPL-3.0-or-later */
ENTRY(_start)
SECTIONS
{
	. = 0x02380000; .start : { *(.start) }
	.image 0x037F8000 : AT(LOADADDR(.start) + SIZEOF(.start)) { __start__ = .; *(.text*) *(.rodata*) *(.data*) . = ALIGN(0x1000); __end__ = .; }
	.bss (NOLOAD) : { *(.bss*) *(COMMON) . = ALIGN(4); __bss_end__ = .; }
	/DISCARD/ : { *(.ARM.*) *(.comment) }
}
