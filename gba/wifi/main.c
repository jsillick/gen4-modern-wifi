// SPDX-License-Identifier: GPL-3.0-or-later
/*
    The Wi-Fi code for GBA games. gba/source/main.c starts it.

    Like the ARM7 version this has its own stack and gets a bit of time regularly. So it doesn't matter if the host has
    threads. The host also provides the clock.
*/

#include <string.h>
#include "types.h"
#include "platform.h"
#include "gba_host.h"
#include "input_redirection.h"
#include "wifi/net.h"
#include "wifi/wifi.h"

#define STACK_WORDS  (0x4000u / 4)
#define RETRY_MS     (5000u)

void coSwitch(void **oldSp, void *newSp);

DswShared g_shared = {0};
uintptr_t g_ioBase = 0;
const u8 *g_firmware = NULL;
u32 g_firmwareSize = 0;

static_assert(GBA_MAX_PEER_PACKET <= NET_MAX_PEER_DATA, "Error: The packets are too big!");

static GbaHost g_host;
static GbaState g_state;
alignas(8) static u32 g_stack[STACK_WORDS];
static void *g_sp, *g_hostSp;
static u32 g_startTicks, g_budget;
static u32 g_lastTicks, g_ms, g_restTicks;

static void publish(void)
{
	const u8 *const ip = wifiGetIp();
	if(ip != NULL) for(u32 i = 0; i < 4; i++) g_state.ip[i] = ip[i];
	g_state.connected = ip != NULL;
	g_state.pressed   = inputRedirectionGetPressed();
	if(inputRedirectionHomePressed()) g_state.home++;
	if(inputRedirectionPowerPressed()) g_state.power++;
}

u32 getMs(void)
{
	const u32 now = g_host.getTicks();
	g_restTicks += now - g_lastTicks;
	g_lastTicks = now;

	const u32 ms = g_restTicks / g_host.ticksPerMs;
	g_restTicks -= ms * g_host.ticksPerMs;
	g_ms += ms;
	g_shared.frames = (u32)((u64)g_ms * 4 / 67); // The input code counts in frames.

	return g_ms;
}

void coYield(void)
{
	publish();
	coSwitch(&g_sp, g_hostSp);
}

void coPoll(void)
{
	if(g_host.getTicks() - g_startTicks >= g_budget) coYield();
}

void coWait(void)
{
	coPoll();
}

void coBlock(const bool block)
{
	(void)block; // Only the ARM7 needs this.
}

void TIMER_sleepMs(const u32 ms)
{
	const u32 start = getMs();
	do coYield(); while(getMs() - start <= ms); // Never shorter.
}

void TIMER_sleepUs(const u32 us)
{
	TIMER_sleepMs((us + 999) / 1000);
}

static u32 getRandom(void)
{
	// The WiFi code hashes this. The clock only makes sure that numbers are different when they are used again.
	static u32 pos = 0;
	const u32 val = g_shared.random[pos % 16];
	pos++;

	return val ^ g_host.getTicks() ^ pos<<24;
}

u32 PRNG_GetRand0(void)
{
	return getRandom();
}

u32 PRNG_GetRand1(void)
{
	return getRandom();
}

u32 wifiVariant(void)
{
	return (g_host.dsRadioFlags != NULL ? 2 : 0); // Also the values of the 3DS system. We always upload the same firmware.
}

static void __attribute__((noreturn)) stop(void)
{
	publish();
	g_state.stopped = 1;
	while(true) coYield();
}

static void sendToPeer(void)
{
	static u32 packet[GBA_MAX_PEER_PACKET / 4];
	if(wifiGetIp() == NULL) return;

	const u32 size = g_host.peerSend(packet);
	if(size != 0) netSendPeer(packet, size);
}

void udpReceived(const u16 port, const u8 *const data, const u32 size)
{
	static u32 packet[GBA_MAX_PEER_PACKET / 4]; // The received one may not be aligned.
	if(port == INPUT_REDIRECTION_PORT) inputRedirectionHandle(data, size);
	else if(port == NET_PEER_PORT && size <= sizeof(packet))
	{
		memcpy(packet, data, size);
		g_host.peerReceive(packet, size);
	}
}

static void __attribute__((noreturn)) prepareDsRadio(void)
{
	while(true)
	{
		const u32 res = wifiPrepareDsRadio(g_host.dsRadioFlags());
		if(res != 0)
		{
			g_state.error     = res;
			g_state.errorStep = wifiGetStatus()->step;
			g_state.failures++;
		}
		else g_state.dsRadioReady++;
		coYield();
	}
}

static void coMain(void)
{
	u32 res = 0;
	if(g_shared.networks[0].ssidSize == 0 && g_host.dsRadioFlags == NULL) res = GBA_ERR_NO_CONFIG;
	else if(g_firmwareSize == 0) res = GBA_ERR_NO_FIRMWARE;
	if(res != 0)
	{
		g_state.error = res;
		stop(); // Trying again doesn't help.
	}
	if(g_host.dsRadioFlags != NULL) prepareDsRadio();

	while(true)
	{
		inputRedirectionReset();
		res = wifiStart();
		u32 last = getMs();
		while(res == 0)
		{
			coYield();
			const u32 now = getMs();
			inputRedirectionNewFrame();
			res = wifiUpdate(now - last);
			inputRedirectionTick(now - last);
			if(res == 0) sendToPeer();
			last = now;
		}

		// wifiStart() and wifiUpdate() already turned everything off.
		inputRedirectionReset(); // Prevents stuck buttons.
		g_state.error     = res;
		g_state.errorStep = wifiGetStatus()->step;
		g_state.failures++;

		const u32 failed = getMs();
		while(getMs() - failed < RETRY_MS) coYield();
	}
}

static void run(uint32_t budgetUs)
{
	g_startTicks = g_host.getTicks();
	g_budget     = (u32)((u64)budgetUs * g_host.ticksPerMs / 1000);
	getMs(); // The clock may overflow while the code waits for something else.
	coSwitch(&g_hostSp, g_sp);
}

// Called by start.s.
const GbaApi* startC(const GbaHost *const host)
{
	g_host   = *host;
	g_ioBase = host->ioBase;
	memcpy(g_shared.random, host->random, sizeof(g_shared.random));
	memcpy(g_shared.networks, host->networks, sizeof(g_shared.networks));
	g_firmware     = host->firmware;
	g_firmwareSize = host->firmwareSize;
	g_lastTicks = host->getTicks();

	// What coSwitch() expects: r3-r11 and the address to continue at.
	u32 *const sp = &g_stack[STACK_WORDS - 10];
	sp[9] = (u32)coMain;
	g_sp = sp;

	static const GbaApi api = {run, &g_state};
	return &api;
}
