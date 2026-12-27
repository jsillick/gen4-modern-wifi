// SPDX-License-Identifier: GPL-3.0-or-later
// Runs gba/wifi/main.c on a PC like gba/source/main.c does it on the console. The Wi-Fi code is replaced.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>

// Same job as coSwitch() in start.s. The saved stack pointers are replaced by contexts.
static ucontext_t g_hostCtx, g_coCtx;
static int g_inCo = 0;
void coSwitch(void **oldSp, void *newSp);
#include "../gba/wifi/main.c"

static char g_coStack[65536];
void coSwitch(void **oldSp, void *newSp)
{
	(void)oldSp; (void)newSp;
	g_inCo = !g_inCo;
	if(g_inCo) swapcontext(&g_hostCtx, &g_coCtx);
	else swapcontext(&g_coCtx, &g_hostCtx);
}

#define CHECK(x) do { if(!(x)) { printf("check failed: %s (line %d)\n", #x, __LINE__); exit(1); } } while(0)

// ---- WiFi ----
static WifiStatus g_status;
static u32 g_starts, g_updates, g_stops, g_failStarts, g_failUpdate, g_msSum;
static bool g_on;
static const u8 IP[4] = {192, 168, 1, 77};
const WifiStatus* wifiGetStatus(void) { return &g_status; }
const u8* wifiGetIp(void) { return g_on ? IP : NULL; }
u32 wifiStart(void)
{
	g_starts++;
	TIMER_sleepMs(100);
	if(g_failStarts != 0) { g_failStarts--; return WIFI_ERR_NOT_FOUND; }
	g_on = true;
	return 0;
}
u32 wifiUpdate(const u32 ms)
{
	g_updates++; g_msSum += ms;
	if(g_failUpdate) { g_failUpdate = 0; g_on = false; return WIFI_ERR_DISCONNECTED; }
	return 0;
}
static u32 g_prepared; u32 wifiPrepareDsRadio(const u32 flags) { TIMER_sleepMs(50); CHECK(flags == 3); return ++g_prepared == 2 ? 4 : 0; }
static uint32_t dsRadioFlags(void) { return 3; }
void wifiStop(void) { g_stops++; g_on = false; }
static u32 g_sent; static char g_sentData[8];
void netSendPeer(const void *const data, const u32 size) { CHECK(g_on && size == 5); g_sent++; memcpy(g_sentData, data, size); }

// ---- Host ----
static u32 g_ticks = 0xFFFFF000u; // Overflows early.
static u32 getTicks(void) { return g_ticks += 10; }

static u32 g_wantSend, g_peerGot, g_peerSize; static char g_peerData[GBA_MAX_PEER_PACKET];
static uint32_t peerSend(void *const packet) { if(g_wantSend == 0) return 0; g_wantSend--; memcpy(packet, "hello", 5); return 5; }
static void peerReceive(const void *const packet, const uint32_t size) { CHECK(((uintptr_t)packet & 3) == 0); g_peerGot++; g_peerSize = size; memcpy(g_peerData, packet, size); }

static const GbaApi *api;
#define RUN(n) for(u32 i = 0; i < (n); i++) { g_ticks += 16000; api->run(500); }
static void input(const u32 keys, const u32 touch, const u32 circle, const u32 ir, const u32 special)
{
	const u32 d[5] = {keys, touch, circle, ir, special};
	udpReceived(4950, (const u8*)d, sizeof(d));
}
#define NO_TOUCH  (0x2000000u)
#define CENTER    (0x800800u)

int main(int argc, char **argv)
{
	const bool noConfig = argc > 1 && strcmp(argv[1], "config") == 0, noFw = argc > 1 && strcmp(argv[1], "fw") == 0;
	static DswNetwork networks[DSW_MAX_NETWORKS]; static const u8 fw[4];
	if(!noConfig) { memcpy(networks[0].ssid, "Home", 4); networks[0].ssidSize = 4; memset(networks[0].pmk, 0xAB, 32); }
	const bool dsRadio = argc > 1 && strcmp(argv[1], "ds_radio") == 0;
	if(dsRadio) memset(networks, 0, sizeof(networks)); // Not needed there.
	const GbaHost host = {0x1234, getTicks, 1000, {1, 2, 3}, networks, fw, noFw ? 0 : 4, peerSend, peerReceive, dsRadio ? dsRadioFlags : NULL};
	api = startC(&host);
	getcontext(&g_coCtx); g_coCtx.uc_stack.ss_sp = g_coStack; g_coCtx.uc_stack.ss_size = sizeof(g_coStack); makecontext(&g_coCtx, coMain, 0);
	const GbaState *const st = api->state;

	if(dsRadio)
	{
		while(st->dsRadioReady == 0) { CHECK(g_prepared == 0); RUN(1); }
		CHECK(g_prepared == 1 && st->failures == 0 && wifiVariant() == 2);
		while(st->failures == 0) RUN(1);
		CHECK(st->error == 4 && st->dsRadioReady == 1 && g_starts == 0 && !st->stopped);
		while(st->dsRadioReady == 1) RUN(1);
		CHECK(g_prepared == 3);
		return 0;
	}
	if(noConfig || noFw)
	{
		RUN(3);
		CHECK(st->stopped && g_starts == 0 && st->error == (noConfig ? GBA_ERR_NO_CONFIG : GBA_ERR_NO_FIRMWARE));
		return 0;
	}
	CHECK(g_ioBase == 0x1234 && g_firmware == fw && g_firmwareSize == 4 && g_shared.random[2] == 3);
	CHECK(g_shared.networks[0].ssidSize == 4 && g_shared.networks[0].pmk[31] == 0xAB);
	g_failStarts = 1; g_status.step = 7; g_wantSend = 1;
	RUN(20);
	CHECK(st->failures == 1 && st->error == WIFI_ERR_NOT_FOUND && st->errorStep == 7 && !st->connected);
	RUN(250); // Waits 5 seconds before it tries again: 313 frames of 16 ms.
	CHECK(g_starts == 1 && g_sent == 0);
	RUN(80);
	CHECK(g_starts == 2 && st->connected && memcmp((void*)st->ip, IP, 4) == 0);
	CHECK(g_sent == 1 && memcmp(g_sentData, "hello", 5) == 0);

	// The other console.
	static char data[600] __attribute__((aligned(4))) = "xabcdef";
	udpReceived(4952, (u8*)data + 1, 6); CHECK(g_peerGot == 1 && g_peerSize == 6 && memcmp(g_peerData, "abcdef", 6) == 0);
	udpReceived(4952, (u8*)data, 512); CHECK(g_peerGot == 2);
	udpReceived(4952, (u8*)data, 513); udpReceived(4953, (u8*)data, 6); CHECK(g_peerGot == 2);

	// Buttons.
	CHECK(st->pressed == 0);
	input(0xFFF & ~0x805u, NO_TOUCH, CENTER, 0x80800081, 0); RUN(2); CHECK(st->pressed == 0x805);
	input(0xFFF, NO_TOUCH, CENTER, 0x80800081, 0); RUN(6); CHECK(st->pressed == 0);
	input(0xFFE, NO_TOUCH, 0x800FFF, 0x80800081, 0); RUN(2); CHECK(st->pressed == 0x011); // The Circle Pad is the D-Pad.
	RUN(60); CHECK(st->pressed == 0); // Timeout.
	input(0xFFF, NO_TOUCH, CENTER, 0x80800081, 1); RUN(3); CHECK(st->home == 1 && st->power == 0);
	input(0xFFF, NO_TOUCH, CENTER, 0x80800081, 0); RUN(3);
	input(0xFFF, NO_TOUCH, CENTER, 0x80800081, 2); RUN(3); CHECK(st->home == 1 && st->power == 1);

	const u32 ms = g_msSum; RUN(100); CHECK(g_msSum - ms >= 1590 && g_msSum - ms <= 1610);
	input(0xFFE, NO_TOUCH, CENTER, 0x80800081, 0); RUN(2); CHECK(st->pressed == 1);
	g_failUpdate = 1; RUN(2); CHECK(!st->connected && st->pressed == 0 && st->failures == 2);
	RUN(340); CHECK(st->connected && g_starts == 3 && st->pressed == 0);
	printf("GBA host test OK\n");
	return 0;
}
