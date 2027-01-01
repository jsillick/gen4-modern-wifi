/* SPDX-License-Identifier: GPL-3.0-or-later */
OUTPUT_FORMAT("elf32-littlearm", "elf32-bigarm", "elf32-littlearm")
OUTPUT_ARCH(arm)
ENTRY(_start)

/* Linked for address 0 like ../wifi/linker.ld. But the code has its own pages, see include/gba_wifi_oaf.h. */
SECTIONS
{
    . = 0;

    .header   : { KEEP(*(.header)) }
    g_wifiCode = .; /* For the log of game_link.c. */
    .text     : { *(.text*) . = ALIGN(4); }
    g_wifiCodeEnd = .;
    .rodata   : { *(.rodata*) . = ALIGN(4); }
    .rel.dyn  : { __rel_start__ = .; *(.rel*) __rel_end__ = .; }
    .dynamic  : { *(.dynamic) }
    .dynsym   : { *(.dynsym) }
    .dynstr   : { *(.dynstr) }
    .hash     : { *(.hash) *(.gnu.hash) }
    . = ALIGN(0x1000);
    __code_end__ = .;
    .data     : { *(.got*) *(.data*) . = ALIGN(32); }
    __bss_start__ = .;
    .bss (NOLOAD) : { *(.bss*) *(COMMON) . = ALIGN(32); }
    __mem_end__ = .;

    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.interp) }
}
