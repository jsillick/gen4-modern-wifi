// SPDX-License-Identifier: GPL-3.0-or-later
// Finds out if the radio of the DS works while a GBA game runs. Two consoles with this look for each other and then send
// packets back and forth. Everything is on the bottom screen, so a photo is enough to see how far it got.

#include "types.h"
#include "svc.h"
#include "mem_map.h"
#include "message.h"
#include "game_link.h"
#include "gba_wifi.h"
#include "gba_host.h"
#include "wifi/wifi.h"
#include "ds_radio.h"

#define CHANNEL        (7u)
#define LINE_SIZE      (41u)
#define NUM_LINES      (18u)
#define HELLO_MS       (100u)
#define ANSWER_MS      (20u)
#define SCREEN_MS      (1000u)
#define PEER_MS        (3000u)
#define PING_SIZE      (128u)

#define REG8(offset)   (*(const vu8*)(IO_COMMON_BASE + (offset)))
#define REG16(offset)  (*(const vu16*)(IO_COMMON_BASE + (offset)))

extern const GbwData __data__;
extern const u8 g_wifiCode[];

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

static u32 getMs(void)
{
	return (u32)(svcGetSystemTick() / TICKS_PER_MS);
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
	"everything is ready", "1 calibration data", "2 switch the antenna", "3 radio ID", "4 radio RAM",
	"5 baseband chip", "6 RF chip", "7 settings", "8 receiver"
};

// If the console hangs, the screen still shows where.
static void beforeStep(const DsRadioStep step)
{
	line(2);
	text("Doing: ");
	text(g_steps[step]);
	show();
	sleepMs(200);
}

// Our normal Wi-Fi code starts the firmware of the Atheros chip. It never gets as far as connecting to something.
static u32 noPacket(void *packet)
{
	(void)packet;
	return 0;
}

static void ignorePacket(const void *packet, u32 size)
{
	(void)packet;
	(void)size;
}

static const GbaApi *g_wifi = NULL;

static void prepare(const u32 way)
{
	if(g_wifi == NULL)
	{
		static DswNetwork networks[DSW_MAX_NETWORKS]; // One that doesn't exist. It needs one to start.
		networks[0].ssid[0]  = '?';
		networks[0].ssidSize = 1;
		GbaHost host = {.ioBase = IO_COMMON_BASE, .getTicks = ticks, .ticksPerMs = TICKS_PER_MS, .networks = networks,
		                .firmware = __data__.firmware, .firmwareSize = __data__.firmwareSize,
		                .peerSend = noPacket, .peerReceive = ignorePacket};
		for(u32 i = 0; i < 16; i++) host.random[i] = __data__.random[i];
		g_wifi = ((GbaStartFunc)(uintptr_t)g_wifiCode)(&host);
	}

	const GbaState *const s = g_wifi->state;
	const u32 start = getMs();
	while(s->failures == 0 && !s->stopped && getMs() - start < 15000)
	{
		if(s->step == WIFI_STEP_SCAN || (way == 0 && s->step >= WIFI_STEP_SERVICES)) break;
		g_wifi->run(1000);
	}

	line(7);
	text("Atheros: step ");
	dec(s->step);
	text("  error ");
	dec(s->error);
	text(" in ");
	dec(s->errorStep);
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

// One line for each way to connect the baseband chip.
static void showWays(const u32 num)
{
	const DsRadioInfo *const info = dsRadioGetInfo();
	for(u32 i = 0; i < DS_RADIO_NUM_WAYS; i++)
	{
		const DsRadioWay *const way = &info->ways[i];
		line(num + i);
		if(!way->tried) continue;
		dec(i);
		text(": sw ");
		hex(way->iface, 1);
		text(" ");
		hex(way->nrst, 1);
		text(" clk ");
		dec(way->clock);
		text(" bb ");
		hex(way->baseband[0], 2);
		text(" ");
		hex(way->baseband[1], 2);
		text(" pins ");
		hex(way->rfPins, 4);
	}
}

void __attribute__((noreturn)) radioTestMain(void *arg)
{
	linkThreadStart(arg);

	line(0);
	text("DS radio test 4");
	line(1);
	text("before: switch ");
	hex(REG16(0x47014), 4);
	text(" ");
	hex(REG16(0x47028), 4);
	text("  power ");
	hex(REG8(0x40180), 2);

	const DsRadioHost host = {IO_COMMON_BASE, sleepUs, getMs, beforeStep, prepare};
	const u32 res = dsRadioStart(&host, __data__.calibration, CHANNEL);
	if(res != DS_RADIO_OK)
	{
		line(2);
		text("FAILED: ");
		text(g_steps[res]);
		showRegisters(3);
		showWays(8);
		// Unknown registers for the local wireless of the DS. Could hang, so everything else is on the screen already.
		line(14);
		text("Reading MP registers");
		show();
		sleepMs(1000);
		line(14);
		text("MP ");
		for(u32 i = 0; i < 6; i++)
		{
			hex(REG16(0x65000 + i * 2), 4);
			text(" ");
		}
		while(1)
		{
			show();
			sleepMs(SCREEN_MS);
		}
	}

	line(2);
	text("Radio works, looking for the other one");
	u8 peer[6] = {0}, from[6];
	bool hasPeer = false, waiting = false, answer = false;
	u32 num = 0, good = 0, lost = 0, wrong = 0, sumUs = 0, minUs = ~0u, maxUs = 0;
	u32 pingTime = 0, ms = 0, lastHello = 0, lastScreen = 0, lastPeer = 0, rest = 0, lastTicks = ticks(), hellos = 0, way = 0;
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
			for(u32 i = 0; i < 6; i++) peer[i] = from[i];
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
				dsRadioSend(peer, &pong, sizeof(pong));
			}
			else if(ms - lastHello >= HELLO_MS)
			{
				lastHello = ms;
				out.type = HELLO;
				dsRadioSend(NULL, &out, sizeof(out));
			}
			else if(hasPeer && !waiting)
			{
				out.type = PING;
				out.num  = ++num;
				if(dsRadioSend(peer, &out, sizeof(out)))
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
			line(17);
			text("Way ");
			for(u32 i = 0; i < DS_RADIO_NUM_WAYS; i++) if(info->ways[i].tried) way = i;
			dec(way);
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
			line(16);
			text("Seconds: ");
			dec(ms / 1000);
			show();
		}
	}
}
