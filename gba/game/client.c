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

// Runs inside of the game and replaces the part of its link code that uses the cable.
//
// The games keep everything about the cable in gLink, which is the same in all of them. LinkMain1() is called once per
// frame by the main loop: It gets one command to send and returns one for each player and the state of the link. This
// does the same but exchanges them with the ARM11 instead of using queues that the interrupts empty and fill.

#include <stdint.h>
#include <stdbool.h>
#include "../include/gen3_proto.h"
#include "../include/gen3_patch.h"

#define REG_KEYINPUT  (*(volatile uint16_t*)0x4000130)
#define REG_KEYCNT    (*(volatile uint16_t*)0x4000132)
#define REG_VCOUNT    (*(volatile uint16_t*)0x4000006)
#define REG_TM3_COUNT (*(volatile uint16_t*)0x400010C)
#define REG_TM3_CNT   (*(volatile uint16_t*)0x400010E)
#define REG_IE        (*(volatile uint16_t*)0x4000200)
#define REG_IF        (*(volatile uint16_t*)0x4000202)
#define REG_IME       (*(volatile uint16_t*)0x4000208)

#define IRQ_TM3       (0x40u)
#define TM3_START     (0xC1u) // Counts every 64 cycles, with interrupt.
#define TM3_TICKS     (G3_WINDOW_US * 16777u / 64000u)

#define TIMEOUT_LINES (228u * 6) // For one byte, in lines of the display. About 100 ms.
#define TRIES         (4u)
#define RELEASE_LINES (120u)       // About 7.6 ms. The ARM11 can pause for 5 ms.

enum { START0 = 0, START1, HANDSHAKE, INIT_TIMER, ESTABLISHED }; // Of the game.

typedef struct
{
	uint8_t isMaster; // 0 or 8.
	uint8_t state;
	uint8_t localId;
	uint8_t playerCount;
	uint16_t handshakeBuffer[4];
	uint8_t receivedNothing;
	uint8_t serialIntrCounter;
	uint8_t handshakeAsMaster;
	uint8_t field_F;
	uint8_t hardwareError;
	uint8_t badChecksum;
	uint8_t queueFull;
	uint8_t lag;
	uint16_t checksum;
	uint8_t sendCmdIndex; // We use it for G3Request.seq.
	uint8_t recvCmdIndex;
	uint16_t sendData[8][50];
	uint8_t sendPos, sendCount;
	uint16_t padding1; // Their compiler aligns all structs to 4 bytes.
	uint16_t recvData[4][8][50];
	uint8_t recvPos, recvCount;
	uint16_t padding2;
} Link;
_Static_assert(sizeof(Link) == 0xFC0, "Wrong size.");

extern const G3ClientHeader g_header; // See start.s

static uint32_t readInput(void)
{
	while(1)
	{
		// The other side can write while we read. Only use values that are stable.
		const uint32_t in = REG_KEYINPUT;
		if(REG_KEYINPUT == in) return ~in & G3_MASK;
	}
}

// Returns the value or -1.
static int32_t waitFor(const uint32_t mask, const uint32_t wanted)
{
	uint32_t line = REG_VCOUNT, lines = 0;
	while(1)
	{
		const uint32_t in = readInput();
		if((in & mask) == wanted) return in;

		const uint32_t now = REG_VCOUNT;
		if(now != line && ++lines >= TIMEOUT_LINES) return -1;
		line = now;
	}
}

// Ends the exchange and waits until the ARM11 doesn't override the buttons anymore. Otherwise the game would read our data
// as buttons. The time only runs out if the player holds exactly the buttons that look like it.
static void release(const uint32_t last)
{
	REG_KEYCNT = 0;
	uint32_t line = REG_VCOUNT, lines = 0;
	while((last & G3_LINK) && readInput() == last && lines < RELEASE_LINES)
	{
		const uint32_t now = REG_VCOUNT;
		if(now != line) lines++;
		line = now;
	}
}

static bool tryExchange(const G3Request *const request, G3Reply *const reply)
{
	bool ok = false;
	uint32_t strobe = 0; // G3_ENTERED doesn't have it.
	REG_KEYCNT = G3_ENTER;
	if(waitFor(G3_MASK, G3_ENTERED) >= 0)
	{
		ok = true;
		for(uint32_t i = 0; i < sizeof(*request) + sizeof(*reply) && ok; i++)
		{
			const uint32_t out = (i < sizeof(*request) ? ((const uint8_t*)request)[i] : 0);
			strobe ^= G3_STROBE;
			REG_KEYCNT = G3_LINK | strobe | out;
			const int32_t in = waitFor(G3_LINK | G3_STROBE, G3_LINK | strobe);
			if(in < 0) ok = false;
			else if(i >= sizeof(*request)) ((uint8_t*)reply)[i - sizeof(*request)] = (uint8_t)in;
		}
	}
	release(readInput());
	return ok && g3Sum(reply, sizeof(*reply) - 1) == reply->sum;
}

static bool exchange(Link *const l, const uint32_t op, const uint16_t *const cmd, const uint32_t tries, G3Reply *const reply)
{
	G3Request request;
	for(uint32_t i = 0; i < G3_WORDS; i++) request.cmd[i] = (cmd != 0 ? cmd[i] : 0);
	request.op       = (uint8_t)op;
	request.seq      = ++l->sendCmdIndex;
	request.reserved = 0;
	request.sum      = g3Sum(&request, sizeof(request) - 1);

	for(uint32_t i = 0; i < tries; i++)
	{
		if(i != 0)
		{
			// Let the ARM11 see that the last try has ended.
			const uint32_t line = REG_VCOUNT;
			while(((REG_VCOUNT + 228 - line) % 228) < 4);
		}
		if(tryExchange(&request, reply)) return true;
	}
	return false;
}

static void clear(Link *const l)
{
	for(uint32_t i = 0; i < sizeof(*l) / 2; i++) ((volatile uint16_t*)l)[i] = 0;
}

uint32_t linkMain1(uint8_t *const advance, uint16_t *const sendCmd, uint16_t *const recvCmds)
{
	const G3Vars *const vars = &g_header.vars;
	Link *const l = (Link*)vars->link;
	G3Reply reply;

	switch(l->state)
	{
		case START0:
			clear(l);
			exchange(l, G3_OP_CLOSE, 0, 1, &reply); // Doesn't matter if this fails.
			l->state = START1;
			break;
		case START1:
			if(*advance == 1)
			{
				clear(l);
				*(volatile uint8_t*)vars->lastSend    = 0;
				*(volatile uint8_t*)vars->lastReceive = 0;
				*(volatile uint8_t*)vars->id          = 0;
				l->state = HANDSHAKE;
			}
			break;
		case HANDSHAKE:
			if(*advance == 2) l->state = START0;
			else
			{
				// If the ARM11 doesn't answer, this looks like a cable without another player.
				const bool ok = exchange(l, *advance == 1 && l->isMaster ? G3_OP_START : G3_OP_OPEN, 0, 1, &reply);
				l->playerCount = (ok ? reply.players : 1);
				l->localId     = (ok ? reply.id : 0);
				l->isMaster    = (l->localId == 0 ? 8 : 0);
				l->field_F     = (l->playerCount > 1);
				*(volatile uint8_t*)vars->id = l->localId;
				if(ok && (reply.flags & G3_CONNECTED)) l->state = ESTABLISHED;
			}
			break;
		case ESTABLISHED:
		{
			const bool ok = exchange(l, G3_OP_DATA, sendCmd, TRIES, &reply);
			for(uint32_t i = 0; i < G3_WORDS; i++) sendCmd[i] = 0;

			const bool data = ok && (reply.flags & G3_DATA);
			for(uint32_t player = 0; player < l->playerCount; player++)
			{
				for(uint32_t i = 0; i < G3_WORDS; i++)
				{
					const uint32_t pos = (vars->wordsFirst ? i * 4 + player : player * G3_WORDS + i);
					recvCmds[pos] = (data ? reply.cmd[player][i] : 0);
				}
			}
			l->receivedNothing = !data;
			l->recvCount       = (ok ? reply.waiting : 0);
			*(volatile uint8_t*)vars->lastReceive = l->recvCount;
			if(!ok || (reply.flags & G3_LOST)) l->hardwareError = 1;
			if(ok && (reply.flags & G3_FULL)) l->queueFull = 1;
			break;
		}
	}
	*advance = 0;

	uint32_t status = l->localId | (uint32_t)l->playerCount<<2 | (l->isMaster ? 0x20 : 0);
	if(l->state == ESTABLISHED) status |= 0x40;
	status |= (uint32_t)l->receivedNothing<<8 | (uint32_t)l->field_F<<9;
	status |= (uint32_t)l->hardwareError<<12 | (uint32_t)l->queueFull<<14;
	return status;
}

// Called in the interrupt handler. The games only use timer 3 for the cable, so it's free.
void radioWindow(void)
{
	const uint16_t ime = REG_IME, ie = REG_IE, keycnt = REG_KEYCNT;
	REG_IME       = 0; // It still wakes up.
	REG_TM3_CNT   = 0;
	REG_TM3_COUNT = 0x10000u - TM3_TICKS;
	REG_IF        = IRQ_TM3;
	REG_IE        = IRQ_TM3;
	REG_TM3_CNT   = TM3_START;
	REG_KEYCNT    = G3_WINDOW;
	do __asm__ volatile("swi 2" : : : "r0", "r1", "r2", "r3", "memory"); while((REG_IF & IRQ_TM3) == 0); // Halt.
	REG_KEYCNT    = keycnt;
	REG_TM3_CNT   = 0;
	REG_IF        = IRQ_TM3;
	REG_IE        = ie;
	REG_IME       = ime;
}

uint32_t getMultiplayerId(void)
{
	return *(volatile uint8_t*)g_header.vars.id;
}
