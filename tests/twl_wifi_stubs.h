// SPDX-License-Identifier: GPL-3.0-or-later
// Replaces the headers of Luma3DS's arm9 for twl_wifi.c on the PC.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32; typedef uint64_t u64;
u8 *memsearch(u8 *startPos, const void *pattern, u32 size, u32 patternSize);
void twlModcrypt(void *data, u32 size, const u8 *key, const u8 *ctr);
extern u8 twl_wifi_bin[];
extern u32 twl_wifi_bin_size;
