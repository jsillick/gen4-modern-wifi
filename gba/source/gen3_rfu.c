/*
*   This file is part of Luma3DS
*   Copyright (C) 2016-2021 Aurora Wright, TuxSH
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
*
*   Additional Terms 7.b and 7.c of GPLv3 apply to this file:
*       * Requiring preservation of specified reasonable legal notices or
*         author attributions in that material or in the Appropriate Legal
*         Notices displayed by works containing it.
*       * Prohibiting misrepresentation of the origin of that material,
*         or requiring that modified versions of such material be marked in
*         reasonable ways as different from the original version.
*/

// See gen3_rfu.h. This has no dependencies, so it also runs in the tests for the PC.

#include "gen3_rfu.h"

#define KEEP_MS       (50u)    // Otherwise, while it's in use.
#define RESEND_MS     (12u)    // If somebody still needs data.
#define AFTER_MS      (1000u)  // How long the others still hear from it afterwards.
#define FRESH_MS      (400u)   // How long another parent can be found after its last packet.
#define LOST_MS       (3000u)
#define CABLE_MS      (5000u)  // How long another console with a game for the cable stays visible.
#define LEAVE_MS      (400u)   // How long to send missing data after leaving a connection.
#define GONE_MS       (500u)   // Time for the game to read everything after the other side has left.
#define DRAIN_MS      (250u)   // Its last data has arrived. The game can have several frames of it in its queue, and then leaves on its own.
#define CONNECT_MS    (600u)
#define PACE_MS       (10u)    // The game needs some time between data. Normally it gets one per frame.
#define RETRY_MS      (100u)   // Then the game hears which children don't have the data yet. It continues after that.
#define FRAME_US      (16743u)

enum // Commands.
{
	CMD_RESET = 0x10, CMD_LINK_STATUS, CMD_VERSION, CMD_SYSTEM_STATUS, CMD_SLOT_STATUS, CMD_CONFIG_STATUS,
	CMD_GAME_CONFIG, CMD_SYSTEM_CONFIG,
	CMD_SC_START = 0x19, CMD_SC_POLL, CMD_SC_END, // Search for children.
	CMD_SP_START, CMD_SP_POLL, CMD_SP_END,        // Search for parents.
	CMD_CP_START, CMD_CP_POLL, CMD_CP_END,        // Connect to a parent.
	CMD_SEND = 0x24, CMD_SEND_WAIT, CMD_RECEIVE, CMD_WAIT,
	CMD_DISCONNECT = 0x30,
	CMD_CPR_START = 0x32, CMD_CPR_POLL, CMD_CPR_END, // Connect again.
	CMD_RESUME_WAIT = 0x37,
	CMD_STOP = 0x3D
};

enum { EV_TIMEOUT = 0x27, EV_DATA = 0x28, EV_DISCONNECTED = 0x29 };

static void copy(void *const dst, const void *const src, const uint32_t size)
{
	for(uint32_t i = 0; i < size; i++) ((uint8_t *)dst)[i] = ((const uint8_t *)src)[i];
}

static void clear(void *const dst, const uint32_t size)
{
	for(uint32_t i = 0; i < size; i++) ((uint8_t *)dst)[i] = 0;
}

static void addLog(G3Rfu *const r, const uint32_t command, const uint32_t info)
{
	if(r->hasError) return;
	r->log[r->logCount++ % RFU_LOG_SIZE] = (RfuLog){(uint16_t)r->now, (uint8_t)command, (uint8_t)info};
}

static void buildPacket(G3Rfu *r, RfuPacket *p);
static uint32_t firstOut(const G3Rfu *r);

// The game leaves a connection. It only sees its own side, so the others may still need data.
static void leave(G3Rfu *const r)
{
	const bool missing = (r->state == RFU_ST_PARENT ? firstOut(r) != r->seq : r->state == RFU_ST_CHILD && !r->gone && r->own != r->acked);
	if(!missing) return;
	buildPacket(r, &r->farewell);
	r->farewell.left = 1;
	r->farewell.open = 0;
	r->leaving   = true;
	r->leaveTime = r->now;
	r->leaveSent = r->now - RESEND_MS;
}

static void setIdle(G3Rfu *const r)
{
	if(r->state == RFU_ST_IDLE) return;
	r->gone = false;
	r->state    = RFU_ST_IDLE;
	r->open     = false;
	r->idleTime = r->now;
	r->send     = true;
	for(uint32_t i = 0; i < RFU_SLOTS; i++) r->slots[i].id = 0;
}

static void reset(G3Rfu *const r)
{
	leave(r);
	setIdle(r);
	clear(r->game, sizeof(r->game));
	r->maxChildren = RFU_SLOTS;
	r->timeoutMs   = 0;
	r->waiting     = false;
	r->partial     = false;
	r->lostSlots   = 0;
}

void rfuInit(G3Rfu *const r, const uint32_t console, const uint32_t random)
{
	clear(r, sizeof(*r));
	r->console = console;
	r->id      = (uint16_t)(random>>16 ^ console);
	if(r->id == 0) r->id = 1;
	r->session = (uint16_t)random;
	r->idleTime = 0u - AFTER_MS;
	reset(r);
}

void rfuCableSeen(G3Rfu *const r, const uint32_t now)
{
	r->cableSeen = true;
	r->cableTime = now;
}

static bool useCable(const G3Rfu *const r)
{
	if(!r->cableSeen || r->now - r->cableTime > CABLE_MS) return false;
	for(uint32_t i = 0; i < RFU_PEERS; i++)
	{
		const RfuPeer *const p = &r->peers[i];
		if(p->known && p->state != RFU_ST_IDLE && r->now - p->time < LOST_MS) return false;
	}
	return true;
}

static void removeChild(G3Rfu *const r, const uint32_t slot)
{
	r->slots[slot].id = 0;
	r->send = true;
}

static void loseParent(G3Rfu *const r, const bool linkLost)
{
	r->lostSlots = 1u<<r->slot;
	r->linkLost  = linkLost;
	setIdle(r);
}

static uint32_t freeSlot(const G3Rfu *const r)
{
	for(uint32_t i = 0; i < r->maxChildren; i++) if(r->slots[i].id == 0) return i;
	return 0xFF;
}

static uint32_t childMask(const G3Rfu *const r)
{
	uint32_t mask = 0;
	for(uint32_t i = 0; i < RFU_SLOTS; i++) if(r->slots[i].id != 0) mask |= 1u<<i;
	return mask;
}

// The game stops until all children have its data and runs one frame each time. The real adapter needs less than a frame
// for that, but here it takes several, and sometimes much more. So it can be this many ahead. The queues keep everything
// in order.
#define AHEAD         (7u)

static uint32_t readyMask(const G3Rfu *const r)
{
	uint32_t mask = 0;
	for(uint32_t i = 0; i < RFU_SLOTS; i++) if(r->slots[i].id != 0 && (r->slots[i].gone || r->seq - r->slots[i].acked <= AHEAD)) mask |= 1u<<i;
	return mask;
}

// Of the last data.
static uint32_t ackMask(const G3Rfu *const r)
{
	uint32_t mask = 0;
	for(uint32_t i = 0; i < RFU_SLOTS; i++) if(r->slots[i].id != 0 && (r->slots[i].gone || r->slots[i].acked == r->seq)) mask |= 1u<<i;
	return mask;
}

static uint32_t listChildren(const G3Rfu *const r, uint32_t *const words)
{
	uint32_t num = 0;
	for(uint32_t i = 0; i < RFU_SLOTS; i++) if(r->slots[i].id != 0) words[num++] = r->slots[i].id | i<<16;
	return num;
}

static uint32_t listParents(G3Rfu *const r, uint32_t *words)
{
	uint32_t num = 0, last = r->firstPeer;
	for(uint32_t i = 0; i < RFU_PEERS && num < 4; i++)
	{
		const uint32_t index = (r->firstPeer + i) % RFU_PEERS;
		const RfuPeer *const p = &r->peers[index];
		last = index + 1;
		if(!p->known || p->state != RFU_ST_PARENT || r->now - p->time > FRESH_MS) continue;
		*words++ = p->id | (uint32_t)(p->open ? p->nextSlot : 0xFFu)<<16;
		for(uint32_t j = 0; j < RFU_GAME_WORDS; j++) *words++ = p->game[j];
		num++;
	}
	if(num == 4) r->firstPeer = last % RFU_PEERS;
	return num * (1 + RFU_GAME_WORDS);
}

static uint32_t connectStatus(const G3Rfu *const r)
{
	if(r->state == RFU_ST_CHILD) return r->id | r->slot<<16;
	return (r->state == RFU_ST_CONNECTING ? 1u : 2u)<<24;
}

// All children have the data up to this number.
static uint32_t firstOut(const G3Rfu *const r)
{
	uint32_t first = r->seq;
	for(uint32_t i = 0; i < RFU_SLOTS; i++) if(r->slots[i].id != 0 && !r->slots[i].gone && (int32_t)(r->slots[i].acked - first) < 0) first = r->slots[i].acked;
	return first;
}

// Returns false if there is no connection.
static void sendData(G3Rfu *const r, const uint32_t *const words, const uint32_t num, const bool wait)
{
	const uint32_t room = (num != 0 ? (num - 1) * 4 : 0);
	if(r->state == RFU_ST_PARENT)
	{
		uint32_t size = (num != 0 ? words[0] & 0x7Fu : 0);
		if(size == 0) return;
		// Without the event the games don't wait until the last one has arrived. They repeat this data if it's lost, so
		// keep space for the other one.
		const uint32_t waiting = r->seq - firstOut(r);
		if(waiting >= RFU_MAX_OUT - (wait ? 0 : 1)) return;
		RfuParentData *const d = &r->out[++r->seq % RFU_MAX_OUT];
		if(room == 0)
		{
			// Only the size: With nothing to send the games do this regularly, so the children get an event and can send.
			d->size    = 1;
			d->data[0] = 0xFF;
		}
		else
		{
			if(size > room) size = room;
			if(size > RFU_PARENT_DATA) size = RFU_PARENT_DATA;
			d->size = size;
			copy(d->data, &words[1], size);
		}
	}
	else if(r->state == RFU_ST_CHILD)
	{
		uint32_t size = (num != 0 ? words[0]>>(8 + r->slot * 5) & 0x1Fu : 0);
		if(size > room) size = room;
		if(size == 0) return;
		if(size > RFU_CHILD_DATA) size = RFU_CHILD_DATA;
		if(r->own - r->acked == RFU_MAX_SEND) r->own--; // Replaces the newest one.
		RfuChildData *const d = &r->sent[r->own++ % RFU_MAX_SEND];
		d->size = (uint8_t)size;
		copy(d->data, &words[1], size);
	}
	else return;
	r->send = true;
}

// The game sends this when it has nothing to say: 14 zeros in the frame of the library. NI frames look different.
static bool isEmpty(const RfuChildData *const d)
{
	if(d->size != RFU_CHILD_DATA || d->data[0] != 14 || d->data[1] != 4u<<2) return false;
	for(uint32_t i = 2; i < RFU_CHILD_DATA; i++) if(d->data[i] != 0) return false;
	return true;
}

static uint32_t receiveData(G3Rfu *const r, uint32_t *const words)
{
	uint8_t *out = (uint8_t *)&words[1];
	words[0] = 0;
	uint32_t total = 0;
	if(r->state == RFU_ST_PARENT)
	{
		clear(out, RFU_SLOTS * RFU_CHILD_DATA);
		// The game doesn't look at the answers if not all children have its data. They would be lost and it would stop
		// with an error because of the missing numbers. So it gets them when the data has arrived.
		if(r->partial) return 1;
		for(uint32_t i = 0; i < RFU_SLOTS; i++)
		{
			RfuSlot *const s = &r->slots[i];
			if(s->id == 0 || s->read == s->received) continue;
			// The game reads one per frame and gets one per frame. So after a pause of the Wi-Fi connection everything would
			// stay late forever, and the players notice that. Without the empty ones it catches up.
			while(s->received - s->read > 1 && isEmpty(&s->queue[s->read % RFU_QUEUE])) s->read++;
			const RfuChildData *const d = &s->queue[s->read++ % RFU_QUEUE];
			copy(&out[total], d->data, d->size);
			total += d->size;
			words[0] |= (uint32_t)d->size<<(8 + i * 5);
		}
	}
	else if(r->state == RFU_ST_CHILD && r->queueOut != r->queueIn)
	{
		const RfuParentData *const d = &r->queue[r->queueOut++ % RFU_QUEUE];
		total = d->size;
		clear(out, (total + 3) & ~3u);
		copy(out, d->data, total);
		words[0] = total;
		r->readTime = r->now;
		r->send = true; // There is room again.
	}
	return 1 + (total + 3) / 4;
}

static int32_t refuse(uint32_t *const words)
{
	words[0] = 1;
	return -1;
}

int32_t rfuCommand(G3Rfu *const r, const uint32_t command, uint32_t *const words, const uint32_t num)
{
	r->waiting = false;
	switch(command)
	{
		case RFU_CMD_HELLO:
			reset(r);
			return (useCable(r) ? refuse(words) : 0);
		case CMD_RESET:
		case CMD_STOP:
			reset(r);
			return 0;
		case CMD_LINK_STATUS: // One byte per slot.
		{
			const uint32_t mask = (r->state == RFU_ST_PARENT ? childMask(r) : (r->state == RFU_ST_CHILD ? 1u<<r->slot : 0));
			words[0] = 0;
			for(uint32_t i = 0; i < RFU_SLOTS; i++) if(mask & 1u<<i) words[0] |= 0xFFu<<(i * 8);
			return 1;
		}
		case CMD_VERSION:
			words[0] = 0x00830117;
			return 1;
		case CMD_SYSTEM_STATUS:
			words[0] = 0;
			if(r->state == RFU_ST_PARENT)     words[0] = r->id | 1u<<24;
			else if(r->state == RFU_ST_CHILD) words[0] = r->id | (1u<<r->slot)<<16 | 5u<<24;
			return 1;
		case CMD_SLOT_STATUS:
			words[0] = 0;
			if(r->state == RFU_ST_PARENT) words[0] = listChildren(r, &words[1]);
			return 1 + (int32_t)words[0];
		case CMD_GAME_CONFIG:
			if(num != RFU_GAME_WORDS) return refuse(words);
			copy(r->game, words, sizeof(r->game));
			r->send = true;
			return 0;
		case CMD_SYSTEM_CONFIG:
			if(num != 1) return refuse(words);
			r->timeoutMs   = (words[0] & 0xFFu) * FRAME_US / 1000;
			r->maxChildren = RFU_SLOTS - (words[0]>>16 & 3u);
			return 0;

		case CMD_SC_START:
			if(r->state == RFU_ST_CHILD || r->state == RFU_ST_CONNECTING) return refuse(words);
			if(r->state == RFU_ST_IDLE)
			{
				r->state     = RFU_ST_PARENT;
				r->lostSlots = 0;
				r->session++;
			}
			r->open = true;
			r->send = true;
			return 0;
		case CMD_SC_POLL:
		case CMD_SC_END:
		{
			if(r->state != RFU_ST_PARENT) return refuse(words);
			const uint32_t children = listChildren(r, words);
			if(command == CMD_SC_END)
			{
				r->open = false;
				r->send = true;
				if(children == 0) setIdle(r);
			}
			return (int32_t)children;
		}

		case CMD_SP_START:
			return 0;
		case CMD_SP_POLL:
		case CMD_SP_END:
			return (int32_t)listParents(r, words);

		case CMD_CP_START:
			if(num != 1 || r->state == RFU_ST_PARENT || r->state == RFU_ST_CHILD) return refuse(words);
			r->state       = RFU_ST_CONNECTING;
			r->parent      = (uint16_t)words[0];
			r->connectTime = r->now;
			r->lostSlots   = 0;
			r->session++;
			r->send = true;
			return 0;
		case CMD_CP_POLL:
		case CMD_CP_END:
			if(r->state == RFU_ST_PARENT) return refuse(words);
			if(r->state == RFU_ST_CONNECTING && (command == CMD_CP_END || r->now - r->connectTime > CONNECT_MS)) setIdle(r);
			words[0] = connectStatus(r);
			return 1;

		// The connection can end between two commands of the game. A refused command would stop it with a communication
		// error. Without it the game gets no data and then the event that the connection has ended, which it can handle.
		case CMD_SEND:
		case CMD_SEND_WAIT:
			r->partial = false;
			sendData(r, words, num, command == CMD_SEND_WAIT);
			break;
		case CMD_WAIT:
		case CMD_RESUME_WAIT:
			break;
		case CMD_RECEIVE:
			return (int32_t)receiveData(r, words);

		case CMD_DISCONNECT:
			if(num != 1) return refuse(words);
			if(r->state == RFU_ST_PARENT)
			{
				if((childMask(r) & ~words[0]) == 0) leave(r);
				for(uint32_t i = 0; i < RFU_SLOTS; i++) if((words[0]>>i & 1u) && r->slots[i].id != 0) removeChild(r, i);
				if(!r->open && childMask(r) == 0) setIdle(r);
			}
			else
			{
				leave(r);
				setIdle(r);
			}
			return 0;

		case CMD_CPR_START: // The games don't use this.
			return 0;
		case CMD_CPR_POLL:
		case CMD_CPR_END:
			words[0] = 1; // Failed.
			return 1;
		default:
			return 0;
	}

	if(rfuIsWait(command))
	{
		r->waiting  = true;
		r->waitTime = r->now;
	}
	return 0;
}

static uint32_t findEvent(const G3Rfu *const r, uint32_t *const word, uint32_t *const num)
{
	*num = 0;
	if(!r->waiting) return 0;

	const uint32_t waited = r->now - r->waitTime;
	if(r->state == RFU_ST_PARENT)
	{
		const uint32_t mask = childMask(r), acked = readyMask(r);
		if(acked == mask) return EV_DATA;
		if(waited < RETRY_MS) return 0;
		*word = acked;
		*num  = 1;
		return EV_DATA;
	}
	if(r->state == RFU_ST_CHILD)
	{
		// The game answers all data, so it has to wait until there is space for the answer.
		if(r->queueOut != r->queueIn && (r->gone || r->own - r->acked < RFU_MAX_SEND) && r->now - r->readTime >= PACE_MS) return EV_DATA;
		return (r->timeoutMs != 0 && waited >= r->timeoutMs ? EV_TIMEOUT : 0);
	}
	if(r->lostSlots == 0) return EV_DATA; // It was a parent and there are no children to wait for.
	*word = r->lostSlots | (r->linkLost ? 0x100u : 0);
	*num  = 1;
	return EV_DISCONNECTED;
}

bool rfuHasEvent(const G3Rfu *const r)
{
	uint32_t word, num;
	return findEvent(r, &word, &num) != 0;
}

uint32_t rfuEvent(G3Rfu *const r, uint32_t *const word, uint32_t *const num)
{
	const uint32_t event = findEvent(r, word, num);
	if(event != 0)
	{
		r->waiting = false;
		r->partial = (event == EV_DATA && *num != 0);
		addLog(r, RFU_LOG_EVENT + (event & 0xF), *num);
	}
	return event;
}

static bool isRepeated(const G3Rfu *const r, const uint32_t size)
{
	if(!r->hasLast) return false;
	for(uint32_t i = 0; i < size; i++) if(r->request[i] != r->lastRequest[i]) return false;
	return true;
}

static void handleRequest(G3Rfu *const r, const uint32_t size)
{
	const uint32_t num = r->request[2];
	r->damaged = g3Sum(r->request, size - 1) != r->request[size - 1];
	if(r->damaged || isRepeated(r, size)) return;
	copy(r->lastRequest, r->request, size);
	r->hasLast = true;

	uint32_t words[RFU_MAX_WORDS];
	copy(words, &r->request[3], num * 4);
	uint32_t result, replyNum = 0;
	if(r->request[0] == RFU_CMD_EVENT) result = rfuEvent(r, words, &replyNum);
	else if(r->request[0] == RFU_CMD_DEBUG)
	{
		for(uint32_t i = 0; i < 8 && num == 2; i++) addLog(r, RFU_LOG_DEBUG + i, words[i / 4]>>(i % 4 * 8));
		result = RFU_OK;
	}
	else if(r->request[0] == RFU_CMD_ERROR)
	{
		if(num == 2 && !r->hasError)
		{
			copy(r->error, words, sizeof(r->error));
			r->hasError  = true;
			r->errorTime = r->now;
		}
		result = RFU_OK;
	}
	else
	{
		const uint32_t size = words[0];
		const int32_t res = rfuCommand(r, r->request[0], words, num);
		if(res < 0) addLog(r, RFU_LOG_REFUSED, r->request[0]);
		else        addLog(r, r->request[0], r->request[0] == CMD_RECEIVE ? words[0] | words[0]>>8 : (num != 0 ? size | size>>8 : (uint32_t)res));
		result   = (res < 0 ? RFU_REFUSED : RFU_OK);
		replyNum = (res < 0 ? 1 : (uint32_t)res);
	}
	r->reply[0] = (uint8_t)result;
	r->reply[1] = (uint8_t)replyNum;
	copy(&r->reply[2], words, replyNum * 4);
	r->reply[2 + replyNum * 4] = g3Sum(r->reply, 2 + replyNum * 4);
}

uint32_t rfuByte(G3Rfu *const r, const uint32_t pos, const uint32_t in)
{
	if(pos < 3) r->request[pos] = (uint8_t)in;
	if(pos == 2 && r->request[2] > RFU_MAX_WORDS) r->request[2] = 0; // The sum is wrong then.
	if(pos < 3) return 0;

	const uint32_t size = RFU_REQUEST_SIZE(r->request[2]);
	if(pos < size)
	{
		r->request[pos] = (uint8_t)in;
		if(pos + 1 == size) handleRequest(r, size);
		return 0;
	}
	// With only zeros the sum is wrong, so the game tries again.
	return (!r->damaged && pos - size < RFU_REPLY_SIZE(r->reply[1]) ? r->reply[pos - size] : 0);
}

void rfuEnd(G3Rfu *const r, const uint32_t pos)
{
	const uint32_t size = RFU_REQUEST_SIZE(r->request[2]);
	if(pos < size) addLog(r, RFU_LOG_BROKEN, pos);
	else if(r->damaged) addLog(r, RFU_LOG_DAMAGED, r->request[0]);
	else if(pos < size + RFU_REPLY_SIZE(r->reply[1])) addLog(r, RFU_LOG_BROKEN, 0x80 | (pos - size));
}

bool rfuIsDone(const G3Rfu *const r, const uint32_t pos)
{
	const uint32_t size = RFU_REQUEST_SIZE(r->request[2]);
	return pos >= size + (r->damaged ? 3 : RFU_REPLY_SIZE(r->reply[1]));
}

void rfuNote(G3Rfu *const r, const uint32_t now, const uint32_t type, const uint32_t info)
{
	r->now = now;
	addLog(r, type, info);
}

static void checkTime(G3Rfu *const r)
{
	for(uint32_t i = 0; i < RFU_SLOTS; i++)
	{
		const RfuSlot *const s = &r->slots[i];
		if(s->id == 0) continue;
		const uint32_t gone = r->now - s->goneTime;
		if(s->gone ? (s->read == s->received && gone >= DRAIN_MS) || gone > GONE_MS : r->now - s->time > LOST_MS) removeChild(r, i);
	}
	if(r->state != RFU_ST_CHILD) return;
	if(r->gone)
	{
		const uint32_t gone = r->now - r->goneTime;
		if((r->goneComplete && r->queueIn == r->queueOut && r->now - r->readTime >= DRAIN_MS && gone >= DRAIN_MS) || gone > GONE_MS) loseParent(r, false);
	}
	else if(r->now - r->parentTime > LOST_MS) loseParent(r, true);
}

static bool needsResend(const G3Rfu *const r)
{
	if(r->state == RFU_ST_PARENT) return ackMask(r) != childMask(r);
	if(r->state == RFU_ST_CHILD)  return r->own != r->acked && !r->gone;
	return r->state == RFU_ST_CONNECTING;
}

static void buildPacket(G3Rfu *const r, RfuPacket *const p)
{
	clear(p, sizeof(*p));
	p->magic   = RFU_PACKET_MAGIC;
	p->console = r->console;
	p->num     = ++r->num;
	p->id      = r->id;
	p->session = r->session;
	p->state   = r->state;
	if(r->state == RFU_ST_PARENT)
	{
		p->open = r->open && freeSlot(r) != 0xFF;
		p->seq  = firstOut(r) + 1;
		uint32_t pos = 0;
		for(uint32_t num = p->seq; num != r->seq + 1; num++)
		{
			const RfuParentData *const d = &r->out[num % RFU_MAX_OUT];
			if(pos + 1 + d->size > RFU_OUT_BYTES) break;
			p->parentData[pos++] = (uint8_t)d->size;
			copy(&p->parentData[pos], d->data, d->size);
			pos += d->size;
			p->count++;
		}
		copy(p->game, r->game, sizeof(p->game));
		for(uint32_t i = 0; i < RFU_SLOTS; i++)
		{
			const RfuSlot *const s = &r->slots[i];
			if(s->id != 0) p->slots[i] = (RfuPacketSlot){s->id, s->session, s->first, s->received};
		}
	}
	else if(r->state != RFU_ST_IDLE)
	{
		p->parent = r->parent;
		if(r->state == RFU_ST_CHILD)
		{
			p->ack  = r->received;
			p->seq  = r->acked;
			p->count = (uint8_t)(r->own - r->acked);
			for(uint32_t i = 0; i < p->count; i++) p->childData[i] = r->sent[(r->acked + i) % RFU_MAX_SEND];
		}
	}
}

static uint32_t packetSize(const RfuPacket *const p)
{
	uint32_t size = 0;
	if(p->state == RFU_ST_PARENT) for(uint32_t i = 0; i < p->count; i++) size += 1 + p->parentData[size];
	else size = p->count * sizeof(RfuChildData);
	return (RFU_PACKET_HEADER + size + 3) & ~3u;
}

uint32_t rfuSend(G3Rfu *const r, const uint32_t now, RfuPacket *const p)
{
	r->now = now;
	checkTime(r);
	if(r->leaving && now - r->leaveTime > LEAVE_MS) r->leaving = false;
	if(r->leaving)
	{
		// Nothing else until then, because the others would forget this connection.
		if(now - r->leaveSent < RESEND_MS) return 0;
		r->leaveSent    = now;
		r->farewell.num = ++r->num;
		copy(p, &r->farewell, sizeof(*p));
		return packetSize(p);
	}
	if(r->state == RFU_ST_IDLE && now - r->idleTime >= AFTER_MS) r->send = false;
	else if(now - r->sendTime >= (needsResend(r) ? RESEND_MS : KEEP_MS)) r->send = true;
	if(!r->send) return 0;
	r->send     = false;
	r->sendTime = now;

	buildPacket(r, p);
	return packetSize(p);
}

// Returns false for old packets.
static bool updatePeer(G3Rfu *const r, const RfuPacket *const p)
{
	RfuPeer *peer = &r->peers[0];
	for(uint32_t i = 0; i < RFU_PEERS; i++)
	{
		RfuPeer *const cur = &r->peers[i];
		if(cur->known && cur->console == p->console)
		{
			peer = cur;
			break;
		}
		// Otherwise replace the oldest one.
		if(peer->known && (!cur->known || r->now - cur->time > r->now - peer->time)) peer = cur;
	}
	if(peer->known && peer->console == p->console && (int32_t)(p->num - peer->num) <= 0 && r->now - peer->time < LOST_MS) return false;

	peer->known   = true;
	peer->console = p->console;
	peer->num     = p->num;
	peer->time    = r->now;
	peer->id      = p->id;
	peer->state   = (p->left ? RFU_ST_IDLE : p->state);
	peer->open    = p->open;
	peer->nextSlot = 0;
	while(peer->nextSlot < RFU_SLOTS - 1 && p->slots[peer->nextSlot].id != 0) peer->nextSlot++;
	copy(peer->game, p->game, sizeof(peer->game));
	return true;
}

static void fromChild(G3Rfu *const r, const RfuPacket *const p)
{
	const bool forUs = p->parent == r->id && (p->state == RFU_ST_CONNECTING || p->state == RFU_ST_CHILD);
	uint32_t num = RFU_SLOTS;
	for(uint32_t i = 0; i < RFU_SLOTS; i++)
	{
		RfuSlot *const s = &r->slots[i];
		if(s->id == 0 || s->console != p->console) continue;
		if(forUs && s->session == p->session)
		{
			num = i;
			if(!p->left || s->gone) continue;
		}
		else if(forUs) { removeChild(r, i); continue; } // A new connection.
		else if(s->gone) continue;
		s->gone     = true;
		s->goneTime = r->now;
	}
	if(num == RFU_SLOTS)
	{
		num = freeSlot(r);
		if(!forUs || p->left || p->state != RFU_ST_CONNECTING || !r->open || num == 0xFF) return;
		RfuSlot *const s = &r->slots[num];
		clear(s, sizeof(*s));
		s->id      = p->id;
		s->session = p->session;
		s->console = p->console;
		s->first   = s->acked = r->seq;
		r->send    = true;
	}

	RfuSlot *const s = &r->slots[num];
	s->time = r->now;
	if(p->state != RFU_ST_CHILD) return;
	if((int32_t)(p->ack - s->acked) > 0 && (int32_t)(r->seq - p->ack) >= 0) s->acked = p->ack;
	for(uint32_t i = 0; i < p->count && i < RFU_MAX_SEND; i++)
	{
		if(p->seq + i != s->received) continue;
		if(s->received - s->read == RFU_QUEUE || p->childData[i].size > RFU_CHILD_DATA) break;
		s->queue[s->received++ % RFU_QUEUE] = p->childData[i];
	}
	if(p->count != 0) r->send = true; // So the child hears that we have it.
}

static void parentLeft(G3Rfu *const r, const bool complete)
{
	if(!r->gone) r->goneTime = r->now;
	r->gone = true;
	if(complete) r->goneComplete = true;
}

static void fromParent(G3Rfu *const r, const RfuPacket *const p)
{
	uint32_t num = 0;
	while(num < RFU_SLOTS && (p->state != RFU_ST_PARENT || p->slots[num].id != r->id || p->slots[num].session != r->session)) num++;
	if(r->state == RFU_ST_CONNECTING)
	{
		if(num == RFU_SLOTS || p->left) return; // Not yet.
		r->gone          = r->goneComplete = false;
		r->state         = RFU_ST_CHILD;
		r->slot          = num;
		r->parentSession = p->session;
		r->parentConsole = p->console;
		r->received      = p->slots[num].first;
		r->queueIn       = r->queueOut = 0;
		r->own           = r->acked = 0;
		r->send          = true;
	}
	else if(p->console != r->parentConsole) return;
	else if(num != r->slot || p->session != r->parentSession)
	{
		parentLeft(r, true); // Nothing more will come.
		return;
	}

	r->parentTime = r->now;
	const uint32_t ack = p->slots[num].ack;
	if((int32_t)(ack - r->acked) > 0 && (int32_t)(r->own - ack) >= 0) r->acked = ack;
	uint32_t pos = 0;
	for(uint32_t i = 0; i < p->count && pos < RFU_OUT_BYTES; i++)
	{
		const uint32_t size = p->parentData[pos++];
		if(size > RFU_PARENT_DATA || pos + size > RFU_OUT_BYTES) return;
		if(p->seq + i == r->received + 1 && r->queueIn - r->queueOut != RFU_QUEUE) // Without room the parent sends it again.
		{
			RfuParentData *const d = &r->queue[r->queueIn++ % RFU_QUEUE];
			d->size = size;
			copy(d->data, &p->parentData[pos], size);
			r->received++;
			addLog(r, RFU_LOG_DATA, r->received);
		}
		pos += size;
	}
	if(p->count != 0) r->send = true;
	if(p->left) parentLeft(r, r->received + 1 == p->seq + p->count);
}

void rfuReceive(G3Rfu *const r, const uint32_t now, const RfuPacket *const p, const uint32_t size)
{
	r->now = now;
	if(size < RFU_PACKET_HEADER || size > sizeof(*p) || p->magic != RFU_PACKET_MAGIC || p->console == r->console || !updatePeer(r, p)) return;

	if(r->leaving)
	{
		// Do they have everything?
		RfuPacket *const f = &r->farewell;
		if(f->state == RFU_ST_PARENT)
		{
			bool missing = false;
			for(uint32_t i = 0; i < RFU_SLOTS; i++)
			{
				RfuPacketSlot *const slot = &f->slots[i];
				if(slot->id == p->id && (p->state != RFU_ST_CHILD || p->parent != f->id || p->session != slot->session || p->ack + 1 == f->seq + f->count)) slot->id = 0;
				if(slot->id != 0) missing = true;
			}
			if(!missing) r->leaving = false;
		}
		else if(p->id == f->parent)
		{
			bool missing = false;
			for(uint32_t i = 0; i < RFU_SLOTS && p->state == RFU_ST_PARENT; i++)
				if(p->slots[i].id == f->id && p->slots[i].session == f->session && p->slots[i].ack != f->seq + f->count) missing = true;
			if(!missing) r->leaving = false;
		}
	}
	if(r->state == RFU_ST_PARENT) fromChild(r, p);
	else if((r->state == RFU_ST_CONNECTING && p->id == r->parent) || r->state == RFU_ST_CHILD) fromParent(r, p);
}

uint32_t rfuSendLog(G3Rfu *const r, const uint32_t now, RfuLogPacket *const p)
{
	if(r->logSent == r->logCount && r->errorTime == 0) return 0;
	if(now - r->logTime < (r->logSent == r->logCount ? 1000u : 60u)) return 0; // Broadcasts get lost, so send all of it several times.
	r->logTime = now;
	r->logSent = r->logCount;
	*p = (RfuLogPacket){PEER_LOG_MAGIC, r->console, now, r->state, r->hasError || r->errorTime != 0, r->id, {r->error[0], r->error[1]}, r->logCount, {{0}}};
	copy(p->log, r->log, sizeof(p->log));
	return sizeof(*p);
}
