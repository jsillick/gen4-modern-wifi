// SPDX-License-Identifier: GPL-3.0-or-later
// Between the test program and the frontend, in the DS's main RAM.
#pragma once
#include <stdint.h>
#define TP_ADDR   0x02300000u
#define TP_MAGIC  0x34354754u
typedef struct
{
	uint32_t magic, mode;        // Set by the frontend. 0: no core, 1: we are the host (ds_wifi.h), 2: started by DslInfo.start, 3: beacons over the DS radio.
	uint32_t core;               // Its address.
	uint8_t ssid[32], pmk[32]; uint32_t ssidSize; // Mode 1
	// Set by the program.
	volatile uint32_t frames7, frames9, halts, running, connected, failures, coreFrames, firstConnected;
	volatile uint8_t ip[4];
	volatile uint32_t maxLines;  // Longest run() in scanlines, mode 1.
	volatile uint32_t wanted;    // Mode 2: netWanted was set.
	volatile uint32_t beacons;   // Mode 3: received from another console.
	volatile uint8_t peer[6]; uint8_t mac[6]; uint32_t rf[2]; // peer: its address. mac, rf: set by the frontend, for the radio's channel 1.
} TestProgram;
#define TP ((TestProgram*)TP_ADDR)
