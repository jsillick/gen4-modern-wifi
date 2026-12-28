/*
 *   This file is part of Luma3DS
 *   Copyright (C) 2016-2026 Aurora Wright, TuxSH
 *
 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.
 *
 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.
 *
 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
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
	G3Vars vars;             // Filled in by g3Patch().
} G3ClientHeader;

// Returns whether it was one of the known games. Room is how much can be written behind rom.
bool g3Patch(uint8_t *rom, uint32_t room);
