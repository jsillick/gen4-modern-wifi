// SPDX-License-Identifier: GPL-3.0-or-later
// Instead of gba/oaf/include/mem_map.h: memory of gba_oaf_test.c.
#pragma once
extern u8 g_io[], g_rom[];
#define IO_COMMON_BASE  ((uintptr_t)g_io)
#define GBA_ROM         (g_rom)
