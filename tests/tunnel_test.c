// SPDX-License-Identifier: GPL-3.0-or-later
// Two consoles with the tunnel (tunnel.c) in one network: A hosts, B joins, and they do one MP sequence, with the
// requests that the game's WM would send and the indications that it would get.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tunnel_pc.h"
#include "ds_wifi_module.h"

volatile uint32_t g_testIme = 1;
uint8_t g_testGame[0x10000];

extern const DswModule g_moduleA, g_moduleB;

#define CHECK(x) do { if(!(x)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while(0)

typedef struct
{
	DswShared shared;
	DswServices services;
	uint8_t ip[4];
	uint16_t port;
	DswUdpFunc onUdp;
	uint8_t *inds[16];
	uint32_t indCount;
} Console;

static Console g_c[2];
static uint32_t g_ms = 1000;
static uint32_t g_current; // Whose services are called.

typedef struct { uint32_t to; uint8_t from[4]; uint8_t data[1024]; uint32_t size; } Packet;
static Packet g_queue[64];
static uint32_t g_queued;

static const uint8_t* getIp(void) { return g_c[g_current].ip; }
static const uint8_t* getMac(void) { return g_c[g_current].shared.wlMac; }
static uint32_t getMs(void) { return g_ms; }

static uint32_t udpSend(const uint8_t dst[4], uint16_t port, const void *data, uint32_t size)
{
	CHECK(port == g_c[g_current].port && size <= 980);
	for(uint32_t i = 0; i < 2; i++)
	{
		if(i == g_current) continue;
		if(dst[0] != 255 && memcmp(dst, g_c[i].ip, 4) != 0) continue;
		CHECK(g_queued < 64);
		Packet *p = &g_queue[g_queued++];
		p->to = i;
		memcpy(p->from, g_c[g_current].ip, 4);
		memcpy(p->data, data, size);
		p->size = size;
	}
	return 1;
}

static void udpListen(uint16_t port, DswUdpFunc func)
{
	g_c[g_current].port = port;
	g_c[g_current].onUdp = func;
}

static void* indAlloc(uint32_t heap, uint32_t size)
{
	(void)heap;
	return calloc(1, size);
}

static void indPost(uint32_t heap, void *msg)
{
	(void)heap;
	Console *c = &g_c[g_current];
	CHECK(c->indCount < 16);
	c->inds[c->indCount++] = msg;
}

bool testFindWlA(void* (**alloc)(uint32_t, uint32_t), void (**post)(uint32_t, void*))
{
	*alloc = indAlloc;
	*post = indPost;
	return true;
}

bool testFindWlB(void* (**alloc)(uint32_t, uint32_t), void (**post)(uint32_t, void*))
{
	return testFindWlA(alloc, post);
}

static const DswModule* module(uint32_t i) { return i == 0 ? &g_moduleA : &g_moduleB; }

// Runs both cores for a frame and delivers what they sent.
static void step(void)
{
	g_ms += 17;
	for(uint32_t i = 0; i < 2; i++)
	{
		g_current = i;
		module(i)->run();
	}
	while(g_queued > 0)
	{
		Packet p = g_queue[0];
		memmove(g_queue, g_queue + 1, --g_queued * sizeof(Packet));
		g_current = p.to;
		g_c[p.to].onUdp(p.from, p.data, p.size);
	}
}

static uint16_t g_msg[512];

static uint16_t* request(uint32_t console, uint32_t cmd, uint32_t params, uint32_t *taken)
{
	memset(g_msg, 0, sizeof(g_msg));
	g_msg[6] = cmd;
	g_msg[7] = params;
	g_current = console;
	*taken = g_c[console].shared.wlRequest(g_msg);
	return g_msg + 8 + params;
}

static uint8_t* bytes(void) { return (uint8_t*)g_msg; }
static void put16(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; }
static void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }
static uint32_t get16(const uint8_t *p) { return p[0] | p[1] << 8; }

static uint8_t* takeInd(uint32_t console, uint32_t code)
{
	Console *c = &g_c[console];
	for(uint32_t i = 0; i < c->indCount; i++)
	{
		if(get16(c->inds[i] + 12) != code) continue;
		uint8_t *ind = c->inds[i];
		memmove(&c->inds[i], &c->inds[i + 1], (--c->indCount - i) * sizeof(c->inds[0]));
		return ind;
	}
	return NULL;
}

static uint16_t* setupRequest(uint32_t console, uint32_t cmd, uint32_t params)
{
	memset(g_msg, 0, sizeof(g_msg));
	g_msg[6] = cmd;
	g_msg[7] = params;
	(void)console;
	return g_msg + 8 + params;
}

static uint32_t send(uint32_t console)
{
	g_current = console;
	return g_c[console].shared.wlRequest(g_msg);
}

int main(void)
{
	static const uint8_t macs[2][6] = {{0x00, 0x09, 0xBF, 0x11, 0x22, 0x33}, {0x00, 0x09, 0xBF, 0x44, 0x55, 0x66}};
	for(uint32_t i = 0; i < 2; i++)
	{
		Console *c = &g_c[i];
		memcpy(c->shared.wlMac, macs[i], 6);
		const uint8_t ip[4] = {192, 168, 1, 10 + i};
		memcpy(c->ip, ip, 4);
		c->services = (DswServices){getIp, getMac, udpSend, udpListen, getMs, 972};
		g_current = i;
		CHECK(module(i)->magic == DSW_MODULE_MAGIC && module(i)->option == DSW_OPT_TUNNELING);
		module(i)->init(&c->shared, &c->services);
		CHECK(c->shared.wlRequest != NULL && c->onUdp != NULL);
	}

	// A hosts on channel 7.
	static const uint8_t ssid[8] = "PKMNTEST";
	static const uint8_t info[8] = {1, 2, 3, 4, 5, 6, 7, 8};
	memcpy(&g_testGame[0x100], info, 8);
	setupRequest(0, 0x009, 23);
	put16(bytes() + 16, 8);
	memcpy(bytes() + 18, ssid, 8);
	put16(bytes() + 50, 200);
	put16(bytes() + 54, 7);
	put16(bytes() + 60, 8);
	put32(bytes() + 62, TEST_GAME_BASE + 0x100);
	CHECK(send(0) == 0); // The host still answers it.
	step();
	CHECK(g_c[0].shared.localWanted == 1);

	// B finds it on any channel it scans, here 1, though A is on 7.
	uint16_t *answer = setupRequest(1, 0x002, 31);
	memset(bytes() + 16, 0xFF, 6);
	CHECK(send(1) == 0);
	answer = setupRequest(1, 0x002, 31);
	memset(bytes() + 16, 0xFF, 6);
	bytes()[58] = 1;
	CHECK(send(1) == 3);
	CHECK(answer[4] == 1);
	uint8_t desc[64 + 8];
	memcpy(desc, (uint8_t*)answer + 10, sizeof(desc));
	CHECK(get16(desc) == 36 && memcmp(desc + 4, macs[0], 6) == 0 && get16(desc + 10) == 8);
	CHECK(memcmp(desc + 12, ssid, 8) == 0 && get16(desc + 54) == 1 && get16(desc + 60) == 8);
	CHECK(memcmp(desc + 64, info, 8) == 0);

	// B joins.
	answer = setupRequest(1, 0x003, 34);
	put16(bytes() + 16, 2000);
	memcpy(bytes() + 20, desc, 64);
	CHECK(send(1) == 2 && answer[2] == 0 && memcmp(answer + 4, macs[0], 6) == 0);
	answer = setupRequest(1, 0x004, 5);
	memcpy(bytes() + 16, macs[0], 6);
	CHECK(send(1) == 2 && answer[2] == 0 && answer[3] == 0 && memcmp(answer + 4, macs[0], 6) == 0);
	static uint16_t assMsg[64];
	memset(assMsg, 0, sizeof(assMsg));
	assMsg[6] = 0x006;
	assMsg[7] = 5;
	memcpy((uint8_t*)assMsg + 16, macs[0], 6);
	g_current = 1;
	CHECK(g_c[1].shared.wlRequest(assMsg) == 61);
	uint16_t *assAnswer = assMsg + 8 + 5;
	CHECK(assAnswer[2] == 12);
	step();
	CHECK(assAnswer[2] == 0 && assAnswer[3] == 0 && assAnswer[4] == 1);
	uint8_t *ind = takeInd(0, 0x86);
	CHECK(ind != NULL && memcmp(ind + 16, macs[1], 6) == 0 && get16(ind + 22) == 1 && get16(ind + 24) == 8);
	CHECK(memcmp(ind + 26, ssid, 8) == 0);

	// B's answer for the next MP sequence.
	static const uint8_t key[4] = {'W', 'X', 'Y', 'Z'};
	memcpy(&g_testGame[0x200], key, 4);
	setupRequest(1, 0x101, 4);
	g_msg[8] = 4;
	g_msg[9] = 0x1234;
	put32(bytes() + 20, TEST_GAME_BASE + 0x200);
	CHECK(send(1) == 0);

	// A polls B.
	// With runs, which go packed.
	static const uint8_t data[20] = {'a', 'b', 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE,
		'c', 'c', 'd', 'd', 'd', 'e'};
	memcpy(&g_testGame[0x300], data, 20);
	answer = setupRequest(0, 0x102, 10);
	g_msg[8]  = 0;
	g_msg[10] = 10;     // Answers of up to 10 bytes.
	g_msg[11] = 0x0002; // AID 1.
	g_msg[14] = 20;
	g_msg[15] = 0x0001;
	put32(bytes() + 32, TEST_GAME_BASE + 0x300);
	CHECK(send(0) == 1 && answer[2] == 0);
	answer = setupRequest(0, 0x102, 10);
	CHECK(send(0) == 1 && answer[2] == 8); // Busy until it has ended.
	step();
	ind = takeInd(1, 0x182);
	CHECK(ind != NULL);
	const uint8_t *buf = ind + 16;
	CHECK(get16(buf + 6) == 22 && get16(buf + 8) == 0x6800 && memcmp(buf + 30, macs[0], 6) == 0);
	CHECK(get16(buf + 44) == 10 && get16(buf + 46) == 2 && get16(buf + 48) == 1 && memcmp(buf + 50, data, 20) == 0);
	ind = takeInd(0, 0x184);
	CHECK(ind != NULL);
	CHECK(get16(ind + 16) == 0 && get16(ind + 20) == 1 && get16(ind + 22) == 18);
	const uint8_t *entry = ind + 26;
	CHECK(get16(entry) == 6 && get16(entry + 4) == 1 && get16(entry + 8) == 0x1234 && memcmp(entry + 10, key, 4) == 0);

	// Nobody answers: the parent ends it anyway after a while, with an empty answer, so WM doesn't give up.
	answer = setupRequest(0, 0x102, 10);
	g_msg[8]  = 0x8000; // The rest as before.
	g_msg[15] = 0x0001;
	put32(bytes() + 32, TEST_GAME_BASE + 0x300);
	CHECK(send(0) == 1 && answer[2] == 0);
	g_current = 0;
	module(0)->run(); // Sent, but B doesn't get it.
	g_queued = 0;
	for(uint32_t i = 0; i < 4; i++) step();
	ind = takeInd(0, 0x184);
	CHECK(ind != NULL && get16(ind + 16) == 0 && get16(ind + 26) == 2 && get16(ind + 34) == 0);

	// The next one brings B the one it lost, and A gets B's answer: nothing new.
	answer = setupRequest(0, 0x102, 10);
	g_msg[8]  = 0x8000;
	g_msg[15] = 0x0002;
	put32(bytes() + 32, TEST_GAME_BASE + 0x300);
	CHECK(send(0) == 1 && answer[2] == 0);
	step();
	ind = takeInd(1, 0x182);
	CHECK(ind != NULL && get16(ind + 16 + 8) == 0 && get16(ind + 16 + 48) == 1);
	ind = takeInd(1, 0x182);
	CHECK(ind != NULL && get16(ind + 16 + 8) == 0x6800 && get16(ind + 16 + 48) == 2);
	ind = takeInd(0, 0x184);
	CHECK(ind != NULL && get16(ind + 16) == 0 && get16(ind + 26) == 2); // Nothing new from B.

	// B loses two in a row: the next brings both.
	for(uint32_t lost = 3; lost <= 4; lost++)
	{
		answer = setupRequest(0, 0x102, 10);
		g_msg[8]  = 0x8000;
		g_msg[15] = lost;
		put32(bytes() + 32, TEST_GAME_BASE + 0x300);
		CHECK(send(0) == 1 && answer[2] == 0);
		g_current = 0;
		module(0)->run();
		g_queued = 0;
		for(uint32_t i = 0; i < 4; i++) step();
		CHECK(takeInd(0, 0x184) != NULL);
	}
	answer = setupRequest(0, 0x102, 10);
	g_msg[8]  = 0x8000;
	g_msg[15] = 5;
	put32(bytes() + 32, TEST_GAME_BASE + 0x300);
	CHECK(send(0) == 1 && answer[2] == 0);
	step();
	for(uint32_t header = 3; header <= 5; header++)
	{
		ind = takeInd(1, 0x182);
		CHECK(ind != NULL && get16(ind + 16 + 48) == header);
	}

	while(takeInd(0, 0x184) != NULL) {}

	// B's WM gives two answers before the next MP: A gets both, one for each MP.
	static const uint8_t keys[2][4] = {{'K', 'L', 'M', 'N'}, {'O', 'P', 'Q', 'R'}};
	for(uint32_t k = 0; k < 2; k++)
	{
		memcpy(&g_testGame[0x200], keys[k], 4);
		setupRequest(1, 0x101, 4);
		g_msg[8] = 4;
		g_msg[9] = 0x1240 + k;
		put32(bytes() + 20, TEST_GAME_BASE + 0x200);
		CHECK(send(1) == 0);
	}
	for(uint32_t k = 0; k < 2; k++)
	{
		answer = setupRequest(0, 0x102, 10);
		g_msg[8]  = 0x8000;
		g_msg[15] = 6 + k;
		put32(bytes() + 32, TEST_GAME_BASE + 0x300);
		CHECK(send(0) == 1 && answer[2] == 0);
		step();
		while(takeInd(1, 0x182) != NULL || takeInd(1, 0x185) != NULL || takeInd(1, 0x8D) != NULL) {}
		ind = takeInd(0, 0x184);
		CHECK(ind != NULL && get16(ind + 26) == 6 && get16(ind + 34) == 0x1240 + k && memcmp(ind + 36, keys[k], 4) == 0);
	}

	// Four at once, then MPs without anything new: B gives its last one again each time, which must not hold up
	// the next new one.
	for(uint32_t k = 0; k < 4; k++)
	{
		g_testGame[0x200] = 'a' + k;
		setupRequest(1, 0x101, 4);
		g_msg[8] = 4;
		g_msg[9] = 0x1260 + k;
		put32(bytes() + 20, TEST_GAME_BASE + 0x200);
		CHECK(send(1) == 0);
	}
	// The four in order, then nothing new.
	uint32_t next = 0x1260;
	for(uint32_t k = 0; k < 5; k++)
	{
		answer = setupRequest(0, 0x102, 10);
		g_msg[8]  = 0x8000;
		g_msg[15] = 20 + k;
		put32(bytes() + 32, TEST_GAME_BASE + 0x300);
		CHECK(send(0) == 1 && answer[2] == 0);
		step();
		while(takeInd(1, 0x182) != NULL || takeInd(1, 0x185) != NULL || takeInd(1, 0x8D) != NULL) {}
		ind = takeInd(0, 0x184);
		CHECK(ind != NULL);
		if(get16(ind + 34) == next) next++;
		else CHECK(k == 4 && get16(ind + 26) == 2);
	}
	CHECK(next == 0x1264);
	// MPs with nothing new from B.
	for(uint32_t k = 0; k < 4; k++)
	{
		answer = setupRequest(0, 0x102, 10);
		g_msg[8]  = 0x8000;
		g_msg[15] = 30 + k;
		put32(bytes() + 32, TEST_GAME_BASE + 0x300);
		CHECK(send(0) == 1 && answer[2] == 0);
		step();
		while(takeInd(1, 0x182) != NULL || takeInd(1, 0x185) != NULL || takeInd(1, 0x8D) != NULL) {}
		CHECK(takeInd(0, 0x184) != NULL);
	}

	// B's next answer isn't held up by the one it gave again meanwhile.
	static const uint8_t key3[4] = {'S', 'T', 'U', 'V'};
	memcpy(&g_testGame[0x200], key3, 4);
	setupRequest(1, 0x101, 4);
	g_msg[8] = 4;
	g_msg[9] = 0x1250;
	put32(bytes() + 20, TEST_GAME_BASE + 0x200);
	CHECK(send(1) == 0);
	uint32_t got = 0;
	for(uint32_t k = 0; k < 3; k++)
	{
		answer = setupRequest(0, 0x102, 10);
		g_msg[8]  = 0x8000;
		g_msg[15] = 8 + k;
		put32(bytes() + 32, TEST_GAME_BASE + 0x300);
		CHECK(send(0) == 1 && answer[2] == 0);
		step();
		while(takeInd(1, 0x182) != NULL || takeInd(1, 0x185) != NULL || takeInd(1, 0x8D) != NULL) {}
		ind = takeInd(0, 0x184);
		CHECK(ind != NULL);
		if(get16(ind + 26) == 6 && get16(ind + 34) == 0x1250 && memcmp(ind + 36, key3, 4) == 0) got++;
		else CHECK(get16(ind + 26) == 2);
		CHECK(got == 1); // Right away, then nothing new.
	}

	// A stops hosting. B notices.
	setupRequest(0, 0x000, 1);
	CHECK(send(0) == 0);
	step();
	CHECK(takeInd(1, 0x8B) != NULL);

	printf("Tunnel OK\n");
	return 0;
}
