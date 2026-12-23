/* SPDX-License-Identifier: GPL-3.0-or-later */
/* An option file (see ds_wifi_module.h): a flat binary for its slot below the core. */
OUTPUT_FORMAT("elf32-littlearm", "elf32-bigarm", "elf32-littlearm")
OUTPUT_ARCH(arm)
ENTRY(g_module)

SECTIONS
{
    . = __run_start__;
    .header : { KEEP(*(.header)) . = ALIGN(4); }
    .text   : { *(.text*) *(.glue_7*) *(.v4_bx) . = ALIGN(4); }
    .rodata : { *(.rodata*) . = ALIGN(4); }
    .data   : { *(.data*) . = ALIGN(4); }
    .bss (NOLOAD) : ALIGN(8) { *(.bss*) *(COMMON) . = ALIGN(8); }
    __run_end__ = .;
    ASSERT(__run_end__ <= __run_start__ + 0x20000, "The option file is too big for its slot")

    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) }
}
