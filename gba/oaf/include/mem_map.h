// SPDX-License-Identifier: GPL-3.0-or-later
// Instead of ../../include/mem_map.h: open_agb_firm uses the real addresses.
#pragma once

#define IO_COMMON_BASE  (0x10100000u)
#define GBA_ROM         ((u8 *)0x20000000) // Only accessible until the GBA starts.
