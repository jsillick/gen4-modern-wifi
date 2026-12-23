// SPDX-License-Identifier: GPL-3.0-or-later
// Runs main.c of the ARM7 binary on a PC like a host would do it: When does it try to connect again and how much time
// does it take from the game? The WiFi code is replaced.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pc.h"
#include <ucontext.h>

// Same job as coSwitch() in start.s. The saved stack pointers are replaced by contexts.
static ucontext_t g_hostCtx, g_coCtx;
static int g_inCo = 0;
// The game's ARM7 code and its halt, see coIdle().
#define CHECK(x) do { if(!(x)) { printf("check failed: %s (line %d)\n", #x, __LINE__); exit(1); } } while(0)
#define HALT             (0x038010F3u)
#define VENEER           (0x037F8530u)
static uint32_t g_halts, g_cpsr, g_moved, g_delivered;
static void callHalt(const uint32_t addr) { CHECK(addr == HALT); g_halts++; }
#define IDLE_PTR(addr)   ((void*)(IO_MAP + (addr)))
#define IDLE_ADDR(func)  ((uint32_t)(uintptr_t)(func))
#define CALL_HALT(addr)  callHalt(addr)
uint32_t coGetCpsr(void) { return g_cpsr; }
uint32_t gameNetMoved(void) { return g_moved; }
void gameNetDeliver(void) { g_delivered++; }
#include "arm7_main.inc"

// The option files (modules.c) aren't part of this test.
void modulesInit(DswShared *shared) { (void)shared; }
void modulesRun(void) {}


static char g_coStack[65536];
void coSwitch(void **oldSp, void *newSp)
{
	(void)oldSp; (void)newSp;
	g_inCo = !g_inCo;
	if(g_inCo) swapcontext(&g_hostCtx, &g_coCtx);
	else swapcontext(&g_coCtx, &g_hostCtx);
}

// ---- WiFi ----
#define CHIP_ERROR  (0x400000u) // What tmio.c returns if the chip doesn't answer.
static WifiStatus g_status;
static u32 g_starts, g_stops, g_startError, g_updateError, g_msSum;
static u32 g_updates, g_busyUpdates; // Updates that move frames.
static bool g_interrupt;             // The next update gets interrupted by the host.
static WifiStep g_failStep = WIFI_STEP_SCAN;
static bool g_on;
static const u8 IP[4] = {192, 168, 1, 77};
const WifiStatus* wifiGetStatus(void) { return &g_status; }
void gameNetCheck(void) {}
const u8* wifiGetIp(void) { return g_on ? IP : NULL; }
u32 wifiStart(void)
{
	const u32 res = g_startError;
	g_starts++;
	g_status.step = g_failStep;
	coYield();
	if(res != 0) return res;
	g_status.step = WIFI_STEP_IP;
	g_on = true;
	return 0;
}
u32 wifiUpdate(const u32 ms)
{
	g_msSum += ms;
	g_updates++;
	if(g_busyUpdates > 0) { g_busyUpdates--; g_moved++; }
	if(g_interrupt)
	{
		g_interrupt = false;
		const u32 frames = g_shared.frames, budget = g_budget;
		run(DSW_RUN(2, 20)); // Only counts the frames.
		CHECK(g_shared.frames == frames + 2 && g_budget == budget);
	}
	if(g_updateError == 0) return 0;
	const u32 res = g_updateError;
	g_updateError = 0;
	g_on = false;
	return res;
}
void wifiStop(void) { g_stops++; g_on = false; }

// ---- Host ----
static void frames(const u32 n) { for(u32 i = 0; i < n; i++) run(DSW_RUN(1, 20)); }

// Seconds until the next try, rounded. The game runs at about 60 frames per second.
static u32 secondsToNextTry(void)
{
	const u32 old = g_starts;
	u32 n = 0;
	while(g_starts == old && n < 10000) { frames(1); n++; }
	CHECK(g_starts == old + 1);
	return (n + 30) / 60;
}

static void connectNow(void)
{
	g_startError = 0;
	frames(5);
	CHECK(g_shared.connected);
}

int main(int argc, char **argv)
{
	mapIo(0x4000000, 0x1000);
	mapIo(0x037F8000, 0x18000);
	REG_IME = 1;
	getcontext(&g_coCtx); g_coCtx.uc_stack.ss_sp = g_coStack; g_coCtx.uc_stack.ss_size = sizeof(g_coStack); makecontext(&g_coCtx, coMain, 0);
	if(argc > 1) // Without networks.
	{
		frames(1000);
		CHECK(g_starts == 0);
		return 0;
	}
	g_shared.networks[1].ssidSize = 4;

	// It never worked: Always the same time, but with other settings each time.
	g_startError = WIFI_ERR_NOT_FOUND; frames(2); CHECK(g_starts == 1 && g_shared.failures == 1);
	for(u32 i = 0; i < 5; i++)
	{
		CHECK(secondsToNextTry() == 5 && wifiVariant() == (i + 1) % 4);
		frames(1); CHECK(g_shared.failures == i + 2 && !g_shared.connected);
	}
	g_startError = 0; CHECK(secondsToNextTry() == 5); connectNow();
	CHECK(g_shared.connected && memcmp((void*)g_shared.ip, IP, 4) == 0);

	// The host may not call it in every frame.
	u32 ms = g_msSum; frames(60); CHECK(g_msSum - ms >= 990 && g_msSum - ms <= 1020);
	ms = g_msSum; for(u32 i = 0; i < 20; i++) run(DSW_RUN(3, 20)); CHECK(g_msSum - ms >= 990 && g_msSum - ms <= 1020);
	ms = g_msSum; for(u32 i = 0; i < 20; i++) run(DSW_RUN(0, 20)); CHECK(g_msSum == ms);

	// The connection is lost: First immediately, then less often because it slows down the game.
	g_updateError = WIFI_ERR_LOST; g_startError = WIFI_ERR_NOT_FOUND;
	CHECK(secondsToNextTry() == 0); CHECK(!g_shared.connected);
	static const u32 waits[6] = {5, 15, 30, 60, 60, 60};
	for(u32 i = 0; i < 6; i++) CHECK(secondsToNextTry() == waits[i]);

	// The waiting times start again only if the connection has worked for a minute.
	g_startError = 0; CHECK(secondsToNextTry() == 60); connectNow(); frames(30 * 60);
	g_updateError = WIFI_ERR_DISCONNECTED; CHECK(secondsToNextTry() == 60); connectNow(); frames(70 * 60);
	g_updateError = WIFI_ERR_DISCONNECTED; CHECK(secondsToNextTry() == 0); connectNow(); frames(70 * 60);

	// After a soft reset the chip doesn't answer. Wait until the game has finished its startup. The router may refuse the
	// first try then, so the next one must follow immediately.
	g_updateError = CHIP_ERROR; g_startError = WIFI_ERR_DISCONNECTED;
	CHECK(secondsToNextTry() == 5); CHECK(secondsToNextTry() == 0);
	g_startError = 0; CHECK(secondsToNextTry() == 5); connectNow(); frames(70 * 60);

	// Time per frame while connecting. More for the key exchange, but only if it failed before.
	g_updateError = WIFI_ERR_LOST; g_startError = WIFI_ERR_HANDSHAKE; g_failStep = WIFI_STEP_MSG1;
	CHECK(secondsToNextTry() == 0); frames(1); CHECK(g_budget == CONNECT_LINES);
	g_startError = 0; CHECK(secondsToNextTry() == 5); frames(1); CHECK(g_budget == URGENT_LINES);
	connectNow(); CHECK(g_budget == 20); // What the host wants.

	// The game's spare time. The halt is found while connected, a bit in each run.
	u16 *const halt = (u16*)IDLE_PTR(HALT - 5);
	static const u16 svcs[6] = {0xDF05, 0x4770, 0xDF06, 0x4770, 0xDF07, 0x4770};
	memcpy(halt, svcs, sizeof(svcs));
	u32 *const veneer = (u32*)IDLE_PTR(VENEER);
	veneer[0] = VENEER_LDR; veneer[1] = VENEER_BX; veneer[2] = HALT;
	u32 *const other = (u32*)IDLE_PTR(0x03808000); // Not to the halt.
	other[0] = VENEER_LDR; other[1] = VENEER_BX; other[2] = HALT + 4;
	frames(30); CHECK(veneer[2] == IDLE_ADDR(coIdle) && other[2] == HALT + 4);
	// Each halt gets updates as long as they move frames, then the frames go to the game.
	u32 updates = g_updates; ms = g_msSum;
	coIdle(); CHECK(g_halts == 1 && g_updates == updates + 1 && g_delivered == 1 && g_msSum == ms);
	g_busyUpdates = 3; updates = g_updates; coIdle(); CHECK(g_halts == 2 && g_updates == updates + 4);
	g_busyUpdates = 100; updates = g_updates; coIdle(); CHECK(g_updates == updates + IDLE_UPDATES);
	g_busyUpdates = 0;
	// The host's runs are short then, and long again after some time without spare time.
	frames(1); CHECK(g_budget == SHARED_LINES); frames(SHARED_FRAMES - 3); CHECK(g_budget == SHARED_LINES);
	frames(2); CHECK(g_budget == 20);
	// An interrupt in the spare time only counts frames.
	g_interrupt = true; updates = g_updates; coIdle(); CHECK(!g_interrupt && g_updates == updates + 1);
	// Interrupts off: Only the halt.
	updates = g_updates; REG_IME = 0; coIdle(); REG_IME = 1; CHECK(g_updates == updates && g_halts == 5);
	g_cpsr = CPSR_IRQ_OFF; coIdle(); g_cpsr = 0; CHECK(g_updates == updates && g_halts == 6);
	// After a soft reset the game's code is back.
	veneer[2] = HALT; frames(1); CHECK(veneer[2] == IDLE_ADDR(coIdle));
	// Something else there: Searched again.
	veneer[2] = 0; frames(1); CHECK(veneer[2] == 0); veneer[2] = HALT; frames(30); CHECK(veneer[2] == IDLE_ADDR(coIdle));

	// Offline between the game's sessions of Nintendo WFC, without touching the chip. Not a failure.
	u32 stops = g_stops, starts0 = g_starts, failures = g_shared.failures;
	g_shared.offline = 1; frames(2); CHECK(g_stops == stops + 1 && !g_shared.connected);
	frames(10000); CHECK(g_starts == starts0 && g_shared.failures == failures && g_stops == stops + 1);
	g_shared.offline = 0; CHECK(secondsToNextTry() == 0); connectNow();
	// Also before the first connection.
	g_shared.offline = 1; frames(2); stops = g_stops; starts0 = g_starts; frames(600); CHECK(g_starts == starts0);
	g_shared.offline = 0; connectNow(); CHECK(g_shared.failures == failures);

	// Not when the host wants us offline.
	updates = g_updates; g_shared.offline = 1; coIdle(); g_shared.offline = 0; CHECK(g_updates == updates);

	// Never again after the host has asked to stop.
	stops = g_stops; g_shared.stop = 1; frames(2); CHECK(g_shared.stopped && g_stops == stops + 1 && !g_shared.connected);
	const u32 starts = g_starts; frames(10000); CHECK(g_starts == starts);
	printf("ARM7 reconnect test OK\n");
	return 0;
}
