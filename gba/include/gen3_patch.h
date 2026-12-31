// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Jake Sillick
#pragma once

// Code for the game (see client.c) and where it goes.

#include <stdint.h>
#include <stdbool.h>

#define G3_CLIENT_MAGIC  (0x43334731u) // "1G3C"
#define G3_CLIENT_ADDR   (0x09FF0000u) // Behind the 16 MiB of the game.

typedef struct
{
	uint32_t link;           // struct Link gLink.
	uint32_t id;             // A byte that nothing else uses after the changes. For GetMultiplayerId().
	uint32_t lastSend;       // u8 gLastSendQueueCount.
	uint32_t lastReceive;    // u8 gLastRecvQueueCount.
	uint32_t wordsFirst;     // Ruby and Sapphire: recvCmds[word][player] instead of [player][word].
	uint32_t rfuStatus;      // struct STWIStatus *gSTWIStatus. For the Wireless Adapter, 0 without support.
	uint32_t rfuNumber;      // A byte of gRfuSIO32Id, which nothing else uses after the changes.
	uint32_t rfuGame;        // struct RfuManager gRfu.
	uint32_t rfuError;       // struct LinkErrorBuffer sLinkErrorBuffer.
	uint32_t rfuQueue;       // recvQueue.count in gRfu.
	uint32_t rfuSendCount;   // childSendCount in gRfu.
} G3Vars;

typedef struct
{
	uint32_t magic;
	uint32_t size;
	uint32_t linkMain1;      // Addresses of the functions.
	uint32_t getMultiplayerId;
	uint32_t rfuCheckId;
	uint32_t rfuStartCommand;
	uint32_t rfuTimer;
	uint32_t rfuSetError;
	G3Vars vars;             // Filled in by g3Patch().
} G3ClientHeader;
_Static_assert(sizeof(G3Vars) == 44 && sizeof(G3ClientHeader) == 76, "Change start.s, too.");

// Returns whether it was one of the known games. Room is how much can be written behind rom.
bool g3Patch(uint8_t *rom, uint32_t room);
bool g3IsCableOnly(const uint8_t *rom); // Afterwards: Whether it doesn't use the Wireless Adapter.
