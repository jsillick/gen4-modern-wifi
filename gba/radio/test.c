// SPDX-License-Identifier: GPL-3.0-or-later
// Finds out if the radio of the DS works while a GBA game runs. Two consoles with this look for each other and then send
// packets back and forth. Everything is on the bottom screen, so a photo is enough to see how far it got.

#include "types.h"
#include "svc.h"
#include "mem_map.h"
#include "message.h"
#include "game_link.h"
#include "radio_link.h"

#define LINE_SIZE      (41u)
#define NUM_LINES      (18u)
#define HELLO_MS       (100u)
#define ANSWER_MS      (100u)
#define SCREEN_MS      (1000u)
#define PEER_MS        (3000u)
#define PING_SIZE      (128u)

#define REG8(offset)   (*(const vu8*)(IO_COMMON_BASE + (offset)))
#define REG16(offset)  (*(const vu16*)(IO_COMMON_BASE + (offset)))


enum { HELLO = 1, PING = 2, PONG = 3 };
typedef struct
{
	u32 type;
	u32 num;
	u32 fill[PING_SIZE / 4 - 2];
} Packet;

static char g_lines[NUM_LINES][LINE_SIZE];
static u32 g_line, g_pos;

static u32 ticks(void)
{
	return (u32)svcGetSystemTick();
}

static void sleepUs(const u32 us)
{
	const u32 start = ticks(), wait = us * (TICKS_PER_MS / 1000 + 1);
	while(ticks() - start < wait);
}

static void sleepMs(u32 ms)
{
	while(ms-- > 0) sleepUs(1000);
}

static void line(const u32 num)
{
	g_line = num;
	g_pos  = 0;
	for(u32 i = 0; i < LINE_SIZE; i++) g_lines[num][i] = '\0';
}

static void text(const char *str)
{
	while(*str != '\0' && g_pos < LINE_SIZE - 1) g_lines[g_line][g_pos++] = *str++;
}

static void hex(const u32 val, const u32 digits)
{
	char str[9];
	for(u32 i = 0; i < digits; i++) str[i] = "0123456789ABCDEF"[val>>((digits - 1 - i) * 4) & 15u];
	str[digits] = '\0';
	text(str);
}

static void dec(u32 val)
{
	char str[11];
	u32 i = 10;
	str[10] = '\0';
	do str[--i] = '0' + val % 10; while((val /= 10) != 0);
	text(&str[i]);
}

static void show(void)
{
	messageShowLines(g_lines[0], LINE_SIZE, NUM_LINES);
}

static const char *const g_steps[] =
{
	"everything is ready", "1 calibration data", "2 Wi-Fi chip", "3 radio ID", "4 radio RAM",
	"5 baseband chip", "6 RF chip", "7 settings", "8 receiver"
};

// The game must keep running. It opens a window for the radio each frame. AgbBg counts in g_testFrames.
extern vu32 g_testFrames;
#define STOP_MS         (3000u)
#define NUM_READS       (20000u)

u32 radioTestRead(u32 reg); // See ds_radio.c

static u32 g_beats = 0, g_lastBeat = 0, g_beatMs = 0, g_longestMs = 0;
static bool g_tracing = false;
static u32 g_ops = 0, g_curStep = 0, g_lastReg = 0, g_lastVal = 0;
static char g_lastType = '-';

static u32 clockMs(void)
{
	return (u32)(svcGetSystemTick() / TICKS_PER_MS);
}

// Returns how long the game has not opened a window.
static u32 lookAtGame(void)
{
	linkPoll();
	const u32 cur = linkLastWindow(), now = clockMs();
	if(cur != g_lastBeat)
	{
		if(g_beats != 0 && now - g_beatMs > g_longestMs) g_longestMs = now - g_beatMs;
		g_lastBeat = cur;
		g_beatMs   = now;
		g_beats++;
	}
	return now - g_beatMs;
}

static void lineGame(const u32 num, const char *const str)
{
	line(num);
	text(str);
	text(" game ");
	dec(g_beats);
	text(" AgbBg ");
	dec(g_testFrames);
	text(" gap ");
	dec(g_longestMs);
}

static void __attribute__((noreturn)) showStop(void)
{
	line(3);
	text("GAME STOPPED in ");
	text(g_steps[g_curStep]);
	line(4);
	const char str[2] = {g_lastType, '\0'};
	text(str);
	text(" ");
	hex(g_lastReg, 4);
	text(" = ");
	hex(g_lastVal, 4);
	text("  operation ");
	dec(g_ops);
	lineGame(5, "then:");
	// Nothing touches the radio anymore. Does the game continue?
	while(1)
	{
		const u32 start = clockMs();
		while(clockMs() - start < SCREEN_MS) lookAtGame();
		lineGame(6, "now: ");
		show();
	}
}

void radioTrace(const char type, const u32 reg, const u32 val)
{
	g_ops++;
	g_lastType = type;
	g_lastReg  = reg;
	g_lastVal  = val;
}

// Called while the driver waits for the next window.
void testWaiting(void)
{
	if(lookAtGame() >= STOP_MS && g_tracing) showStop();
}

// Slowly at first: 1 per window, then 16 and then as many as possible. The ID always has the same value.
static void testReads(void)
{
	u32 id = 0, wrong = 0, windows = 0;
	for(u32 i = 0; i < NUM_READS; i++)
	{
		if(i < 100 || (i < 1700 && i % 16 == 0))
		{
			const u32 beats = g_beats;
			while(g_beats == beats) testWaiting();
		}
		if(i == 1) g_longestMs = 0; // Nobody has looked while the chip started.
		if(i == 1700) windows = g_beats;
		const u32 val = radioTestRead(0x8000);
		if(i == 0) id = val;
		else if(val != id) wrong++;
	}
	windows = g_beats - windows;
	line(7);
	text("Reads OK, wrong: ");
	dec(wrong);
	text("  per window: ");
	dec((NUM_READS - 1700) / (windows != 0 ? windows : 1));
	show();
}

// If the console hangs, the screen still shows where.
static void beforeStep(const DsRadioStep step)
{
	g_curStep = step;
	line(2);
	text("Doing: ");
	text(g_steps[step]);
	show();
	sleepMs(200);
	if(step == DS_RADIO_RAM) testReads();
}

static void showRegisters(const u32 num)
{
	const DsRadioInfo *const info = dsRadioGetInfo();
	line(num);
	text("ID ");
	hex(info->id, 4);
	text("  baseband ");
	hex(info->baseband, 2);
	text(" (");
	dec(info->bbDifferent);
	text(")");
	text("  RF type ");
	dec(info->rfType);
	line(num + 1);
	text("MAC ");
	for(u32 i = 0; i < 6; i++) hex(info->mac[i], 2);
	line(num + 2);
	text("switch ");
	hex(REG16(0x47014), 4);
	text(" ");
	hex(REG16(0x47028), 4);
	text("  power ");
	hex(REG8(0x40180), 2);
	line(num + 3);
	text("pins ");
	hex(info->rfPins, 4);
	text(" status ");
	hex(info->rfStatus, 4);
	text(" power ");
	hex(info->powerState, 4);
	text(" tx ");
	hex(info->txBusy, 4);
}

void __attribute__((noreturn)) radioTestMain(void *arg)
{
	linkThreadStart(arg);

	line(0);
	text("DS radio test 7");
	line(1);
	text("before: switch ");
	hex(REG16(0x47014), 4);
	text(" ");
	hex(REG16(0x47028), 4);
	text("  power ");
	hex(REG8(0x40180), 2);

	// The first part of the intro doesn't count. Wait for it, up to a minute.
	line(2);
	text("Waiting for a Pokemon game");
	show();
	const u32 begin = clockMs();
	while(g_beats < 300 && clockMs() - begin < 60000) lookAtGame();
	g_tracing   = g_beats >= 300;
	g_longestMs = 0;
	const u32 res = radioStart(beforeStep);
	if(res != DS_RADIO_OK)
	{
		line(2);
		text("FAILED: ");
		text(g_steps[res]);
		showRegisters(3);
		while(1)
		{
			show();
			sleepMs(SCREEN_MS);
		}
	}

	g_curStep = DS_RADIO_OK;
	line(2);
	text("Radio works, looking for the other one");
	u8 from[6];
	bool hasPeer = false, waiting = false, answer = false;
	u32 num = 0, good = 0, lost = 0, wrong = 0, sumUs = 0, minUs = ~0u, maxUs = 0;
	u32 pingTime = 0, ms = 0, lastHello = 0, lastScreen = 0, lastPeer = 0, rest = 0, lastTicks = ticks(), hellos = 0;
	static Packet out, pong, in;
	for(u32 i = 0; i < PING_SIZE / 4 - 2; i++) out.fill[i] = i * 0x01234567u;
	while(1)
	{
		const u32 now = ticks();
		rest += now - lastTicks;
		lastTicks = now;
		ms   += rest / TICKS_PER_MS;
		rest %= TICKS_PER_MS;

		for(u32 size; (size = dsRadioReceive(from, &in)) != 0;)
		{
			if(size != sizeof(in)) { wrong++; continue; }
			hasPeer  = true;
			lastPeer = ms;
			if(in.type == HELLO) hellos++;
			else if(in.type == PING)
			{
				pong = in;
				pong.type = PONG;
				answer = true;
			}
			else if(in.type == PONG && waiting && in.num == num)
			{
				const u32 us = (ticks() - pingTime) / (TICKS_PER_MS / 1000);
				bool ok = true;
				for(u32 i = 0; i < PING_SIZE / 4 - 2; i++) ok = ok && in.fill[i] == i * 0x01234567u;
				if(!ok) wrong++;
				waiting = false;
				good++;
				sumUs += us;
				if(us < minUs) minUs = us;
				if(us > maxUs) maxUs = us;
			}
		}
		if(hasPeer && ms - lastPeer > PEER_MS) hasPeer = waiting = answer = false;
		if(waiting && ticks() - pingTime > ANSWER_MS * TICKS_PER_MS)
		{
			waiting = false;
			lost++;
		}

		if(dsRadioCanSend())
		{
			if(answer)
			{
				answer = false;
				dsRadioSend(&pong, sizeof(pong));
			}
			else if(ms - lastHello >= HELLO_MS)
			{
				lastHello = ms;
				out.type = HELLO;
				dsRadioSend(&out, sizeof(out));
			}
			else if(hasPeer && !waiting)
			{
				out.type = PING;
				out.num  = ++num;
				if(dsRadioSend(&out, sizeof(out)))
				{
					waiting  = true;
					pingTime = ticks();
				}
			}
		}

		if(ms - lastScreen >= SCREEN_MS && !waiting && !answer)
		{
			lastScreen = ms;
			const DsRadioInfo *const info = dsRadioGetInfo();
			showRegisters(3);
			line(10);
			text("Packets of other networks: ");
			dec(info->foreign);
			line(8);
			text("Sent: ");
			dec(info->sent);
			text("  failed: ");
			dec(info->failed);
			text("  status ");
			hex(info->lastStatus, 4);
			line(9);
			text("Buffer problems: ");
			dec(info->damaged);
			text("  broken: ");
			dec(info->broken);
			text("  stuck: ");
			dec(info->stuck);
			line(11);
			text(hasPeer ? "OTHER CONSOLE FOUND" : "Other console: not found");
			line(12);
			text("Hellos: ");
			dec(hellos);
			text("  packets: ");
			dec(info->received);
			line(13);
			text("There and back: ");
			dec(good);
			text("  lost: ");
			dec(lost);
			line(14);
			text("Wrong data: ");
			dec(wrong);
			line(15);
			if(good != 0)
			{
				text("Time in us: ");
				dec(sumUs / good);
				text("  min ");
				dec(minUs);
				text("  max ");
				dec(maxUs);
			}
			lineGame(17, "");
			line(16);
			text("Seconds: ");
			dec(ms / 1000);
			show();
		}
	}
}
