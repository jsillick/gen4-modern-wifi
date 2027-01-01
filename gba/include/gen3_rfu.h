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

// Replaces the Wireless Adapter (RFU) of FireRed, LeafGreen and Emerald. The code in the game (gba/game) passes on the
// commands for the adapter, and this answers them and talks to the other consoles over the network.
//
// Each console sends its whole state again and again, so lost packets don't matter. A parent repeats its last data until all
// children have it. The real adapter does the same, but gives up sooner.
//
// The meaning of the commands is from pokeemerald (pret), gpSP (David Guillen Fandos) and gba-link-connection (afska).

#include "gen3_proto.h"

#define RFU_PACKET_MAGIC  (0x32523347u) // "G3R2"
#define RFU_SLOTS         (4u)          // Children of a parent.
#define RFU_PEERS         (8u)
#define RFU_GAME_WORDS    (6u)          // What the others see while searching: game and player.
#define RFU_PARENT_DATA   (88u)         // Per packet, in bytes.
#define RFU_CHILD_DATA    (16u)
#define RFU_QUEUE         (8u)          // Received packets that the game hasn't read yet. Must be a power of 2.
#define RFU_MAX_SEND      (8u)          // Packets of a child.
#define RFU_MAX_OUT       (16u)         // Of a parent. Must be a power of 2.
#define RFU_OUT_BYTES     (640u)        // How much of that goes in one packet for the network.
#define RFU_LOG_SIZE      (64u)         // Must be a power of 2.

enum { RFU_ST_IDLE = 0, RFU_ST_PARENT, RFU_ST_CONNECTING, RFU_ST_CHILD };

typedef struct
{
	uint16_t id;       // 0: Free.
	uint16_t session;
	uint32_t first;    // Number of the parent's data when it was connected. The child only gets newer data.
	uint32_t ack;      // Next data of the child that the parent needs.
} RfuPacketSlot;

typedef struct
{
	uint8_t size;
	uint8_t data[RFU_CHILD_DATA];
} RfuChildData;

// Little endian, like all consoles.
typedef struct
{
	uint32_t magic;
	uint32_t console;  // Random number of the sender.
	uint32_t num;      // Of this packet. Older ones are ignored.
	uint16_t id;       // Of the adapter.
	uint16_t session;  // Changes with each new connection or group.
	uint16_t parent;   // ID of the parent that a child wants or has.
	uint8_t state;
	uint8_t open;      // More children can connect.
	uint32_t seq;      // Number of the first data below.
	uint32_t ack;      // Child: number of the last data from the parent.
	RfuPacketSlot slots[RFU_SLOTS];
	uint32_t game[RFU_GAME_WORDS];
	uint8_t count;     // Of the data below.
	uint8_t left;      // The sender has ended this connection. This is only for the data that is still missing.
	uint8_t reserved[2];
	union
	{
		uint8_t parentData[RFU_OUT_BYTES]; // For each one its size and the bytes.
		RfuChildData childData[RFU_MAX_SEND];
	};
} RfuPacket;
#define RFU_PACKET_HEADER ((uint32_t)__builtin_offsetof(RfuPacket, parentData)) // The rest is only sent if it's used.

typedef struct
{
	uint32_t size;
	uint8_t data[RFU_PARENT_DATA];
} RfuParentData;

typedef struct
{
	bool known;
	uint32_t console, num, time;
	uint16_t id;
	uint8_t state, open, nextSlot;
	uint32_t game[RFU_GAME_WORDS];
} RfuPeer;

typedef struct
{
	uint16_t id;       // 0: Free.
	uint16_t session;
	uint32_t console, time;
	uint32_t first, acked;     // Of our data.
	uint32_t received, read;   // Of theirs.
	bool gone;                 // The child has left, but the game hasn't read everything yet.
	uint32_t goneTime;
	RfuChildData queue[RFU_QUEUE];
} RfuSlot;

// The last commands and events, to find out what went wrong.
typedef struct
{
	uint16_t time;     // In ms.
	uint8_t command;   // Or RFU_LOG_...
	uint8_t info;
} RfuLog;

enum
{
	RFU_LOG_EVENT   = 0xE0, // Plus the lower half of the event. Info: whether it had a word.
	RFU_LOG_DATA    = 0xD0, // Data from the parent has arrived. Info: number.
	RFU_LOG_REFUSED = 0xF0, // Info: command.
	RFU_LOG_BROKEN  = 0xB0, // The game gave up during an exchange. Info: number of bytes, plus 0x80 in our answer.
	RFU_LOG_MISSED  = 0xB2, // We haven't seen the end of an exchange before the next one started. Info: bytes.
	RFU_LOG_DAMAGED = 0xB1, // The sum of the game was wrong. Info: command.
	// Pauses of our code (game_link.c), written afterwards.
	RFU_LOG_POLL    = 0xA0, // We didn't look at the game. Info: length in units of 4 ms.
	RFU_LOG_LOOP    = 0xA1, // The Wi-Fi code didn't ask for packets. Same.
	RFU_LOG_FRAMES  = 0xA2, // Frames of AgbBg during the first one.
	RFU_LOG_DEBUG   = 0xA8, // 0xA8-0xAF: The bytes of RFU_CMD_DEBUG.
	RFU_LOG_STATE   = 0x90, // 0x90-0x99: Our side after 60 ms without the Wi-Fi code, see noteState().
	RFU_LOG_CALLERS = 0xC0  // 0xC0-0xC5: The last functions of the Wi-Fi code that were active in the first one, 2 for each address.
};

typedef struct
{
	uint32_t console, now;
	uint16_t id, session;
	uint8_t state;
	bool open;
	uint32_t idleTime;         // When it stopped.
	uint32_t game[RFU_GAME_WORDS];
	uint32_t maxChildren, timeoutMs;
	RfuPeer peers[RFU_PEERS];
	uint32_t firstPeer;        // To show all of them if there are too many.

	// Parent.
	RfuSlot slots[RFU_SLOTS];
	uint32_t seq;              // Number of the newest data.
	RfuParentData out[RFU_MAX_OUT];

	// Child.
	uint16_t parent, parentSession;
	uint32_t parentConsole, parentTime, connectTime;
	uint32_t slot;
	uint32_t received;         // Number of the last data of the parent.
	uint32_t queueIn, queueOut;
	RfuParentData queue[RFU_QUEUE];
	uint32_t readTime;
	uint32_t own, acked;
	RfuChildData sent[RFU_MAX_SEND];
	bool linkLost;             // Without the parent's intention.
	uint8_t lostSlots;

	bool waiting;              // The game waits for an event.
	bool partial;              // The last event said that not all children have the data.
	uint32_t waitTime;

	bool send;
	uint32_t sendTime, num;

	// Mailbox.
	uint8_t request[RFU_REQUEST_SIZE(RFU_MAX_WORDS)], reply[RFU_REPLY_SIZE(RFU_MAX_WORDS)];
	uint8_t lastRequest[RFU_REQUEST_SIZE(RFU_MAX_WORDS)];
	bool hasLast, damaged;

	RfuLog log[RFU_LOG_SIZE];
	uint32_t logCount;
	uint32_t logSent, logTime;

	// As child: The parent has left, but the game hasn't read everything yet.
	bool gone, goneComplete;
	uint32_t goneTime;

	// Another console has a game that only supports the cable.
	bool cableSeen;
	uint32_t cableTime;

	// After leaving a connection, until the others have everything.
	bool leaving;
	uint32_t leaveTime, leaveSent;
	RfuPacket farewell;
	uint32_t error[2];         // From the game, see RFU_CMD_ERROR.
	uint32_t errorTime;
	bool hasError;             // The log stops until this is reset.
} G3Rfu;

void rfuInit(G3Rfu *r, uint32_t console, uint32_t random);

// Another console has a game that only supports the cable. For some seconds the game doesn't find the Wireless Adapter then,
// so it uses the cable. Except if there is also one that uses the Wireless Adapter.
void rfuCableSeen(G3Rfu *r, uint32_t now);

// One command of the game with its parameters in words[]. Returns the number of words of the answer, or -1 if it's refused.
// Then words[0] is the reason.
int32_t rfuCommand(G3Rfu *r, uint32_t command, uint32_t *words, uint32_t num);
// While the game waits: Returns the command that the adapter sends or 0 if nothing has happened. *num is 0 or 1.
uint32_t rfuEvent(G3Rfu *r, uint32_t *word, uint32_t *num);
bool rfuHasEvent(const G3Rfu *r); // Whether rfuEvent() would return one.

// Byte number pos of an exchange. Returns our byte.
uint32_t rfuByte(G3Rfu *r, uint32_t pos, uint32_t in);
void rfuEnd(G3Rfu *r, uint32_t pos); // The game has ended it after so many bytes.

bool rfuIsDone(const G3Rfu *r, uint32_t pos); // Whether nothing can follow after so many bytes.

// Adds something to the log.
void rfuNote(G3Rfu *r, uint32_t now, uint32_t type, uint32_t info);

// For the network. The time is in ms. rfuSend() returns the size of the packet for the other consoles or 0.
uint32_t rfuSend(G3Rfu *r, uint32_t now, RfuPacket *p);

// The log for a computer in the same network (gba/pc/rfu_log.py), as a broadcast. Also returns the size or 0.
typedef struct
{
	uint32_t magic;
	uint32_t console, now;
	uint8_t state, hasError;
	uint16_t id;
	uint32_t error[2];
	uint32_t logCount;          // The last entry is number logCount - 1.
	RfuLog log[RFU_LOG_SIZE];   // Entry number n is at n % RFU_LOG_SIZE.
} RfuLogPacket;
uint32_t rfuSendLog(G3Rfu *r, uint32_t now, RfuLogPacket *p);
void rfuReceive(G3Rfu *r, uint32_t now, const RfuPacket *p, uint32_t size);
