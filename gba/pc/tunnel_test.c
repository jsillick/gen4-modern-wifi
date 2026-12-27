// SPDX-License-Identifier: GPL-3.0-or-later
// Two consoles that send random commands over a bad network. Both must see the same commands in the same order.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../include/gen3_tunnel.h"

typedef struct { uint32_t time, size; G3Packet p; } Flying;
static Flying g_net[2][512];
static uint32_t g_num[2];
static G3Tunnel t[2];
static uint16_t g_log[2][40000][16];
static uint32_t g_logs[2], g_sent[2], g_back[2];
#define CHECK(c) do{ if(!(c)){ printf("FAILED line %d seed %u: %s\n", __LINE__, seed, #c); exit(1); } }while(0)

static int run(const uint32_t seed, const uint32_t loss, const uint32_t delay, const uint32_t jitter, const uint32_t resendMs)
{
	srand(seed);
	memset(g_num, 0, sizeof(g_num)); memset(g_logs, 0, sizeof(g_logs)); memset(g_sent, 0, sizeof(g_sent)); memset(g_back, 0, sizeof(g_back));
	for(int i = 0; i < 2; i++) { g3Init(&t[i], rand(), rand()); t[i].resendMs = resendMs; }
	uint32_t next[2] = {0, 7}, maxWaiting = 0, busy[2] = {0, 0}, start = 0;
	bool connected[2] = {false, false};
	uint8_t seq = 0;
	for(uint32_t now = 1; now < 60000; now++)
	{
		for(int i = 0; i < 2; i++)
		{
			G3Packet p;
			const uint32_t size = g3Send(&t[i], now, &p);
			if(size != 0 && (uint32_t)(rand() % 100) >= loss)
			{
				for(int copies = rand() % 20 == 0 ? 2 : 1; copies > 0 && g_num[i] < 512; copies--)
					g_net[i][g_num[i]++] = (Flying){now + delay + (jitter ? rand() % jitter : 0), size, p};
			}
			for(uint32_t j = 0; j < g_num[i];)
			{
				if(g_net[i][j].time > now) { j++; continue; }
				const Flying f = g_net[i][j];
				g_net[i][j] = g_net[i][--g_num[i]];
				g3Receive(&t[i ^ 1], now, &f.p, f.size);
			}
			if(now < next[i] || now < busy[i]) continue;
			next[i] = now + 16 + (rand() % 3 != 0);
			if(rand() % 2000 == 0) busy[i] = now + 700; // Longer than the real queue could hold.

			G3Request r = {.seq = seq++};
			G3Reply a;
			if(!connected[i]) r.op = (i == (t[1].console < t[0].console) && now > 1000 ? G3_OP_START : G3_OP_OPEN);
			else
			{
				r.op = G3_OP_DATA;
				if(now < 50000 && now / 1000 % 3 != (uint32_t)i && g_sent[i] - g_back[i] < 40)
				{
					r.cmd[0] = 1 + i;
					r.cmd[1] = g_sent[i]++;
				}
			}
			g3Game(&t[i], &r, &a);
			CHECK((a.flags & (G3_LOST | G3_FULL)) == 0);
			if(a.flags & G3_CONNECTED) { if(!connected[i] && start == 0) start = now; connected[i] = true; }
			if(a.waiting > maxWaiting) maxWaiting = a.waiting;
			if(a.flags & G3_DATA) { memcpy(g_log[i][g_logs[i]++], a.cmd, 32); g_back[i] += a.cmd[a.id][0] != 0; }
		}
	}
	CHECK(connected[0] && connected[1]);
	CHECK(g_logs[0] == g_logs[1] && g_logs[0] > 100);
	CHECK(memcmp(g_log[0], g_log[1], g_logs[0] * 32) == 0);
	uint32_t seen[2] = {0, 0};
	for(uint32_t n = 0; n < g_logs[0]; n++) for(int p = 0; p < 2; p++)
	{
		const uint16_t *c = &g_log[0][n][p * 8];
		if(c[0] == 0) continue;
		CHECK(c[1] == (uint16_t)seen[p]++);
	}
	CHECK(seen[0] + seen[1] == g_sent[0] + g_sent[1]);

	// One closes and opens again, then the other one. It must not connect to the old session.
	uint32_t now = 60000;
	G3Reply a;
	bool lost = false, again[2] = {false, false};
	for(; now < 80000; now++)
	{
		for(int i = 0; i < 2; i++)
		{
			G3Packet p;
			const uint32_t size = g3Send(&t[i], now, &p);
			if(size != 0 && (uint32_t)(rand() % 100) >= loss) g3Receive(&t[i ^ 1], now, &p, size);
		}
		if(now % 16 != 0) continue;
		G3Request r = {.op = now < 60100 ? G3_OP_CLOSE : G3_OP_START, .seq = seq++};
		g3Game(&t[0], &r, &a);
		if(a.flags & G3_CONNECTED) again[0] = true;
		if(!lost) { r = (G3Request){.op = G3_OP_DATA, .seq = seq++}; g3Game(&t[1], &r, &a); lost = a.flags & G3_LOST; CHECK(!again[0] || lost); if(lost) { r.op = G3_OP_CLOSE; g3Game(&t[1], &r, &a); } continue; }
		r = (G3Request){.op = G3_OP_START, .seq = seq++};
		g3Game(&t[1], &r, &a);
		if(a.flags & G3_CONNECTED) again[1] = true;
	}
	CHECK(lost && again[0] && again[1]);
	printf("seed %u loss %u%% delay %u+%u ms: %u pairs, %u+%u commands, max waiting %u\n", seed, loss, delay, jitter, g_logs[0], g_sent[0], g_sent[1], maxWaiting);
	return 0;
}

int main(void)
{
	for(uint32_t s = 1; s <= 3; s++) { run(s, 0, 2, 0, 16); run(s + 10, 5, 5, 30, 16); run(s + 20, 30, 20, 60, 16); run(s + 30, 10, 100, 100, 16); run(s + 40, 30, 1, 3, 6); run(s + 50, 60, 1, 10, 6); } // The last 2 are like the radio of the DS.
	return 0;
}
