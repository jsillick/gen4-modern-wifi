// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Jake Sillick

#include <string.h>
#include "types.h"

void *memcpy(void *restrict dst, const void *restrict src, size_t size)
{
    u8 *dst8 = (u8 *)dst;
    const u8 *src8 = (const u8 *)src;

    if((((uintptr_t)dst | (uintptr_t)src) & 3) == 0)
    {
        for(; size >= 4; size -= 4, dst8 += 4, src8 += 4) *(u32 *)dst8 = *(const u32 *)src8;
    }
    while(size-- > 0) *dst8++ = *src8++;

    return dst;
}

void *memmove(void *dst, const void *src, size_t size)
{
    u8 *dst8 = (u8 *)dst;
    const u8 *src8 = (const u8 *)src;

    if(dst8 < src8) while(size-- > 0) *dst8++ = *src8++;
    else while(size-- > 0) dst8[size] = src8[size];

    return dst;
}

void *memset(void *dst, int val, size_t size)
{
    u8 *dst8 = (u8 *)dst;
    while(size-- > 0) *dst8++ = (u8)val;

    return dst;
}

int memcmp(const void *a, const void *b, size_t size)
{
    const u8 *a8 = (const u8 *)a, *b8 = (const u8 *)b;
    for(size_t i = 0; i < size; i++)
        if(a8[i] != b8[i]) return a8[i] - b8[i];

    return 0;
}
