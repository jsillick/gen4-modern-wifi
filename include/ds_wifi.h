// SPDX-License-Identifier: GPL-3.0-or-later
// The saved networks that the loaders pass on, and the state that the Wi-Fi code shares with the program around it.
// The name and the fields that nothing uses here come from the Wi-Fi core for DS games, which this code was a part of.
// Luma3DS still has the longer version of this file for that core.
#pragma once

#include <stdint.h>

#define DSW_MAX_NETWORKS  (3u)

typedef struct
{
	uint8_t ssid[32];
	uint8_t pmk[32];
	uint32_t ssidSize;         // 0 = not used.
} DswNetwork;

typedef struct
{
	uint32_t random[16];
	DswNetwork networks[DSW_MAX_NETWORKS];
	volatile uint32_t stop;          // Not used here.
	volatile uint32_t stopped;       // Same.
	volatile uint32_t connected;     // Same.
	volatile uint8_t ip[4];          // Same.
	volatile uint32_t failures;      // Same.
	volatile uint32_t frames;        // Since the start, about 60 per second.
	volatile uint32_t netMagic;      // Same as the others that are not used, up to the end.
	void (*netCheck)(void);
	volatile uint32_t offline;
	volatile uint32_t netWanted;
} DswShared;
