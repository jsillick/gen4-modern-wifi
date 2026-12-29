// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Jake Sillick
#pragma once

#include "types.h"

// AgbBg is only allowed to use a few system calls. All of these are in its list.
s32 svcCreateThread(u32 *handle, void (*entry)(void *), void *arg, void *stackTop, s32 priority, s32 core);
void __attribute__((noreturn)) svcExitThread(void);
void svcSleepThread(s64 ns);
u64 svcGetSystemTick(void);

// Writes the data cache back to memory.
s32 svcStoreProcessDataCache(u32 process, const void *addr, u32 size);

#define CUR_PROCESS_HANDLE  (0xFFFF8001u)

#define TICKS_PER_MS        (268112u) // Rounded up. The clock is 268111856 Hz.
