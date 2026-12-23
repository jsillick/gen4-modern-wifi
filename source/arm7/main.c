// SPDX-License-Identifier: GPL-3.0-or-later
/*
    Modern Wi-Fi (WPA/WPA2) for Nintendo WFC of DS games. Runs on the ARM7 next to the game.

    We must not use any of the game's hardware (timers, DMA, interrupts). So everything runs on a separate stack that
    gets a bit of time once per frame from the host, with interrupts off. While connected it also gets the game's spare
    time, with interrupts on (see coIdle()). The LCD's line counter is the only clock.
*/

#include <string.h>
#include "types.h"
#include "platform.h"
#include "wifi/wifi.h"
#include "wifi/game_net.h"
#include "arm7/modules.h"

#define REG_VCOUNT     (*(vu16*)0x04000006)
#define REG_IME        (*(vu32*)0x04000208)
#define LINES          (263u)
#define STACK_WORDS    (0x2000u / 4)
#define RETRY_MS       (5000u)
#define STABLE_MS      (60000u)
#define RESTART_MS     (5000u)

void coSwitch(void **oldSp, void *newSp);
u32 coGetCpsr(void);
void coIdle(void);

// Per frame before we are connected. The sound of most games is updated every 82 lines so never stop it for longer.
#define CONNECT_LINES  (64u)
#define CONNECTED_MAX_LINES (80u) // See above. The host may still give the time for connecting.
#define URGENT_LINES   (190u) // For the key exchange if it failed before. The router repeats its messages after a short time.

DswShared g_shared = {0};

alignas(8) static u32 g_stack[STACK_WORDS];
static void *g_sp = NULL, *g_hostSp;
static u32 g_startLine, g_budget;
static volatile bool g_inRun = false; // On our stack, maybe interrupted.

static u32 elapsedLines(void)
{
	const u32 line = REG_VCOUNT;
	return (line >= g_startLine ? line - g_startLine : line + LINES - g_startLine);
}

static void publish(void)
{
	const u8 *const ip = wifiGetIp();
	if(ip != NULL) for(u32 i = 0; i < 4; i++) g_shared.ip[i] = ip[i];
	g_shared.connected = ip != NULL;
}

void coYield(void)
{
	publish();
	coSwitch(&g_sp, g_hostSp);
}

static bool g_blocking = false;
static u32 g_lastLine;

// Nobody calls run() in a block so we have to count the frames ourselves.
static void countFrames(void)
{
	const u32 line = REG_VCOUNT;
	if(line < g_lastLine)
	{
		g_shared.frames++;
	}
	g_lastLine = line;
}

void coBlock(const bool block)
{
	if(block == g_blocking) return;

	if(block) coYield(); // Start with a full frame.
	g_lastLine = REG_VCOUNT;
	g_blocking = block;
}

void coPoll(void)
{
	if(g_blocking)                         countFrames();
	else if(elapsedLines() >= g_budget) coYield();
}

static bool g_keysFailed = false;

static bool isKeyExchange(void)
{
	const WifiStep step = wifiGetStatus()->step;
	return step == WIFI_STEP_MSG1 || step == WIFI_STEP_MSG3;
}

static bool isUrgent(void)
{
	return g_keysFailed && isKeyExchange();
}

void coWait(void)
{
	if(g_blocking || g_shared.connected || isUrgent()) coPoll();
	else                                               coYield(); // Leave the time to the game.
}

u32 getMs(void)
{
	return g_shared.frames * 67 / 4; // 59.83 frames per second.
}

void TIMER_sleepMs(const u32 ms)
{
	if(g_blocking)
	{
		// 15.7 lines per ms.
		u32 last = REG_VCOUNT;
		for(u32 lines = ms * 16 + 1; lines > 0;)
		{
			countFrames();
			const u32 line = REG_VCOUNT;
			if(line == last) continue;
			last = line;
			lines--;
		}
		return;
	}

	const u32 start = getMs();
	do coYield(); while(getMs() - start < ms);
}

void TIMER_sleepUs(const u32 us)
{
	TIMER_sleepMs(us / 1000);
}

static u32 getRandom(void)
{
	// The WiFi code hashes this. The counters only make sure that numbers are different when they are used again.
	static u32 pos = 0;
	const u32 val = g_shared.random[pos % 16];
	pos++;

	return val ^ g_shared.frames ^ (u32)REG_VCOUNT<<16 ^ pos<<25;
}

u32 PRNG_GetRand0(void)
{
	return getRandom();
}

u32 PRNG_GetRand1(void)
{
	return getRandom();
}

static void stopIfRequested(void)
{
	if(g_shared.stop == 0) return;

	wifiStop();
	publish();
	g_shared.stopped = 1;
	while(true) coYield();
}

// Only connected while the game uses Nintendo WFC (see DswShared.offline). The chip isn't touched before that, so the
// game's own wireless works as usual until then.
static bool waitWhileOffline(void)
{
	if(g_shared.offline == 0) return false;
	while(g_shared.offline != 0 && g_shared.stop == 0) coYield();
	return true;
}

static bool isConfigured(void)
{
	for(u32 i = 0; i < DSW_MAX_NETWORKS; i++)
		if(g_shared.networks[i].ssidSize != 0) return true;

	return false;
}

// See wifiVariant().
static u32 g_variant = 0;

u32 wifiVariant(void)
{
	return g_variant;
}

static void coMain(void)
{
	bool worked = false;
	// After losing the connection. The game gets slower during each try, so wait longer each time.
	static const u8 retrySeconds[5] = {0, 5, 15, 30, 60};
	u32 retries = 0;

	while(true)
	{
		stopIfRequested();
		if(waitWhileOffline())
		{
			retries = 0; // A new session of Nintendo WFC.
			continue;
		}
		if(!isConfigured())
		{
			coYield();
			continue;
		}

		bool broken = false;
		u32 res = wifiStart();
		if(res == 0)
		{
			worked = true;

			const u32 connected = getMs();
			u32 last = connected;
			bool offline = false;
			while(res == 0)
			{
				coYield();
				// Only here: the driver of the chip may be in the middle of something in each other coYield().
				modulesRun();
				stopIfRequested();
				if(g_shared.offline != 0)
				{
					wifiStop();
					offline = true;
					break;
				}

				const u32 now = getMs();
				res = wifiUpdate(now - last);
				last = now;
			}
			if(offline)
			{
				publish();
				continue; // Not a failure, see waitWhileOffline().
			}
			if(last - connected >= STABLE_MS) retries = 0;
			// The chip doesn't answer anymore. Most likely a soft reset: The game has set up the hardware again.
			broken = res != WIFI_ERR_DISCONNECTED && res != WIFI_ERR_LOST;
		}

		coBlock(false);

		// wifiStart() and wifiUpdate() already turned everything off.
		if(isKeyExchange()) g_keysFailed = true;
		if(!worked) g_variant = (g_variant + 1) % 4;
		g_shared.failures++;

		u32 delay = RETRY_MS;
		if(broken) delay = RESTART_MS; // Don't use the hardware before the game has finished its startup. Not counted.
		else if(worked)
		{
			delay = retrySeconds[retries] * 1000u;
			if(retries < sizeof(retrySeconds) - 1) retries++;
		}
		const u32 failed = getMs();
		while(getMs() - failed < delay && g_shared.stop == 0) coYield();
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// The game's spare time
// ---------------------------------------------------------------------------------------------------------------------
// The ARM7 main loop of NitroSDK games halts the CPU until the next interrupt, again and again. It never waits for
// anything, so all threads of the game come first: It only runs when none of them wants to. Its halt goes through a
// veneer that has the address in a word, which we point to coIdle(). There the core runs with interrupts on. An
// interrupt that wakes one of the game's threads switches to it as usual, and the core continues when the game is
// idle again. Interrupts in the meantime still call run(), which then returns at once.
//
// The host's time stays, because the core counts frames with it and some games may have no spare time. While we also
// get the spare time, the host's runs are shorter, which keeps the interrupts of the game on for longer.

#ifndef IDLE_PTR
#define IDLE_PTR(addr)       ((void*)(addr))
#define IDLE_ADDR(func)      ((u32)(func))
#define CALL_HALT(addr)      (((void (*)(void))(addr))())
#endif
#define WRAM_START           (0x037F8000u) // The game's ARM7 code is there.
#define WRAM_END             (0x0380F000u)
#define VENEER_LDR           (0xE59FC000u) // ldr r12, [pc]
#define VENEER_BX            (0xE12FFF1Cu) // bx r12
#define MAX_VENEERS          (4u)
#define IDLE_SCAN_WORDS      (1024u) // Per run, so searching doesn't take much of the host's time.
#define IDLE_LINES           (200u)  // At most per halt. Less than a frame, see elapsedLines().
#define IDLE_UPDATES         (8u)    // At most per halt, as long as each one moves frames.
#define SHARED_LINES         (8u)    // For the host while we also get the spare time.
// And for some time after it: The game is busy for a moment then, for example while saving after a trade, and longer
// runs with interrupts off can be heard.
#define SHARED_FRAMES        (180u)
#define CPSR_IRQ_OFF         (1u<<7)

static u32 g_veneers[MAX_VENEERS]; // Addresses of the words with the halt's address.
static u32 g_numVeneers = 0, g_halt = 0, g_idlePos = WRAM_START;
static volatile u32 g_idleRuns = 0, g_idleFrame = 0;

// The halt of the game's ARM7 code: Thumb "swi 6; bx lr", between the same for swi 5 and 7.
static bool isHalt(const u32 addr)
{
	if((addr & 1) == 0 || addr < WRAM_START + 5 || addr + 7 > WRAM_END) return false;
	const u16 *const code = (const u16*)IDLE_PTR(addr - 5);
	return code[0] == 0xDF05 && code[1] == 0x4770 && code[2] == 0xDF06 && code[3] == 0x4770
	    && code[4] == 0xDF07 && code[5] == 0x4770;
}

// Finds the veneers of the halt and points them to coIdle(), a bit in each run. They are found again after a soft
// reset.
static void checkIdle(void)
{
	const u32 ours = IDLE_ADDR(coIdle);
	for(u32 i = 0; i < g_numVeneers; i++)
	{
		u32 *const addr = (u32*)IDLE_PTR(g_veneers[i]);
		if(*addr == g_halt) *addr = ours; // The game's code was loaded again.
		else if(*addr != ours)
		{
			// The others may still point to us, so g_halt stays.
			g_numVeneers = 0;
			g_idlePos    = WRAM_START;
			return;
		}
	}

	for(u32 n = 0; n < IDLE_SCAN_WORDS && g_idlePos + 12 <= WRAM_END; n++, g_idlePos += 4)
	{
		u32 *const words = (u32*)IDLE_PTR(g_idlePos);
		if(words[0] != VENEER_LDR || words[1] != VENEER_BX || !isHalt(words[2])) continue;
		if(g_numVeneers == MAX_VENEERS || (g_halt != 0 && words[2] != g_halt)) continue;

		g_halt = words[2];
		g_veneers[g_numVeneers++] = g_idlePos + 8;
		words[2] = ours;
	}
	// Not there yet, for example while the game loads its code again.
	if(g_idlePos + 12 > WRAM_END && g_numVeneers == 0) g_idlePos = WRAM_START;
}

static bool canRunIdle(void)
{
	// Interrupts off: The game halts forever, and nothing could stop us.
	return g_sp != NULL && !g_inRun && g_shared.connected && g_shared.offline == 0 && g_shared.stop == 0
	    && REG_IME != 0 && (coGetCpsr() & CPSR_IRQ_OFF) == 0;
}

// Called by the game instead of its halt, in its ARM7 main loop.
void coIdle(void)
{
	if(canRunIdle())
	{
		g_inRun = true;
		g_idleRuns++;
		g_idleFrame = g_shared.frames;
		g_startLine = REG_VCOUNT;
		g_budget    = IDLE_LINES;
		for(u32 i = 0; i < IDLE_UPDATES; i++)
		{
			const u32 moved = gameNetMoved();
			coSwitch(&g_hostSp, g_sp);
			if(!g_shared.connected || elapsedLines() >= IDLE_LINES || gameNetMoved() == moved) break;
		}
		g_inRun = false;

		// The frames we just got don't have to wait for the host.
		const u32 ime = REG_IME;
		REG_IME = 0;
		gameNetDeliver();
		REG_IME = ime;
	}
	CALL_HALT(g_halt);
}

void run(uint32_t lines)
{
	const u32 frames = (lines>>16 == 0 ? 1 : (lines>>16) - 1); // See DSW_RUN().
	lines &= 0xFFFF;

	g_shared.frames += frames;
	if(g_inRun) return; // An interrupt in the game's spare time.
	g_inRun = true;

	g_startLine = REG_VCOUNT;
	// The host may still give the time for connecting in the first frame after the connection is up.
	if(g_shared.connected)
	{
		const bool shared = g_idleRuns != 0 && g_shared.frames - g_idleFrame < SHARED_FRAMES;
		const u32 max = (shared ? SHARED_LINES : CONNECTED_MAX_LINES);
		g_budget = (lines < max ? lines : max);
		checkIdle();
	}
	else g_budget = (isUrgent() ? URGENT_LINES : CONNECT_LINES);

	if(g_sp == NULL)
	{
		g_shared.netCheck = gameNetCheck;
		g_shared.netMagic = DSW_NET_MAGIC;
		modulesInit(&g_shared);

		// What coSwitch() expects: r4-r11 and the address to continue at.
		u32 *const sp = &g_stack[STACK_WORDS - 9];
		memset(sp, 0, 8 * 4);
		sp[8] = (u32)coMain;
		g_sp = sp;
	}
	coSwitch(&g_hostSp, g_sp);
	g_inRun = false;
}
