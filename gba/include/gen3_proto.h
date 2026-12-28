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

// Connects the link cable of a GBA Pokemon game to another console over the network. Shared by the ARM11, the code that
// is added to the game (gen3/) and the tests for the PC.
//
// The games send up to one command of 8 halfwords per frame and player over the cable. Each transfer gives every console
// the commands of all players, so all of them see the same order. This does the same: Command number n of one console is
// always delivered together with number n of the other one. A console that has nothing to send fills its side with empty
// commands as soon as it hears from the other one, even while the game is busy. Pairs of 2 empty ones are skipped, which
// the games do too.
//
// Mailbox (tested on a New 2DS XL and a New 3DS XL):
//   Game to ARM11: KEYCNT, the ARM11 reads the mirror of it.
//   ARM11 to game: The ARM11 overrides the buttons, the game reads KEYINPUT (0 = set).
//   Both: 0-7: data, 8: strobe, 9: link
// The game starts with G3_ENTER and the ARM11 answers with G3_ENTERED. Then for each byte the game flips the strobe and
// the ARM11 answers with its own byte. The game sends a whole G3Request and then reads a G3Reply.

#include <stdint.h>
#include <stdbool.h>

#define G3_MASK       (0x3FFu)
#define G3_STROBE     (0x100u)
#define G3_LINK       (0x200u)
#define G3_ENTER      (0x2C3u)
#define G3_ENTERED    (0x23Cu)
#define G3_ENTER_RFU  (0x2A5u) // Instead of G3_ENTER, for the Wireless Adapter.

#define G3_WORDS      (8u)
#define G3_PLAYERS    (2u)
#define G3_SUM_START  (0x5Au)

enum // Requests.
{
	G3_OP_CLOSE = 1, // The game doesn't use the link.
	G3_OP_OPEN,      // It waits for the other player.
	G3_OP_START,     // Same, but the master wants to start.
	G3_OP_DATA
};

enum // Flags in the reply.
{
	G3_CONNECTED = 1u<<0,
	G3_DATA      = 1u<<1, // Has commands.
	G3_LOST      = 1u<<2, // The other console is gone.
	G3_FULL      = 1u<<3  // Too much data was waiting for the network.
};

// Only bytes and halfwords, so there is no padding.
typedef struct
{
	uint16_t cmd[G3_WORDS]; // For G3_OP_DATA.
	uint8_t op;
	uint8_t seq;            // Different for each request. The same one again returns the same reply.
	uint8_t reserved;
	uint8_t sum;            // Sum of all bytes before it, starting with G3_SUM_START.
} G3Request;

typedef struct
{
	uint16_t cmd[G3_PLAYERS][G3_WORDS];
	uint8_t flags;
	uint8_t id;             // Player number. 0 is the master.
	uint8_t players;
	uint8_t waiting;        // More commands that are ready.
	uint8_t reserved[3];
	uint8_t sum;
} G3Reply;

static inline uint8_t g3Sum(const void *const data, const uint32_t size)
{
	uint32_t sum = G3_SUM_START;
	for(uint32_t i = 0; i < size; i++) sum += ((const uint8_t*)data)[i];
	return (uint8_t)sum;
}

// Wireless Adapter (gen3_rfu.h). The size depends on the content:
//   Request: command, number, words, 4 bytes per word, sum
//   Reply:   result, words, 4 bytes per word, sum
// The number is different for each request. The same one again returns the same reply. The sum is like g3Sum().
#define RFU_MAX_WORDS        (28u)
#define RFU_REQUEST_SIZE(w)  (4u + (w) * 4u)
#define RFU_REPLY_SIZE(w)    (3u + (w) * 4u)

enum // Commands that the real one doesn't have.
{
	RFU_CMD_EVENT = 1, // Has something happened while the game waits? The result is the command of the adapter or 0.
	RFU_CMD_HELLO = 2  // Resets it.
};

enum // Results of all others.
{
	RFU_OK      = 0,
	RFU_REFUSED = 1
};

// After these commands the game waits for one from the adapter.
static inline bool rfuIsWait(const uint32_t command)
{
	return command == 0x25 || command == 0x27 || command == 0x35 || command == 0x37;
}
