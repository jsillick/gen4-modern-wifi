// SPDX-License-Identifier: GPL-3.0-or-later
// The ARM7 side: stands in for a game (mode 2) or for the host of the core (mode 1, ds_wifi.h).
#include "shared.h"
#include "ds_wifi.h"
#define R16(a) (*(volatile uint16_t*)(a))
#define R32(a) (*(volatile uint32_t*)(a))
void halt(void); void keys(void);
static DswHeader* core(void) { return (DswHeader*)TP->core; }

void vblank(void) // Called through the table of the interrupt handler, which the core replaces in mode 2.
{
	TP->frames7++;
	if(TP->mode != 1) return;
	const uint32_t start = R16(0x04000006);
	core()->run(DSW_RUN(1, 200));
	if(core()->shared->netMagic == DSW_NET_MAGIC) core()->shared->netCheck();
	const uint32_t end = R16(0x04000006), lines = end >= start ? end - start : end + 263 - start;
	if(lines > TP->maxLines) TP->maxLines = lines;
}
// ---- Mode 3: The DS radio sends beacons like a console that hosts a local session, and receives those of others ----
#define WIFI(r) R16(0x04800000 + (r))
#define WRAM(a) R16(0x04804000 + (a))
#define RX_BEGIN 0x0C00
#define RX_END   0x1F60
static uint32_t rxPos = RX_BEGIN;
static uint16_t rx(uint32_t offset) { uint32_t a = rxPos + offset; if(a >= RX_END) a -= RX_END - RX_BEGIN; return WRAM(a & ~1u); }
static void radioInit(void)
{
	R16(0x04000304) = 3; R16(0x04000206) = 0x30;
	WIFI(0x36) = 0; // DS mode: the radio's own power switch
	WIFI(0x04) = 0; WIFI(0x04) = 0x6000; WIFI(0x04) = 1;
	const uint16_t *const mac = (const uint16_t*)TP->mac;
	for(int i = 0; i < 3; i++) { WIFI(0x18 + 2 * i) = mac[i]; WIFI(0x20 + 2 * i) = mac[i]; }
	WIFI(0x06) = 3; WIFI(0x40) = 0x8000; // Always on
	for(int i = 0; i < 2; i++) { WIFI(0x17E) = TP->rf[i]; WIFI(0x17C) = TP->rf[i] >> 16; }
	WIFI(0x50) = 0x4000 + RX_BEGIN; WIFI(0x52) = 0x4000 + RX_END; WIFI(0x56) = RX_BEGIN / 2; WIFI(0x5A) = RX_BEGIN / 2;
	WIFI(0xD0) = 0x0FFF; WIFI(0x30) = 0x8001;
	static const uint16_t head[12] = {0, 0, 0, 0, 0x000A, 0, 0x0080, 0, 0xFFFF, 0xFFFF, 0xFFFF, 0};
	for(int i = 0; i < 12; i++) WRAM(2 * i) = head[i];
	for(int i = 0; i < 3; i++) { WRAM(22 + 2 * i) = mac[i]; WRAM(28 + 2 * i) = mac[i]; }
	WRAM(34) = 0; for(int i = 36; i < 44; i += 2) WRAM(i) = 0;
	WRAM(44) = 100; WRAM(46) = 0x0021; WRAM(48) = 0x0400; WRAM(50) = 'T' | 'E' << 8; WRAM(52) = 'S' | 'T' << 8;
	WRAM(10) = 54 - 12 + 4;                                  // Length with checksum
	WIFI(0x8C) = 100; WIFI(0x11C) = 100; WIFI(0x80) = 0x8000; // Interval, beacon slot
	WIFI(0xE8) = 1; WIFI(0xEA) = 1;
}
static void radioCheck(void)
{
	for(int n = 0; n < 8 && WIFI(0x54) != rxPos / 2; n++)
	{
		const uint32_t size = rx(8);
		if((rx(12) & 0xFC) == 0x80)
		{
			TP->beacons++;
			for(int i = 0; i < 3; i++) { const uint16_t v = rx(12 + 10 + 2 * i); TP->peer[2 * i] = v; TP->peer[2 * i + 1] = v >> 8; }
		}
		rxPos += (12 + size + 3) & ~3u; if(rxPos >= RX_END) rxPos -= RX_END - RX_BEGIN;
		WIFI(0x5A) = rxPos / 2;
	}
}
static void publish(void)
{
	DswShared *const s = core()->shared;
	TP->connected = s->connected; TP->failures = s->failures; TP->coreFrames = s->frames;
	for(int i = 0; i < 4; i++) TP->ip[i] = s->ip[i];
	if(s->connected && TP->firstConnected == 0) TP->firstConnected = TP->frames7;
}
void main7(void)
{
	R16(0x04000304) = 0x0001;
	if(TP->mode == 1)
	{
		// What launcherMain() does for the hardware.
		R32(0x04004008) = R32(0x04004008) | 1u<<31 | 1u<<19 | 1u<<22 | 1u<<23;
		R16(0x04004020) = 1; R16(0x04004004) |= 7;
		DswShared *const s = core()->shared;
		for(int i = 0; i < 16; i++) s->random[i] = 0x12345678u * (i + 1) ^ R16(0x04000006);
		for(int i = 0; i < 32; i++) { s->networks[1].ssid[i] = TP->ssid[i]; s->networks[1].pmk[i] = TP->pmk[i]; }
		s->networks[1].ssidSize = TP->ssidSize;
		s->offline = 0;
	}
	if(TP->mode == 3) radioInit();
	R16(0x04000004) = 1<<3; R32(0x04000210) = 1; R32(0x04000214) = ~0u; R32(0x04000208) = 1;
	TP->running = 1;
	uint32_t last = 0;
	while(1)
	{
		halt(); TP->halts++;
		if(TP->frames7 == last) continue;
		last = TP->frames7;
		keys(); // Early in each frame, like a game.
		if(TP->mode == 2)
		{
			// The part of game_wm.c that sees a game's scan for an access point. That needs a real game.
			if(last > 400 && !TP->wanted) { TP->wanted = 1; core()->shared->netWanted = 1; }
		}
		if(TP->mode == 3) radioCheck();
		else if(TP->mode != 0) publish();
	}
}
