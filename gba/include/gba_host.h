// SPDX-License-Identifier: GPL-3.0-or-later
// Between the program in AgbBg (gba/source) and its Wi-Fi code (gba/wifi), which is a separate binary inside of it.
#pragma once

#include <stdint.h>
#include "ds_wifi.h"

// Values for GbaState.error in addition to the ones of the Wi-Fi code.
#define GBA_ERR_NO_CONFIG    (100u)
#define GBA_ERR_NO_FIRMWARE  (101u)

#define GBA_MAX_PEER_PACKET  (512u)

typedef struct
{
	uintptr_t ioBase;             // Where the registers at 0x10100000 are mapped.
	uint32_t (*getTicks)(void);   // Any clock that counts up. May overflow, but not more than once between 2 calls of run().
	uint32_t ticksPerMs;

	uint32_t random[16];
	const DswNetwork *networks;   // DSW_MAX_NETWORKS. Copied.
	const uint8_t *firmware;      // See GbwData. Not copied.
	uint32_t firmwareSize;

	// Packets for the same program on another console in the network. run() calls these.
	uint32_t (*peerSend)(void *packet);                      // Fills in up to GBA_MAX_PEER_PACKET bytes, returns the size or 0.
	void (*peerReceive)(const void *packet, uint32_t size);  // The packet is aligned to 4 bytes.

	// NULL for normal Wi-Fi. Otherwise it only prepares the chip for the radio of the DS, see wifiPrepareDsRadio(). This
	// returns the flags. If run() is called again after that, it starts over.
	uint32_t (*dsRadioFlags)(void);
} GbaHost;

typedef struct
{
	volatile uint32_t stopped;    // It has given up and trying again doesn't help.
	volatile uint32_t connected;
	volatile uint32_t failures;   // Failed tries to connect and lost connections.
	volatile uint32_t error;      // Last error and the step (see WifiStep) it happened in.
	volatile uint32_t errorStep;
	volatile uint32_t dsRadioReady; // How often the chip was ready for the radio of the DS.
	volatile uint32_t pressed;    // Bits 0-11: A, B, Select, Start, right, left, up, down, R, L, X, Y.
	volatile uint32_t home;       // How often these were pressed.
	volatile uint32_t power;
	volatile uint8_t ip[4];
} GbaState;

typedef struct
{
	// Returns after about this time. Needs about 500 bytes of stack. Never call it from 2 threads or interrupts at once.
	void (*run)(uint32_t budgetUs);
	const GbaState *state;
} GbaApi;

// At the start of the Wi-Fi code. Works at any address that is a multiple of 32. The host struct is copied. Returns NULL if
// it was already called.
typedef const GbaApi* (*GbaStartFunc)(const GbaHost *host);
