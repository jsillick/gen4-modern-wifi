/* SPDX-License-Identifier: GPL-3.0-or-later */
ENTRY(_start) SECTIONS { . = 0x02000000; .text : { *(.start) *(.text*) *(.rodata*) *(.data*) *(.bss*) } /DISCARD/ : { *(.ARM.*) *(.comment) } }
