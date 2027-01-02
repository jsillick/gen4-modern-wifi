// SPDX-License-Identifier: GPL-3.0-or-later
// Runs gba/oaf/main.c and game_link.c on a PC: what happens to the game's memory, and that the player's buttons, which core 0
// wants to change at any time, and the exchange with the game never disturb each other.
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
u8 g_io[0x50000] __attribute__((aligned(4))), g_rom[0x2000000] __attribute__((aligned(4)));
#include "gen3_tunnel.h"
#include "../gba/oaf/main.c"

#define CHECK(x) do { if(!(x)) { printf("check failed: %s (line %d)\n", #x, __LINE__); exit(1); } } while(0)
#define REG_PADCNT  (*(vu16*)(g_io + 0x4110A))

// ---- What the rest would do ----
static bool g_known = true;
bool g3Patch(uint8_t *rom, uint32_t room)
{
	CHECK(rom == g_rom && room == sizeof(g_rom));
	for(u32 i = CLIENT_OFFSET; i < sizeof(g_rom); i++) if(rom[i] != 0xFF) return false;
	if(g_known) memcpy(rom + CLIENT_OFFSET, "client", 6);
	return g_known;
}
bool g3IsCableOnly(const uint8_t *rom) { (void)rom; return false; }
s32 svcCreateThread(u32 *h, void (*e)(void*), void *a, void *s, s32 p, s32 c) { CHECK(false); return -1; }
void svcExitThread(void) { CHECK(false); abort(); }
void svcSleepThread(s64 ns) { CHECK(false); }

static u32 g_powerOffs = 0;
void AR6K_powerOff(void) { g_powerOffs++; }
static GbaHost g_wifiHost;
static GbaState g_wifiState;
static void run(u32 us) { CHECK(us == 10000); for(u32 i = 0; i < 20; i++) g_wifiHost.getTicks(); }
const GbaApi* startC(const GbaHost *host)
{
	static const GbaApi wifi = {.run = run, .state = &g_wifiState};
	g_wifiHost = *host;
	return &wifi;
}

static vu32 g_ticks = 0xFFFF0000u; // Overflows early.
static uint32_t ticks(void) { return g_ticks += 300000; } // linkPoll() waits for the game for 2 ms, but it never runs at the same time here.

// ---- The game (gba/game/client.c) ----
static u32 readKeys(void) // What KEYINPUT shows. Pressed is 1. The player's own buttons are never pressed here.
{
	const u32 sel = *(vu16*)(g_io + 0x41110), val = *(vu16*)(g_io + 0x41112);
	return ~val & sel & G3_MASK;
}
static G3Request g_req;
static G3Reply g_rep;
static u32 g_bytePos, g_strobe, g_exchanges = 0;
static enum {IDLE, ENTER, BYTES} g_game = IDLE;

static void sendByte(void)
{
	g_strobe ^= G3_STROBE;
	REG_PADCNT = G3_LINK | g_strobe | (g_bytePos < sizeof(g_req) ? ((u8*)&g_req)[g_bytePos] : 0);
}
static void gameStep(void)
{
	const u32 keys = readKeys();
	if(g_game == IDLE)
	{
		if(rand() % 8 != 0) return;
		g_req = (G3Request){.op = G3_OP_OPEN, .seq = g_req.seq + 1};
		g_req.sum = g3Sum(&g_req, sizeof(g_req) - 1);
		g_strobe = g_bytePos = 0;
		REG_PADCNT = G3_ENTER;
		g_game = ENTER;
	}
	else if(g_game == ENTER)
	{
		if(keys != G3_ENTERED) return;
		g_game = BYTES;
		sendByte();
	}
	else if((keys & (G3_LINK | G3_STROBE)) == (G3_LINK | g_strobe))
	{
		if(g_bytePos >= sizeof(g_req)) ((u8*)&g_rep)[g_bytePos - sizeof(g_req)] = (u8)keys;
		if(++g_bytePos < sizeof(g_req) + sizeof(g_rep)) { sendByte(); return; }
		CHECK(g3Sum(&g_rep, sizeof(g_rep) - 1) == g_rep.sum); // Any mistake on the way would show up here.
		REG_PADCNT = 0;
		g_game = IDLE;
		g_exchanges++;
	}
}

// ---- Core 0 (open_agb_firm) ----
static vu32 g_pad;
static vu32 g_done = 0;
static u32 randomPad(u32 r)
{
	const u32 sel = (r & 1) ? 0x3FF : r>>3 & 0x3FF, pressed = r>>13 & 0x3FF;
	// Nobody can hold left and right at the same time, and the answer to G3_ENTER is exactly this.
	return GWO_PAD(sel, (pressed & sel) == G3_ENTERED ? 0 : pressed);
}
static void* core0(void *arg)
{
	(void)arg;
	for(u32 r = 12345; !g_done;) { r = r * 1103515245 + 12345; g_pad = randomPad(r>>2); }
	return NULL;
}

static bool regsAre(u32 pad) { return *(vu16*)(g_io + 0x41110) == pad>>16 && *(vu16*)(g_io + 0x41112) == (pad & 0xFFFF); }
static void fillOpenBus(void)
{
	for(u32 i = 0x1000000; i < sizeof(g_rom); i += 2) *(u16*)(g_rom + i) = (u16)((0x20000000u + i)>>1);
}

int main(void)
{
	GwoHost host = {.getTicks = ticks, .pad = &g_pad, .random = {1, 2, 3}, .wantedIp = {10, 0, 0, 7}};
	const GwoApi *const api = gwoStart(&host);

	// The space behind the game: unknown game, a game that uses it, then the real one. And one that is filled with FF.
	static u8 before[sizeof(g_rom)];
	fillOpenBus();
	memcpy(before, g_rom, sizeof(g_rom));
	g_known = false; CHECK(api->patch() == 0 && memcmp(g_rom, before, sizeof(g_rom)) == 0);
	g_known = true;
	g_rom[sizeof(g_rom) - 1] ^= 1;
	memcpy(before, g_rom, sizeof(g_rom)); CHECK(api->patch() == 0 && memcmp(g_rom, before, sizeof(g_rom)) == 0);
	fillOpenBus();
	memcpy(before, g_rom, sizeof(g_rom)); CHECK(api->patch() == 1 && memcmp(g_rom, before, CLIENT_OFFSET) == 0);
	CHECK(memcmp(g_rom + CLIENT_OFFSET, "client", 6) == 0 && g_rom[CLIENT_OFFSET + 6] == 0xFF);
	memset(g_rom + CLIENT_OFFSET, 0xFF, CLIENT_ROOM); CHECK(api->patch() == 1);

	// The player's buttons before and between exchanges.
	g_pad = GWO_PAD(0x00F, 0x005);
	static const DswNetwork networks[DSW_MAX_NETWORKS];
	api->begin(networks, NULL, 0);
	CHECK(regsAre(g_pad) && readKeys() == 5 && g_wifiHost.random[2] == 3 && memcmp(g_wifiHost.wantedIp, "\x0A\0\0\x07", 4) == 0 && g_wifiHost.networks == networks);
	g_pad = GWO_PAD(0x3FF, 0x3C1); api->poll();
	CHECK(regsAre(g_pad) && readKeys() == 0x3C1);
	const u64 first = svcGetSystemTick(); g_ticks = 5; CHECK(svcGetSystemTick() > first); // Overflow.

	// Everything in a random order.
	srand(1);
	for(u32 i = 0; i < 20000000 && g_exchanges < 20000; i++)
	{
		const u32 r = rand();
		if(r % 4 == 0) g_pad = randomPad(rand());
		else if(r % 4 < 3) gameStep();
		else
		{
			pollAll();
			if(linkIsActive()) CHECK(*(vu16*)(g_io + 0x41110) == G3_MASK && (readKeys() & G3_LINK) != 0);
			else CHECK(regsAre(g_pad));
		}
	}
	CHECK(g_exchanges == 20000);

	// The same, but core 0 is a real thread and changes them all the time. And with the whole loop of the program.
	pthread_t thread;
	CHECK(pthread_create(&thread, NULL, core0, NULL) == 0);
	g_exchanges = 0;
	for(u32 i = 0; i < 100000000 && g_exchanges < 20000; i++)
	{
		gameStep();
		if(i % 100000 == 0) api->poll();
		else pollAll();
	}
	CHECK(g_exchanges == 20000);
	g_done = 1;
	pthread_join(thread, NULL);

	// State and stop, even in the middle of an exchange.
	g_wifiState.pressed = 0x805; g_wifiState.power = 3; g_pad = GWO_PAD(0x3FF, 0);
	g_wifiState.connected = 1; g_wifiState.failures = 2; g_wifiState.error = 7; g_wifiState.errorStep = 9; g_wifiState.ip[3] = 77;
	api->poll();
	CHECK(api->state->connected == 1 && api->state->failures == 2 && api->state->error == 7 && api->state->errorStep == 9 && api->state->ip[3] == 77);
	CHECK(api->state->pressed == 0x805 && api->state->power == 3);
	REG_PADCNT = 0; pollAll();
	CHECK(regsAre(g_pad)); // Only core 0 decides about the buttons.
	REG_PADCNT = G3_ENTER; pollAll();
	CHECK(linkIsActive() && readKeys() == G3_ENTERED);
	api->stop();
	CHECK(regsAre(g_pad) && g_powerOffs == 1 && api->state->connected == 0 && api->state->pressed == 0);
	printf("GBA open_agb_firm test OK\n");
	return 0;
}
