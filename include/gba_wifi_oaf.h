// SPDX-License-Identifier: GPL-3.0-or-later
// Interface between the second program in pokemon-gen3-3ds-link.bin (see gen3_link.h) and open_agb_firm, which runs it on core 1.
// Loaders copy this file. gba_wifi.h is the same for Nintendo's AGB_FIRM.
//
// What a loader does:
//  1. Find the program in the file and check magic and sizes. Skip it otherwise.
//  2. Put it at an address that is a multiple of GWO_ALIGN with memSize bytes of room, outside of FCRAM. Nothing has to be
//     cleared. The first codeSize bytes must be executable and are never written, the rest must be writable.
//  3. Call everything from the same core, in privileged mode, with the registers at 0x10100000 (and the FIFO of the Wi-Fi
//     controller, 0x200000 behind it) mapped at their real addresses:
//     start() once, patch() after the game was loaded to 0x20000000 and before the GBA starts, and if that
//     returned 1, begin() and then poll() all the time. Interrupts should be off, because the game waits for poll().
//  4. From begin() to stop() nothing else may write the override registers of the GBA's buttons. See GwoHost.pad.
#pragma once

#include <stdint.h>
#include "ds_wifi.h"

// Also the version of this interface. A loader ignores a file with another one.
#define GWO_MAGIC              (0x334F5747u) // "GWO3"
#define GWO_ALIGN              (0x1000u)
#define GWO_TICKS_PER_MS       (268112u)     // Of GwoHost.getTicks(). The clock is 268111856 Hz.
#define GWO_MAX_FIRMWARE_SIZE  (0x8000u)
#define GWO_STACK_SIZE         (0x1000u)     // What the functions need at most.

#define GWO_PAD(sel, pressed)  ((uint32_t)(sel)<<16 | (~(uint32_t)(pressed) & 0xFFFFu))

typedef struct
{
	uint32_t (*getTicks)(void);   // May overflow, but not more than once between 2 calls of poll().
	const volatile uint32_t *pad; // What the override registers should have, see GWO_PAD(). Written by another core at any time.
	uint32_t random[16];
	uint8_t wantedIp[4];          // The address to ask the router for, see wifi_address.h. 0.0.0.0: Any.
} GwoHost;

typedef struct
{
	volatile uint32_t connected;
	volatile uint32_t stopped;    // It has given up and trying again doesn't help. The game still gets its answers.
	volatile uint32_t failures;   // Failed tries to connect and lost connections.
	volatile uint32_t error;      // The last one. GWO_ERR_... or from the Wi-Fi code.
	volatile uint32_t errorStep;
	volatile uint8_t ip[4];
	// From another device in the network. The program doesn't press these buttons, GwoHost.pad should have them.
	volatile uint32_t pressed;    // Bits 0-11: A, B, Select, Start, right, left, up, down, R, L, X, Y. 0 without a connection.
	volatile uint32_t power;      // How often POWER was pressed.
} GwoState;

#define GWO_ERR_NO_CONFIG    (100u)
#define GWO_ERR_NO_FIRMWARE  (101u)

typedef struct
{
	// Changes the game if it's a known one. Returns 1 then and 0 if it has changed nothing. Needs all 32 MiB for the game.
	uint32_t (*patch)(void);
	// networks: DSW_MAX_NETWORKS, copied. firmware: For the Wi-Fi chip, "A6FW", 4 times address and size, then the
	// parts. Aligned to 4 bytes and not copied. Call this even without networks or firmware.
	void (*begin)(const DswNetwork *networks, const uint8_t *firmware, uint32_t firmwareSize);
	void (*poll)(void);           // Returns after about 10 ms or less.
	void (*stop)(void);           // Turns the Wi-Fi chip off. Nothing else may be called afterwards.
	const GwoState *state;
} GwoApi;

// At the start of the program. All sizes are multiples of 32, codeSize is one of GWO_ALIGN.
typedef struct
{
	uint32_t magic;
	uint32_t fileSize;
	uint32_t memSize;
	uint32_t codeSize;
	uint32_t start;               // Offset of GwoStartFunc.
} GwoHeader;

// The host struct is copied. Returns NULL if it was already called.
typedef const GwoApi* (*GwoStartFunc)(const GwoHost *host);
