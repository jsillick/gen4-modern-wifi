/* SPDX-License-Identifier: GPL-3.0-or-later */
OUTPUT_FORMAT("elf32-littlearm", "elf32-bigarm", "elf32-littlearm")
OUTPUT_ARCH(arm)

/* Only data, nothing in it is linked to an address. */
SECTIONS
{
    . = 0;
    .all : { KEEP(*(.all)) }
    /DISCARD/ : { *(.ARM.attributes) *(.comment) }
}
