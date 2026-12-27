// SPDX-License-Identifier: GPL-3.0-or-later
// Interface between gen4-modern-wifi-gba.bin, the program for GBA games on the 3DS, and Luma3DS, which adds it to AgbBg:
// the only process on the ARM11 while a GBA game runs. Loaders copy this file.
//
// What a loader does:
//  1. Read the file and check magic and size: it ends where GbwData begins (dataAddr - runAddr). Skip it otherwise.
//  2. Append GbwData. Up to endAddr there is room for it. Set endAddr to the end of the data.
//  3. Put everything behind AgbBg's code so that it gets loaded to loadAddr.
//  4. Fill in the second part of GbwHeader and replace the 4 calls in AgbBg.
#pragma once

#include <stdint.h>
#include "ds_wifi.h"

// Also the version of this interface. A loader ignores a file with another one, so both don't have to be updated at once.
#define GBW_MAGIC              (0x32574247u) // "GBW2"
#define GBW_MAX_FIRMWARE_SIZE  (0x8000u)
#define GBW_CALIBRATION_SIZE   (0x200u)

// At the start of the file. All hooks are Thumb functions with bit 0 set.
typedef struct
{
	uint32_t magic;
	uint32_t loadAddr;        // In FCRAM. The program copies itself from there to runAddr in AXIWRAM on start.
	uint32_t runAddr;         // All other addresses are relative to this.
	uint32_t endAddr;         // In the file: the end of the memory we can use.
	uint32_t dataAddr;        // Of GbwData.
	uint32_t inputHook;       // Replaces 2 instructions where AgbBg overrides the GBA buttons once per frame.
	uint32_t initHook;        // Instead of initOriginal in the startup code. Must be called at the load address.
	uint32_t presentHook;     // Instead of presentOriginal: sets the framebuffer of a screen.
	uint32_t loadedHook;      // Instead of loadedOriginal: called after the game was loaded.

	// Filled in by the loader: the functions that were called before and the addresses of AgbBg's variables.
	uint32_t initOriginal;
	uint32_t presentOriginal;
	uint32_t loadedOriginal;
	uint32_t padState;        // See gba/include/agb_bg.h
	uint32_t state;
	uint32_t events;
	uint32_t noticeState;
	uint32_t remoteInput;     // 1: Other devices can press buttons in all games. 0: Only connect the known games.
} GbwHeader;

typedef struct
{
	uint32_t random[16];      // From the hardware generator.
	DswNetwork networks[DSW_MAX_NETWORKS]; // The unused ones at the end are empty.
	uint8_t calibration[GBW_CALIBRATION_SIZE]; // The start of the flash chip on the Wi-Fi board, for the radio of the DS.
	uint32_t firmwareSize;    // At most GBW_MAX_FIRMWARE_SIZE. 0: Not found, a message tells the player.
	uint8_t firmware[];       // For the Wi-Fi chip, from the 3DS system: "A6FW", 4 times address and size, then the parts.
} GbwData;
