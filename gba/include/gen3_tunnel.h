// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Jake Sillick
#pragma once

#include "gen3_proto.h"
#include "gen3_rfu.h"

#define G3_QUEUE         (256u) // Commands per player. Must be a power of 2.
#define G3_MAX_SEND      (16u)  // Per packet.
#define G3_PACKET_MAGIC  (0x31543347u) // "G3T1"

// Little endian, like all consoles.
typedef struct
{
	uint32_t magic;
	uint32_t console;    // Random number of the sender. The lower one is the master.
	uint32_t session;    // Changes each time the game opens the link.
	uint32_t other;      // The session of the other console that this one is connected to.
	uint32_t ack;        // Next command that the sender needs.
	uint32_t first;      // Number of the first command below.
	uint32_t total;      // Commands of the sender so far.
	uint8_t state;       // G3_ST_...
	uint8_t count;
	uint16_t reserved;
	uint16_t cmd[G3_MAX_SEND][G3_WORDS];
} G3Packet;
#define G3_PACKET_HEADER (32u)

// Ruby and Sapphire broadcast this all the time. The other games use the Wireless Adapter instead of the cable if there is
// one, so it must look like it's not connected if the other console has one of these games. See rfuCableSeen().
#define G3_CABLE_MAGIC   (0x53523347u) // "G3RS"
typedef struct
{
	uint32_t magic;
	uint32_t console;
} G3CablePacket;

enum { G3_ST_CLOSED = 0, G3_ST_OPEN, G3_ST_CONNECTED };

typedef struct
{
	uint32_t console, session;
	uint32_t state;
	uint32_t paired;       // Session of the other console. 0: Never connected.
	uint32_t now;          // In ms.
	uint32_t closeTime;

	bool known;            // Heard from another console.
	uint32_t otherConsole, otherSession, otherState, otherTime;

	uint32_t own;          // Number of our commands so far.
	uint32_t theirs;       // Same for the received ones.
	uint32_t delivered;
	uint32_t acked;        // Of our commands.
	bool gone, full;       // The other console closed the link.
	uint32_t goneTime;
	uint16_t queue[2][G3_QUEUE][G3_WORDS]; // Ours, theirs.

	bool cableOnly;        // The game doesn't support the Wireless Adapter. Set this after g3Init().
	uint32_t cableTime;    // When we have sent the last G3CablePacket.

	bool send;             // There is something new for the other console.
	uint32_t sendTime;

	// Mailbox.
	uint32_t pos, out;
	bool linked;
	bool isRfu;            // This exchange is for the Wireless Adapter.
	bool isEvent;          // Only the question for an event.
	uint32_t lastByte;     // KEYCNT of the last byte.
	uint32_t last, same;   // KEYCNT and how often it was the same.
	uint8_t incoming[sizeof(G3Request)];
	G3Request request;
	G3Reply reply;

	G3Rfu rfu;             // Works independently, only the mailbox is the same.
} G3Tunnel;

void g3Init(G3Tunnel *t, uint32_t random1, uint32_t random2);

// For each request of the game. g3Step() calls it.
void g3Game(G3Tunnel *t, const G3Request *request, G3Reply *reply);

// Call this all the time with the current KEYCNT. Returns whether to override the buttons with *pressed.
bool g3Step(G3Tunnel *t, uint32_t keycnt, uint32_t *pressed);

// For the network. The time is in ms. g3Send() returns the size of the packet for the other console or 0.
uint32_t g3Send(G3Tunnel *t, uint32_t now, G3Packet *p);
void g3Receive(G3Tunnel *t, uint32_t now, const G3Packet *p, uint32_t size);
