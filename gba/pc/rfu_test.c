// SPDX-License-Identifier: GPL-3.0-or-later
// Up to 5 consoles that use the replaced Wireless Adapter like the Pokemon games, over a bad network. One is the parent.
// Everything must arrive once and in the right order.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../include/gen3_rfu.h"

#define MAX_CONSOLES (5u)
#define FRAMES       (1200u)
#define CHECK(c) do{ if(!(c)){ printf("FAILED line %d seed %u console %u time %u: %s\n", __LINE__, g_seed, g_cur, g_now, #c); exit(1); } }while(0)

typedef struct { uint32_t time, to, size; RfuPacket p; } Flying;
typedef struct
{
	G3Rfu rfu;
	uint32_t step, next, slot;
	uint16_t id;
	bool slave;
	uint32_t sent, got[RFU_SLOTS]; // Got: of each child or only [0] from the parent.
	bool unfinished;
	uint32_t seen;                 // Children.
	uint8_t number;
	uint32_t empty; // Only a size without data, sent or received.
} Console;

static Console g_con[MAX_CONSOLES];
static Flying g_net[4096];
static uint32_t g_flying, g_now, g_seed, g_cur, g_retries;

// The same numbers on all systems, unlike rand().
static uint32_t g_random;
static int next(void)
{
	g_random = g_random * 1664525u + 1013904223u;
	return (int)(g_random>>8);
}

static uint32_t* swap(Console *const c, const uint32_t cmd, const uint32_t *const words, const uint32_t num, uint32_t *const result, uint32_t *const replyNum)
{
	// Through the mailbox, sometimes again as if the game has not understood it.
	static uint32_t reply[RFU_MAX_WORDS];
	uint8_t req[RFU_REQUEST_SIZE(RFU_MAX_WORDS)] = {(uint8_t)cmd, ++c->number, (uint8_t)num}, rep[RFU_REPLY_SIZE(RFU_MAX_WORDS)];
	if(num != 0) memcpy(&req[3], words, num * 4);
	const uint32_t size = RFU_REQUEST_SIZE(num);
	req[size - 1] = g3Sum(req, size - 1);
	for(int tries = next() % 10 == 0 ? 2 : 1; tries > 0; tries--)
	{
		if(next() % 20 == 0)
		{
			// A damaged one before it.
			for(uint32_t i = 0; i < size; i++) rfuByte(&c->rfu, i, req[i] ^ (i == 1 ? 4 : 0));
			for(uint32_t i = 0; i < 3; i++) rep[i] = rfuByte(&c->rfu, size + i, 0);
			CHECK(g3Sum(rep, 2) != rep[2]);
		}
		for(uint32_t i = 0; i < size; i++) CHECK(rfuByte(&c->rfu, i, req[i]) == 0);
		rep[0] = rfuByte(&c->rfu, size, 0);
		rep[1] = rfuByte(&c->rfu, size + 1, 0);
		CHECK(rep[1] <= RFU_MAX_WORDS);
		for(uint32_t i = 2; i < RFU_REPLY_SIZE(rep[1]); i++) rep[i] = rfuByte(&c->rfu, size + i, 0);
		CHECK(g3Sum(rep, RFU_REPLY_SIZE(rep[1]) - 1) == rep[RFU_REPLY_SIZE(rep[1]) - 1]);
	}
	*result = rep[0];
	*replyNum = rep[1];
	memcpy(reply, &rep[2], rep[1] * 4);
	return reply;
}

static uint32_t* command(Console *const c, const uint32_t cmd, const uint32_t *const words, const uint32_t num, uint32_t *const replyNum)
{
	uint32_t result;
	uint32_t *const reply = swap(c, cmd, words, num, &result, replyNum);
	CHECK(result == RFU_OK);
	if(rfuIsWait(cmd)) c->slave = true;
	return reply;
}

static uint32_t pattern(const uint32_t sender, const uint32_t num, const uint32_t i) { return (num + 1) * 0x9E3779B1u + sender * 0x1234567u + i; }

static void init(Console *const c, const uint32_t i)
{
	uint32_t num;
	command(c, RFU_CMD_HELLO, NULL, 0, &num);
	command(c, 0x10, NULL, 0, &num);
	const uint32_t config = 0x003C0420;
	command(c, 0x17, &config, 1, &num);
	const uint32_t game[RFU_GAME_WORDS] = {0x1000 + i, 1, 2, 3, 4, i};
	command(c, 0x16, game, RFU_GAME_WORDS, &num);
	CHECK(num == 0);
}

static void receiveParent(Console *const c, const bool partial)
{
	uint32_t num;
	const uint32_t *const w = command(c, 0x26, NULL, 0, &num);
	const uint8_t *data = (const uint8_t*)&w[1];
	for(uint32_t i = 0; i < RFU_SLOTS; i++)
	{
		const uint32_t size = w[0]>>(8 + i * 5) & 31;
		if(size == 0) continue;
		CHECK(size == 14 && !partial); // The games would ignore it.
		uint32_t v[3];
		memcpy(v, data, 12);
		CHECK(v[0] == c->got[i]++);
		CHECK(v[2] == pattern(v[1], v[0], 5));
		data += size;
	}
}

static void sendParent(Console *const c)
{
	uint32_t words[20], num;
	words[0] = 73;
	for(uint32_t i = 1; i < 20; i++) words[i] = pattern(99, c->sent, i);
	words[1] = c->sent++;
	command(c, 0x25, words, 20, &num);
}

static void parentFrame(Console *const c, const uint32_t children)
{
	uint32_t num;
	if(c->step == 0)
	{
		init(c, 0);
		command(c, 0x19, NULL, 0, &num);
		c->id = command(c, 0x13, NULL, 0, &num)[0];
		CHECK(num == 1);
		c->step = 1;
	}
	else if(c->step == 1)
	{
		const uint32_t *const w = command(c, 0x1A, NULL, 0, &num);
		for(uint32_t i = 0; i < num; i++) CHECK((w[i]>>16) == i);
		if(num < children) return;
		command(c, 0x1B, NULL, 0, &num);
		CHECK(num == children);
		c->step = 2;
	}
	else if(c->step == 2 && !c->slave)
	{
		// One frame of the game is one exchange.
		if(c->unfinished) command(c, 0x37, NULL, 0, &num);
		else if(c->sent < FRAMES && c->sent / 20 != c->empty)
		{
			const uint32_t size = 1;
			c->empty++;
			command(c, 0x25, &size, 1, &num);
		}
		else if(c->sent < FRAMES) sendParent(c);
		else c->step = 3;
	}
	else if(c->step == 3) receiveParent(c, false);
}

static void childFrame(Console *const c, const uint32_t i)
{
	uint32_t num;
	if(c->step == 0)
	{
		init(c, i);
		command(c, 0x1C, NULL, 0, &num);
		c->step = 1;
	}
	else if(c->step == 1)
	{
		uint32_t *w = command(c, 0x1D, NULL, 0, &num);
		CHECK(num % 7 == 0);
		if(num == 0 || (w[0]>>16 & 0xFF) == 0xFF) return;
		CHECK(w[1] == 0x1000 && w[6] == 0);
		c->id = w[0];
		command(c, 0x1E, NULL, 0, &num);
		const uint32_t id = c->id;
		command(c, 0x1F, &id, 1, &num);
		c->step = 2;
	}
	else if(c->step == 2)
	{
		uint32_t status = command(c, 0x20, NULL, 0, &num)[0];
		if(status>>24 == 1) return;
		status = command(c, 0x21, NULL, 0, &num)[0];
		if(status>>24 != 0) { c->step = 0; return; } // Too many lost packets.
		c->slot = status>>16;
		command(c, 0x27, NULL, 0, &num);
		c->step = 3;
	}
}

static void event(Console *const c, const uint32_t i, const uint32_t children)
{
	uint32_t ev, num;
	const uint32_t word = swap(c, RFU_CMD_EVENT, NULL, 0, &ev, &num)[0];
	if(ev == 0) return;
	c->slave = false;
	if(i == 0)
	{
		CHECK(ev == 0x28);
		c->unfinished = num != 0 && word != (1u<<children) - 1;
		g_retries += c->unfinished;
		receiveParent(c, num != 0);
	}
	else
	{
		CHECK(ev == 0x28 || ev == 0x27);
		const uint32_t *const w = command(c, 0x26, NULL, 0, &num);
		if(w[0] == 0) { command(c, 0x27, NULL, 0, &num); return; }
		if(w[0] == 1) { c->empty++; command(c, 0x27, NULL, 0, &num); return; }
		CHECK(w[0] == 73 && w[1] == c->got[0]);
		for(uint32_t j = 2; j < 19; j++) CHECK(w[j] == pattern(99, c->got[0], j));
		c->got[0]++;
		uint32_t words[5] = {14u<<(8 + c->slot * 5), c->sent, i, pattern(i, c->sent, 5), 0};
		c->sent++;
		command(c, 0x25, words, 5, &num);
	}
}

static uint32_t run(const uint32_t seed, const uint32_t consoles, const uint32_t loss, const uint32_t delay, const uint32_t jitter)
{
	g_seed = seed;
	g_random = seed;
	g_flying = g_now = g_retries = 0;
	memset(g_con, 0, sizeof(g_con));
	for(uint32_t i = 0; i < consoles; i++) rfuInit(&g_con[i].rfu, next(), next());
	for(g_now = 1; g_now < 600000; g_now++)
	{
		for(uint32_t i = 0; i < consoles; i++)
		{
			g_cur = i;
			Console *const c = &g_con[i];
			RfuPacket p;
			const uint32_t size = rfuSend(&c->rfu, g_now, &p);
			CHECK(size == 0 || (size >= RFU_PACKET_HEADER && size <= sizeof(p) && size % 4 == 0));
			for(uint32_t to = 0; to < consoles && size != 0; to++)
			{
				if(to == i || (uint32_t)(next() % 100) < loss) continue;
				for(int copies = next() % 20 == 0 ? 2 : 1; copies > 0 && g_flying < 4096; copies--)
					g_net[g_flying++] = (Flying){g_now + delay + (jitter ? next() % jitter : 0), to, size, p};
			}
		}
		for(uint32_t j = 0; j < g_flying;)
		{
			if(g_net[j].time > g_now) { j++; continue; }
			const Flying f = g_net[j];
			g_net[j] = g_net[--g_flying];
			g_cur = f.to;
			rfuReceive(&g_con[f.to].rfu, g_now, &f.p, f.size);
		}
		uint32_t done = 0;
		for(uint32_t i = 0; i < consoles; i++)
		{
			g_cur = i;
			Console *const c = &g_con[i];
			if(c->slave) event(c, i, consoles - 1);
			if(g_now >= c->next)
			{
				c->next = g_now + 16 + (next() % 3 != 0) + (next() % 500 == 0 ? 300 : 0);
				if(i == 0) parentFrame(c, consoles - 1);
				else       childFrame(c, i);
			}
			if(i != 0 && c->got[0] == FRAMES && c->step == 3 && g_con[0].got[c->slot] == c->sent) done++;
		}
		if(done == consoles - 1 && g_con[0].step == 3) break;
	}
	g_cur = 0;
	CHECK(g_now < 600000);
	for(g_cur = 1; g_cur < consoles; g_cur++) CHECK(g_con[g_cur].empty == g_con[0].empty && g_con[0].empty != 0);
	g_cur = 0;
	const uint32_t time = g_now;

	// The parent leaves, the children hear about it and can start again.
	uint32_t num;
	const uint32_t mask = 15;
	command(&g_con[0], 0x30, &mask, 1, &num);
	bool gone = false;
	for(; g_now < time + 2000 && !gone; g_now++)
	{
		RfuPacket p;
		gone = true;
		if(rfuSend(&g_con[0].rfu, g_now, &p) != 0 && (uint32_t)(next() % 100) >= loss)
			for(uint32_t i = 1; i < consoles; i++) rfuReceive(&g_con[i].rfu, g_now, &p, sizeof(p));
		for(uint32_t i = 1; i < consoles; i++)
		{
			g_cur = i;
			const uint32_t size = rfuSend(&g_con[i].rfu, g_now, &p);
			if(size != 0 && (uint32_t)(next() % 100) >= loss) rfuReceive(&g_con[0].rfu, g_now, &p, size);
			if(g_con[i].rfu.state != RFU_ST_IDLE) { gone = false; continue; }
			if(!g_con[i].slave) continue;
			uint32_t ev;
			const uint32_t word = swap(&g_con[i], RFU_CMD_EVENT, NULL, 0, &ev, &num)[0];
			CHECK(ev == 0x29 && num == 1 && word == 1u<<g_con[i].slot);
			g_con[i].slave = false;
		}
	}
	CHECK(gone);
	return time;
}

// The connection ends while the game thinks it still exists. No command may be refused.
static void lostTest(const bool parent)
{
	static G3Rfu a, b;
	static RfuPacket p;
	uint32_t w[RFU_MAX_WORDS], num, size;
	rfuInit(&a, 1, 0x1111);
	rfuInit(&b, 2, 0x2222);
	const uint32_t config = 0x003C0420;
	w[0] = config; rfuCommand(&a, 0x17, w, 1);
	w[0] = config; rfuCommand(&b, 0x17, w, 1);
	rfuCommand(&a, 0x19, w, 0);
	uint32_t now = 1000;
	for(; now < 1300; now += 5)
	{
		if((size = rfuSend(&a, now, &p)) != 0) rfuReceive(&b, now, &p, size);
		if(now == 1100) { w[0] = a.id; CHECK(rfuCommand(&b, 0x1F, w, 1) == 0); }
		if((size = rfuSend(&b, now, &p)) != 0) rfuReceive(&a, now, &p, size);
	}
	CHECK(b.state == RFU_ST_CHILD);
	CHECK(rfuCommand(&a, 0x1B, w, 0) == 1 && a.state == RFU_ST_PARENT);
	G3Rfu *const r = parent ? &a : &b;
	for(; now < 6000; now += 5) rfuSend(r, now, &p);
	if(parent) { w[0] = 1; rfuCommand(r, 0x30, w, 1); }
	CHECK(r->state == RFU_ST_IDLE);
	CHECK(rfuCommand(r, 0x26, w, 0) == 1 && w[0] == 0);
	w[0] = 4 | 4<<8; w[1] = 1;
	CHECK(rfuCommand(r, 0x24, w, 2) == 0);
	w[0] = 4 | 4<<8; w[1] = 1;
	CHECK(rfuCommand(r, 0x25, w, 2) == 0);
	const uint32_t event = rfuEvent(r, w, &num);
	CHECK(parent ? event == 0x28 && num == 0 : event == 0x29 && num == 1 && w[0] == 0x101);
}

// One side leaves while its last data is still on the way. The other one must get all of it before it hears about that.
static void leaveTest(const bool parentLeaves, const bool resets, const uint32_t loss)
{
	static G3Rfu a, b;
	static struct { uint32_t time, size; RfuPacket p; } net[2][200];
	uint32_t w[RFU_MAX_WORDS], num, in[2] = {0, 0}, sent = 0, got = 0;
	memset(net, 0, sizeof(net));
	rfuInit(&a, 1, 0x1111);
	rfuInit(&b, 2, 0x2222);
	const uint32_t config = 0x003C0420;
	w[0] = config; rfuCommand(&a, 0x17, w, 1);
	w[0] = config; rfuCommand(&b, 0x17, w, 1);
	rfuCommand(&a, 0x19, w, 0);
	bool connected = false, left = false, childWaits = false;
	uint32_t leftTime = 0;
	for(g_now = 1000; g_now < 8000; g_now++)
	{
		G3Rfu *const r[2] = {&a, &b};
		for(uint32_t i = 0; i < 2; i++)
		{
			RfuPacket p;
			const uint32_t size = rfuSend(r[i], g_now, &p);
			if(size != 0 && (uint32_t)(next() % 100) >= loss)
			{
				net[i][in[i]].time = g_now + 25;
				net[i][in[i]].size = size;
				net[i][in[i]++].p  = p;
				in[i] %= 200;
			}
			for(uint32_t j = 0; j < 200; j++) if(net[i][j].time == g_now) rfuReceive(r[1 - i], g_now, &net[i][j].p, net[i][j].size);
		}
		if(g_now == 1100) { w[0] = a.id; CHECK(rfuCommand(&b, 0x1F, w, 1) == 0); }
		if(!connected && b.state == RFU_ST_CHILD && a.slots[0].id != 0)
		{
			connected = true;
			rfuCommand(&a, 0x1B, w, 0);
			w[0] = 0;
			rfuCommand(&b, 0x27, w, 0);
			childWaits = true;
		}
		if(!connected) continue;
		if(g_now % 17 == 0 && !left)
		{
			if(sent == 100)
			{
				left = true;
				leftTime = g_now;
				w[0] = 1;
				rfuCommand(parentLeaves ? &a : &b, resets ? 0x10 : 0x30, w, resets ? 0 : 1);
				continue;
			}
			if(parentLeaves)
			{
				if(sent == 0 || rfuHasEvent(&a))
				{
					if(sent != 0) rfuEvent(&a, w, &num);
					w[0] = 8; w[1] = sent; w[2] = 5;
					rfuCommand(&a, 0x25, w, 3);
					sent++;
				}
			}
			else if(b.own - b.acked < RFU_MAX_SEND)
			{
				w[0] = 8u<<8; w[1] = sent++; w[2] = 5;
				rfuCommand(&b, 0x24, w, 3);
			}
		}
		if(parentLeaves && childWaits)
		{
			const uint32_t event = rfuEvent(&b, w, &num);
			if(event == 0x29) { CHECK(left && got == 100 && g_now - leftTime < 700); return; }
			if(event == 0) continue;
			if(event == 0x28)
			{
				rfuCommand(&b, 0x26, w, 0);
				CHECK(w[0] == 8 && w[1] == got);
				got++;
			}
			rfuCommand(&b, 0x27, w, 0);
		}
		else if(!parentLeaves && g_now % 17 == 5)
		{
			rfuCommand(&a, 0x26, w, 0);
			if(w[0] != 0) { CHECK(w[1] == got); got++; }
			rfuCommand(&a, 0x11, w, 0);
			if(left && w[0] == 0) { CHECK(got == 100 && g_now - leftTime < 700); return; }
		}
	}
	CHECK(!"No end.");
}

// After a pause of the network, the child's commands must not stay late for the rest of the connection.
static void delayTest(void)
{
	static G3Rfu r[2];
	static struct { uint32_t time, size; RfuPacket p; } net[2][64];
	uint32_t w[RFU_MAX_WORDS], num, in[2] = {0, 0}, frames = 0, command = 0;
	memset(net, 0, sizeof(net));
	rfuInit(&r[0], 1, 0x1111);
	rfuInit(&r[1], 2, 0x2222);
	const uint32_t config = 0x003C0420;
	for(uint32_t i = 0; i < 2; i++) { w[0] = config; rfuCommand(&r[i], 0x17, w, 1); }
	rfuCommand(&r[0], 0x19, w, 0);
	bool connected = false;
	for(g_now = 1000; g_now < 12000; g_now++)
	{
		for(uint32_t i = 0; i < 2; i++)
		{
			RfuPacket p;
			const uint32_t size = rfuSend(&r[i], g_now, &p);
			if(size != 0 && g_now % 2000 >= 150)
			{
				net[i][in[i]].time = g_now + 10;
				net[i][in[i]].size = size;
				net[i][in[i]++].p  = p;
				in[i] %= 64;
			}
			for(uint32_t j = 0; j < 64; j++) if(net[i][j].time == g_now) rfuReceive(&r[1 - i], g_now, &net[i][j].p, net[i][j].size);
		}
		if(g_now == 1200) { w[0] = r[0].id; CHECK(rfuCommand(&r[1], 0x1F, w, 1) == 0); }
		if(!connected)
		{
			connected = r[1].state == RFU_ST_CHILD && r[0].slots[0].id != 0;
			if(connected) { w[0] = 0; rfuCommand(&r[1], 0x27, w, 0); }
			continue;
		}
		if(rfuEvent(&r[1], w, &num) == 0x28)
		{
			// Frames of the library with 14 bytes. Most are empty.
			rfuCommand(&r[1], 0x26, w, 0);
			memset(w, 0, sizeof(w));
			w[0] = 16u<<8;
			w[1] = 4u<<10 | 14u;
			if(g_now % 2000 > 1000 && g_now - command > 200) w[2] = command = g_now;
			rfuCommand(&r[1], 0x24, w, 5);
			rfuCommand(&r[1], 0x27, w, 0);
		}
		if(g_now % 17 == 0 && (frames == 0 || rfuHasEvent(&r[0])))
		{
			rfuEvent(&r[0], w, &num);
			rfuCommand(&r[0], 0x26, w, 0);
			if(w[0] != 0 && w[2] != 0) CHECK(g_now - w[2] < 70);
			memset(w, 0, sizeof(w));
			w[0] = 73;
			rfuCommand(&r[0], 0x25, w, 20);
			frames++;
		}
	}
	CHECK(command != 0 && frames > 500);
}

// The adapter must be gone while there is a console with a game for the cable, but not if another one uses an adapter.
static void cableTest(void)
{
	static G3Rfu a, b;
	static RfuPacket p;
	uint32_t w[RFU_MAX_WORDS];
	rfuInit(&a, 1, 0x1111);
	rfuInit(&b, 2, 0x2222);
	rfuSend(&a, 1000, &p);
	CHECK(rfuCommand(&a, RFU_CMD_HELLO, w, 0) == 0);
	rfuCableSeen(&a, 1000);
	rfuSend(&a, 3000, &p);
	CHECK(rfuCommand(&a, RFU_CMD_HELLO, w, 0) == -1);
	rfuCommand(&b, 0x19, w, 0);
	const uint32_t size = rfuSend(&b, 3000, &p);
	rfuReceive(&a, 3000, &p, size);
	CHECK(size != 0 && rfuCommand(&a, RFU_CMD_HELLO, w, 0) == 0);
	rfuSend(&a, 9000, &p);
	CHECK(rfuCommand(&a, RFU_CMD_HELLO, w, 0) == 0);
}

int main(int argc, char **argv)
{
	cableTest();
	delayTest();
	for(uint32_t i = 0; i < 40; i++)
	{
		g_seed = g_random = i;
		leaveTest(i & 1, i & 2, i / 4 % 3 * 10);
	}
	lostTest(false);
	lostTest(true);
	const uint32_t seeds = argc > 1 ? (uint32_t)atoi(argv[1]) : 5;
	static const struct { uint32_t consoles, loss, delay, jitter; } tests[] =
	{
		{2, 0, 0, 0}, {2, 0, 3, 3}, {2, 10, 5, 10}, {2, 30, 5, 20}, {2, 50, 20, 40}, {3, 0, 5, 5}, {3, 20, 5, 10}, {5, 10, 5, 10}
	};
	for(uint32_t i = 0; i < sizeof(tests) / sizeof(tests[0]); i++)
	{
		uint32_t sum = 0, retries = 0;
		for(uint32_t seed = 0; seed < seeds; seed++)
		{
			sum += run(seed, tests[i].consoles, tests[i].loss, tests[i].delay, tests[i].jitter);
			retries += g_retries;
		}
		printf("%u consoles, loss %u%%, delay %u-%u ms: %u ms per frame, %u longer waits\n", tests[i].consoles, tests[i].loss, tests[i].delay,
		       tests[i].delay + tests[i].jitter, sum / seeds / FRAMES, retries);
	}
	printf("OK\n");
	return 0;
}
