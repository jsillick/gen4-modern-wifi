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
} G3Vars;

typedef struct
{
	uint32_t magic;
	uint32_t size;
	uint32_t linkMain1;      // Addresses of the functions.
	uint32_t getMultiplayerId;
	G3Vars vars;             // Filled in by g3Patch().
} G3ClientHeader;

// Returns whether it was one of the known games. Room is how much can be written behind rom.
bool g3Patch(uint8_t *rom, uint32_t room);
