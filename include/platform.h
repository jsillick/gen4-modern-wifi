// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "types.h"
#include "ds_wifi.h"

extern DswShared g_shared;

#ifdef __ARM11__
// For GBA games (gba/wifi/main.c).
extern uintptr_t g_ioBase;        // Where the registers at 0x10100000 are mapped.
extern const u8 *g_firmware;      // For the Wi-Fi chip, see ar6k_boot.c.
extern u32 g_firmwareSize;
void udpReceived(const u16 port, const u8 *const data, const u32 size);
#endif

// Gives control back to the host until the next frame.
void coYield(void);

// Same but only if our time for this frame is used up. Must be called regularly by everything that takes long.
void coPoll(void);

// Call this instead if there is nothing to do until the chip has something for us.
void coWait(void);

// Bit 0: Short command for the keys, bit 1: protocol version 2 instead of 3. Changes after each failed try until one
// connection has worked, because firmware versions of the chip differ.
u32 wifiVariant(void);

// Until the end of the block nothing yields, so the host has to wait.
void coBlock(const bool block);

// In steps of one frame.
u32 getMs(void);

// These always wait at least until the next frame. Except in a block, where they are precise.
void TIMER_sleepMs(const u32 ms);
void TIMER_sleepUs(const u32 us);

u32 PRNG_GetRand0(void);
u32 PRNG_GetRand1(void);
