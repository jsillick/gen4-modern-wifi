// SPDX-License-Identifier: GPL-3.0-or-later
/*
    Local wireless over the network (option "tunneling", see ds_wifi_options.h).

    The game's wireless manager (WM) talks to its radio driver (WL) through requests, and WL tells WM about what
    happens on the air through indications. The host already answers the requests itself (ds_wifi_wl.h), because the
    Wi-Fi core has the radio. Here we answer the ones for local wireless instead, as if the other consoles were in
    reach of the radio, and carry what would go over the air in UDP packets to the consoles in our network that run
    this too. WM itself, and with it everything the game does for local wireless, stays as it is.

    - A parent (MLME_Start) sends its beacon (SSID, channel, game info) as a broadcast. Children see it in their scans.
    - A child joins (MLME_Join, Auth, Ass). The parent gives it an AID and tells its WM (Ass.ind).
    - Each MP sequence of the parent (MA_MP) goes to the children it polls. Each answers with the data that its WM set
      with MA_KeyData and tells its WM (MP.ind). The parent tells its WM which children answered (MP end).

    The layouts of the messages are those of the WL that Pokemon Diamond, Pearl, Platinum, HeartGold and SoulSilver
    use. wlRequest() runs in the game's WM thread and only takes over data. Everything else runs in the core (run(),
    onUdp()), which also sends the indications with WL's own functions (findWl()).
*/
#include <stdbool.h>
#include <string.h>
#include "ds_wifi_module.h"

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;

extern char __run_start__[], __run_end__[];

#ifndef TUNNEL_TEST
#define REG_IME       (*(volatile u32*)0x04000208)
#define GAME_PTR(addr) ((const u8*)(addr)) // An address in the game's memory.
#endif

#define PORT          (51717u)
#define MAGIC         (0x31544D47u) // "GMT1"
#define SEEN_MS       (3000u)       // A parent we haven't heard from for this long is gone.
#define CHILD_MS      (5000u)       // The same for a child.
#define WANTED_MS     (10000u)      // How long the core stays online after the game's last local wireless request.
#define MP_WAIT_MS    (40u)         // For the answers of the children.
#define MAX_DATA      (520u)
#define MAX_GAME_INFO (128u)
#define MAX_PARENTS   (4u)
#define MAX_AID       (15u)
#define ASS_FRAMES    (30u)         // The answer to MLME_Ass waits this long for the parent.
#define LINK_RSSI     (40u)

enum { T_BEACON = 1, T_ASS = 2, T_ASS_RESP = 3, T_DISASS = 4, T_MP = 5, T_REPLY = 6 };
enum { ROLE_NONE, ROLE_PARENT, ROLE_CHILD };

// Header of each packet: magic, type, 0, seq (16 bit), source MAC, destination MAC (FF... for all).
#define HDR_SIZE      (20u)

typedef struct
{
	u8 mac[6];
	u8 ip[4];
	u32 lastMs;
	u16 channel, period, ssidSize, infoSize;
	u8 ssid[32];
	u8 info[MAX_GAME_INFO];
} Parent;

static DswShared *g_shared;
static const DswServices *g_sv;
static u8 g_packet[HDR_SIZE + 16 + MAX_DATA];
static const u8 g_all[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static const u8 g_broadcast[4] = {255, 255, 255, 255};

// WL's own functions for indications, see findWl().
static struct
{
	u32 start;            // Of the code they were found in.
	u32 heap;             // First argument of both.
	u32 ctxVar, ctxOffset;
	void* (*alloc)(u32 heap, u32 size);
	void (*post)(u32 heap, void *msg);
} g_wl;

// Set in the WM thread, used by the core.
static volatile u32 g_role;
static volatile u32 g_lastWantedMs;
static bool g_everWanted;
static volatile bool g_wantedNow;
static volatile bool g_reset;

static struct
{
	u8 ssid[32];
	u16 ssidSize, channel, period;
	volatile u16 infoSize;
	u8 info[MAX_GAME_INFO];
	u32 nextBeaconMs;
	u16 seq;
} g_host;

static struct
{
	u8 mac[6];
	u8 ip[4];
	u32 lastMs;
	bool used;
} g_kids[MAX_AID + 1]; // By AID.

// The parent's MP sequence. 1: WM has asked for it, 2: sent, waiting for the answers.
static struct
{
	volatile u32 state;
	u16 flags, retry, txop, bitmap, p4, size, wmHeader, replySize;
	u8 data[MAX_DATA];
	u16 seq, waiting;
	u32 sentMs;
	u8 *ind;
	u32 count, entrySize;
} g_mp;

static Parent g_parents[MAX_PARENTS];

// The child.
static struct
{
	Parent parent;              // Joined (or joining).
	u16 aid;
	u32 lastMs;
	volatile u32 assState;      // 1: send the request, 2: sent, 3: answered.
	u16 *volatile assAnswer;    // Filled when the parent answers, before the host sends it to WM.
	volatile bool joined;
} g_child;

static struct
{
	volatile u16 size, wmHeader;
	u8 data[MAX_DATA];
} g_key;

static u32 get16(const u8 *p) { return p[0] | p[1]<<8; }
static u32 get32(const u8 *p) { return get16(p) | get16(p + 2)<<16; }
static void put16(u8 *p, u32 v) { p[0] = v; p[1] = v>>8; }
static void put32(u8 *p, u32 v) { put16(p, v); put16(p + 2, v>>16); }

static u32 lock(void)
{
	const u32 old = REG_IME;
	REG_IME = 0;
	return old;
}

static void unlock(u32 old)
{
	REG_IME = old;
}

static void copy(void *dst, const void *src, u32 size)
{
	memcpy(dst, src, size);
}

// --- WL's functions for indications ---------------------------------------------------------------------------------

#ifndef TUNNEL_TEST
static u32 branchTarget(const u32 *instr)
{
	const u32 *target = (const u32*)((u32)instr + 8 + ((int32_t)(*instr << 8) >> 6));
	return *target == 0xE51FF004 ? target[1] : (u32)target; // ldr pc, [pc, #-4]
}

static u32 armImmediate(u32 instr)
{
	const u32 rot = (instr >> 8 & 0xF) * 2, imm = instr & 0xFF;
	return rot == 0 ? imm : (imm >> rot | imm << (32 - rot));
}

// The function that sends Auth.ind: "ldr rX, [pc, #x]; ... ldr rY, [rX]; ... add r0, rY, #heap; mov r1, #24; bl alloc;
// ... mov r0, #0x84; strh r0, [r4, #12]; ... mov r1, r4; ... bl post". All indications are made like that.
static bool findAt(const u32 *p)
{
	const u32 *allocCall = NULL;
	for(const u32 *q = p - 1; q > p - 14; q--)
		if((*q >> 24) == 0xEB && q[-1] == 0xE3A01018) { allocCall = q; break; }
	if(allocCall == NULL) return false;

	u32 ctxVar = 0, ctxOffset = 0;
	for(const u32 *q = allocCall - 1; q > allocCall - 8; q--)
	{
		if((*q & 0xFFF0F000) == 0xE2800000 && ctxOffset == 0) ctxOffset = armImmediate(*q); // add r0, rX, #x
		if((*q & 0xFFFF0000) == 0xE59F0000) ctxVar = *(const u32*)((u32)q + 8 + (*q & 0xFFF)); // ldr rX, [pc, #x]
	}
	if(ctxVar == 0 || ctxOffset == 0) return false;

	for(const u32 *q = p + 2; q < p + 18; q++)
	{
		if(*q != 0xE1A01004) continue; // mov r1, r4
		for(const u32 *r = q + 1; r < q + 4; r++)
		{
			if((*r >> 24) != 0xEB) continue;
			g_wl.alloc     = (void*)branchTarget(allocCall);
			g_wl.post      = (void*)branchTarget(r);
			g_wl.ctxVar    = ctxVar;
			g_wl.ctxOffset = ctxOffset;
			return true;
		}
		return false;
	}
	return false;
}

// Once per place the host found the driver in. The driver is in the same code as the function it patched.
static bool findWl(void)
{
	u32 start = g_shared->wlStart, end = g_shared->wlEnd;
	if(start == 0) return false;
	if(start == g_wl.start) return g_wl.alloc != NULL;
	g_wl.start = start;
	g_wl.alloc = NULL;
	if(start >= 0x06000000 && start < 0x06040000) end = 0x06020000; // The host only checks the start of VRAM.
	for(const u32 *p = (const u32*)start; p < (const u32*)end - 2; p++)
		if(p[0] == 0xE3A00084 && p[1] == 0xE1C400BC && findAt(p)) return true; // mov r0, #0x84; strh r0, [r4, #12]
	return false;
}
#else
static bool findWl(void)
{
	return testFindWl(&g_wl.alloc, &g_wl.post);
}
#endif

static u32 heap(void)
{
#ifdef TUNNEL_TEST
	return 0;
#else
	return *(const u32*)g_wl.ctxVar + g_wl.ctxOffset;
#endif
}

// An indication with size halfwords of data (from +16). NULL if there's no memory.
static u8* newInd(u32 code, u32 size)
{
	if(!findWl()) return NULL;
	u8 *const ind = g_wl.alloc(heap(), 16 + 2 * size);
	if(ind == NULL) return NULL;
	memset(ind + 12, 0, 4 + 2 * size);
	put16(ind + 12, code);
	put16(ind + 14, size);
	return ind;
}

static void sendInd(u8 *ind)
{
	g_wl.post(heap(), ind);
}

static void dropKid(u32 aid, bool tell);
static void leaveParent(bool tell);

// --- Packets --------------------------------------------------------------------------------------------------------

static u8* startPacket(u32 type, u32 seq, const u8 dst[6])
{
	put32(g_packet, MAGIC);
	g_packet[4] = type;
	g_packet[5] = 0;
	put16(g_packet + 6, seq);
	copy(g_packet + 8, g_shared->wlMac, 6);
	copy(g_packet + 14, dst, 6);
	return g_packet + HDR_SIZE;
}

static void sendPacket(const u8 ip[4], const u8 *end)
{
	g_sv->udpSend(ip, PORT, g_packet, end - g_packet);
}

static void sendBeacon(void)
{
	u8 *p = startPacket(T_BEACON, g_host.seq++, g_all);
	put16(p, g_host.channel);
	put16(p + 2, g_host.period);
	put16(p + 4, g_host.ssidSize);
	const u32 infoSize = g_host.infoSize;
	put16(p + 6, infoSize);
	copy(p + 8, g_host.ssid, 32);
	copy(p + 40, g_host.info, infoSize);
	sendPacket(g_broadcast, p + 40 + infoSize);
}

static void sendDisass(const u8 ip[4], const u8 mac[6])
{
	u8 *p = startPacket(T_DISASS, 0, mac);
	put16(p, 3); // Leaving.
	sendPacket(ip, p + 2);
}

// --- Indications ----------------------------------------------------------------------------------------------------

// Parent: a child has joined (Ass.ind) or left (Disass.ind).
static void indAss(const u8 mac[6], u32 aid)
{
	u8 *const ind = newInd(0x86, 21);
	if(ind == NULL) return;
	copy(ind + 16, mac, 6);
	put16(ind + 22, aid);
	put16(ind + 24, g_host.ssidSize);
	copy(ind + 26, g_host.ssid, 32);
	sendInd(ind);
}

static void indDisass(const u8 mac[6])
{
	u8 *const ind = newInd(0x88, 4);
	if(ind == NULL) return;
	copy(ind + 16, mac, 6);
	put16(ind + 22, 3);
	sendInd(ind);
}

// Child: the parent is gone.
static void indBeaconLost(const u8 mac[6])
{
	u8 *const ind = newInd(0x8B, 3);
	if(ind == NULL) return;
	copy(ind + 16, mac, 6);
	sendInd(ind);
}

// --- Parent ---------------------------------------------------------------------------------------------------------

static void dropKid(u32 aid, bool tell)
{
	if(!g_kids[aid].used) return;
	g_kids[aid].used = false;
	if(tell) indDisass(g_kids[aid].mac);
}

static void onAss(const u8 ip[4], const u8 *src, const u8 *p, u32 size)
{
	if(g_role != ROLE_PARENT || size < 34) return;
	u32 aid = 0, status = 0;
	if(get16(p) != g_host.ssidSize || memcmp(p + 2, g_host.ssid, g_host.ssidSize) != 0) status = 1;
	else
	{
		for(u32 i = 1; i <= MAX_AID && aid == 0; i++)
			if(g_kids[i].used && memcmp(g_kids[i].mac, src, 6) == 0) aid = i;
		for(u32 i = 1; i <= MAX_AID && aid == 0; i++)
			if(!g_kids[i].used) aid = i;
		if(aid == 0) status = 17; // Full.
	}
	if(aid != 0)
	{
		const bool known = g_kids[aid].used;
		copy(g_kids[aid].mac, src, 6);
		copy(g_kids[aid].ip, ip, 4);
		g_kids[aid].lastMs = g_sv->getMs();
		g_kids[aid].used = true;
		if(!known) indAss(src, aid);
	}

	u8 *const q = startPacket(T_ASS_RESP, 0, src);
	put16(q, status);
	put16(q + 2, aid);
	sendPacket(ip, q + 4);
}

// The answer to the MP sequence for WM, like WL makes it (MA_MP): entries in the order of the AIDs.
static bool prepareMp(void)
{
	g_mp.count = 0;
	for(u32 i = 1; i <= MAX_AID; i++) if(g_mp.bitmap & 1u<<i) g_mp.count++;
	g_mp.entrySize = (g_mp.replySize + 9) & ~1u;
	u8 *const ind = newInd(0x184, (g_mp.entrySize * g_mp.count + 11) / 2);
	if(ind == NULL) return false;
	put16(ind + 16, g_mp.bitmap); // Who hasn't answered yet.
	put16(ind + 20, g_mp.count);
	put16(ind + 22, g_mp.entrySize);
	u8 *entry = ind + 26;
	for(u32 i = 1; i <= MAX_AID; i++)
	{
		if(!(g_mp.bitmap & 1u<<i)) continue;
		put16(entry, 0xFFFF);
		put16(entry + 4, i);
		entry += g_mp.entrySize;
	}
	g_mp.ind = ind;
	return true;
}

static void finishMp(void)
{
	put16(g_mp.ind + 16, g_mp.waiting);
	sendInd(g_mp.ind);
	g_mp.ind = NULL;
	g_mp.state = 0;
}

static void sendMp(void)
{
	if(!prepareMp()) return; // Try again in the next run.
	g_mp.seq++;
	g_mp.waiting = g_mp.bitmap;
	for(u32 i = 1; i <= MAX_AID; i++)
	{
		if(!(g_mp.bitmap & 1u<<i)) continue;
		if(!g_kids[i].used) continue;
		u8 *p = startPacket(T_MP, g_mp.seq, g_kids[i].mac);
		put16(p, g_mp.txop);
		put16(p + 2, g_mp.bitmap);
		put16(p + 4, g_mp.wmHeader);
		put16(p + 6, g_mp.size);
		copy(p + 8, g_mp.data, g_mp.size);
		sendPacket(g_kids[i].ip, p + 8 + g_mp.size);
	}
	g_mp.sentMs = g_sv->getMs();
	g_mp.state = 2;
	if(g_mp.count == 0) finishMp();
}

static void onReply(const u8 *src, u32 seq, const u8 *p, u32 size)
{
	if(g_role != ROLE_PARENT || g_mp.state != 2 || seq != g_mp.seq || size < 6) return;
	const u32 aid = get16(p), length = get16(p + 4);
	if(aid == 0 || aid > MAX_AID || !g_kids[aid].used || memcmp(g_kids[aid].mac, src, 6) != 0) return;
	g_kids[aid].lastMs = g_sv->getMs();
	if(!(g_mp.waiting & 1u<<aid) || size < 6 + length) return;

	u8 *entry = g_mp.ind + 26;
	for(u32 i = 1; i < aid; i++) if(g_mp.bitmap & 1u<<i) entry += g_mp.entrySize;
	const u32 body = (length + 2 > g_mp.entrySize - 8 ? g_mp.entrySize - 8 : length + 2);
	put16(entry, body);
	entry[2] = LINK_RSSI;
	entry[3] = LINK_RSSI;
	put16(entry + 8, get16(p + 2));
	copy(entry + 10, p + 6, body - 2);
	g_mp.waiting &= ~(1u<<aid);
	if(g_mp.waiting == 0) finishMp();
}

static void runParent(u32 now)
{
	if((int32_t)(now - g_host.nextBeaconMs) >= 0)
	{
		g_host.nextBeaconMs = now + (g_host.period < 50 ? 50 : g_host.period);
		sendBeacon();
	}
	for(u32 i = 1; i <= MAX_AID; i++)
		if(g_kids[i].used && now - g_kids[i].lastMs > CHILD_MS) dropKid(i, true);

	if(g_mp.state == 1) sendMp();
	else if(g_mp.state == 2 && now - g_mp.sentMs >= MP_WAIT_MS) finishMp();
}

// --- Child ----------------------------------------------------------------------------------------------------------

static void onBeacon(const u8 ip[4], const u8 *src, const u8 *p, u32 size)
{
	if(size < 40 || get16(p + 4) > 32 || get16(p + 6) > MAX_GAME_INFO || size < 40 + get16(p + 6)) return;
	if(memcmp(src, g_shared->wlMac, 6) == 0) return;
	const u32 now = g_sv->getMs();
	Parent *slot = NULL;
	for(u32 i = 0; i < MAX_PARENTS && slot == NULL; i++)
		if(memcmp(g_parents[i].mac, src, 6) == 0) slot = &g_parents[i];
	for(u32 i = 0; i < MAX_PARENTS && slot == NULL; i++)
		if(g_parents[i].lastMs == 0 || now - g_parents[i].lastMs > SEEN_MS) slot = &g_parents[i];
	if(slot == NULL) return;

	const u32 old = lock();
	copy(slot->mac, src, 6);
	copy(slot->ip, ip, 4);
	slot->lastMs   = now;
	slot->channel  = get16(p);
	slot->period   = get16(p + 2);
	slot->ssidSize = get16(p + 4);
	slot->infoSize = get16(p + 6);
	copy(slot->ssid, p + 8, 32);
	copy(slot->info, p + 40, slot->infoSize);
	unlock(old);
	if(g_child.joined && memcmp(g_child.parent.mac, src, 6) == 0) g_child.lastMs = now;
}

static void onAssResp(const u8 *src, const u8 *p, u32 size)
{
	if(size < 4 || g_child.assState != 2 || memcmp(src, g_child.parent.mac, 6) != 0) return;
	u16 *const answer = g_child.assAnswer;
	if(answer != NULL)
	{
		const u32 status = get16(p);
		answer[2] = 0;          // Result.
		answer[3] = status;
		answer[4] = get16(p + 2);
		if(status == 0)
		{
			g_child.aid    = get16(p + 2);
			g_child.joined = true;
			g_child.lastMs = g_sv->getMs();
		}
	}
	g_child.assState = 3;
}

// The parent's MP sequence: give it to WM like WL does (MP.ind) and answer it if we're polled.
static void onMp(const u8 ip[4], const u8 *src, u32 seq, const u8 *p, u32 size)
{
	if(g_role != ROLE_CHILD || !g_child.joined || memcmp(src, g_child.parent.mac, 6) != 0 || size < 8) return;
	const u32 txop = get16(p), bitmap = get16(p + 2), length = get16(p + 6);
	if(size < 8 + length || length > MAX_DATA) return;
	g_child.lastMs = g_sv->getMs();
	const bool polled = (bitmap & 1u<<g_child.aid) != 0;

	if(polled)
	{
		const u32 old = lock();
		const u32 keySize = g_key.size;
		u8 *q = startPacket(T_REPLY, seq, src);
		put16(q, g_child.aid);
		put16(q + 2, g_key.wmHeader);
		put16(q + 4, keySize);
		copy(q + 6, g_key.data, keySize);
		unlock(old);
		sendPacket(ip, q + 6 + keySize);
	}

	// From +16: the frame as the radio received it (WMMpRecvBuf).
	u8 *const ind = newInd(0x182, (length + 2 + 49) / 2);
	if(ind == NULL) return;
	u8 *const buf = ind + 16;
	put16(buf + 6, length + 2);
	put16(buf + 8, polled ? 0x2000 : 0);
	put16(buf + 14, LINK_RSSI<<8 | 0x14);
	put16(buf + 20, 0x0228);    // Data + CF-Poll, from the parent.
	static const u8 multicast[6] = {0x03, 0x09, 0xBF, 0x00, 0x00, 0x00};
	copy(buf + 24, multicast, 6);
	copy(buf + 30, src, 6);
	copy(buf + 36, src, 6);
	put16(buf + 42, seq<<4);
	put16(buf + 44, txop);
	put16(buf + 46, bitmap);
	put16(buf + 48, get16(p + 4));
	copy(buf + 50, p + 8, length);
	sendInd(ind);
}

static void leaveParent(bool tell)
{
	if(g_child.joined && tell) indBeaconLost(g_child.parent.mac);
	g_child.joined = false;
	g_child.assState = 0;
}

static void runChild(u32 now)
{
	if(g_child.assState == 1)
	{
		u8 *p = startPacket(T_ASS, 0, g_child.parent.mac);
		put16(p, g_child.parent.ssidSize);
		copy(p + 2, g_child.parent.ssid, 32);
		sendPacket(g_child.parent.ip, p + 34);
		g_child.assState = 2;
	}
	if(g_child.joined && now - g_child.lastMs > SEEN_MS) leaveParent(true);
}

static void onDisass(const u8 *src)
{
	if(g_role == ROLE_PARENT)
	{
		for(u32 i = 1; i <= MAX_AID; i++)
			if(g_kids[i].used && memcmp(g_kids[i].mac, src, 6) == 0) dropKid(i, true);
	}
	else if(g_child.joined && memcmp(g_child.parent.mac, src, 6) == 0) leaveParent(true);
}

// --- Core side ------------------------------------------------------------------------------------------------------

static void onUdp(const u8 srcIp[4], const u8 *data, u32 size)
{
	if(size < HDR_SIZE || get32(data) != MAGIC) return;
	const u8 *const src = data + 8, *const dst = data + 14;
	if(memcmp(dst, g_all, 6) != 0 && memcmp(dst, g_shared->wlMac, 6) != 0) return;
	const u32 seq = get16(data + 6);
	const u8 *const p = data + HDR_SIZE;
	size -= HDR_SIZE;
	switch(data[4])
	{
		case T_BEACON:   onBeacon(srcIp, src, p, size); break;
		case T_ASS:      onAss(srcIp, src, p, size); break;
		case T_ASS_RESP: onAssResp(src, p, size); break;
		case T_DISASS:   onDisass(src); break;
		case T_MP:       onMp(srcIp, src, seq, p, size); break;
		case T_REPLY:    onReply(src, seq, p, size); break;
	}
}

// Everything that ends when WM resets the driver.
static void resetAll(void)
{
	for(u32 i = 1; i <= MAX_AID; i++)
	{
		if(g_kids[i].used) sendDisass(g_kids[i].ip, g_kids[i].mac);
		g_kids[i].used = false;
	}
	if(g_child.joined) sendDisass(g_child.parent.ip, g_child.parent.mac);
	g_child.joined   = false;
	g_child.assState = 0;
	if(g_mp.ind != NULL) finishMp();
	g_mp.state = 0;
}

static void run(void)
{
	const u32 now = g_sv->getMs();
	if(g_wantedNow)
	{
		g_wantedNow = false;
		g_lastWantedMs = now;
		g_everWanted = true;
	}
	const bool busy = g_role != ROLE_NONE;
	g_shared->localWanted = (busy || (g_everWanted && now - g_lastWantedMs < WANTED_MS)) ? 1 : 0;
	if(g_reset)
	{
		g_reset = false;
		resetAll();
	}
	if(g_sv->getIp() == NULL) return;

	if(g_role == ROLE_PARENT)     runParent(now);
	else if(g_role == ROLE_CHILD) runChild(now);
}

// --- WM thread ------------------------------------------------------------------------------------------------------

// MLME_Scan: the parents we have heard from on the channels the game asks for. One per answer, like WL.
static u32 onScan(u16 *msg, u16 *answer)
{
	const u8 *const req = (const u8*)msg;
	const u32 now = g_sv->getMs();
	static u32 next = 0;
	for(u32 n = 0; n < MAX_PARENTS; n++)
	{
		Parent *const parent = &g_parents[(next + n) % MAX_PARENTS];
		if(parent->lastMs == 0 || now - parent->lastMs > SEEN_MS) continue;
		if(memcmp(req + 16, g_all, 6) != 0 && memcmp(req + 16, parent->mac, 6) != 0) continue;
		// Each console picks its own channel, and a scan only gets one parent. Over the network the channel means
		// nothing, so every parent is on each channel the game scans, the one in the answer.
		if(req[58] == 0) continue;
		next = (next + n + 1) % MAX_PARENTS;

		u8 *const d = (u8*)answer + 10; // WMBssDesc.
		const u32 old = lock();
		memset(d, 0, 64);
		put16(d, (64 + parent->infoSize + 1) / 2);
		put16(d + 2, LINK_RSSI);
		copy(d + 4, parent->mac, 6);
		put16(d + 10, parent->ssidSize);
		copy(d + 12, parent->ssid, 32);
		put16(d + 44, 0x0021);       // ESS, short preamble.
		put16(d + 46, 0x0003);       // Basic rates 1 and 2 Mbit/s.
		put16(d + 48, 0x0003);
		put16(d + 50, parent->period);
		put16(d + 52, 1);
		put16(d + 54, req[58]);
		put16(d + 60, parent->infoSize);
		copy(d + 64, parent->info, parent->infoSize);
		unlock(old);
		answer[4] = 1;
		return 1 + 2;
	}
	return 0; // Nothing: the host answers as without us.
}

static u32 onJoin(u16 *msg, u16 *answer)
{
	const u8 *const bssid = (const u8*)msg + 24;
	const u32 now = g_sv->getMs();
	for(u32 i = 0; i < MAX_PARENTS; i++)
	{
		Parent *const parent = &g_parents[i];
		if(parent->lastMs == 0 || now - parent->lastMs > SEEN_MS || memcmp(parent->mac, bssid, 6) != 0) continue;
		const u32 old = lock();
		g_child.parent   = *parent;
		g_child.joined   = false;
		g_child.assState = 0;
		unlock(old);
		g_role = ROLE_CHILD;
		answer[2] = 0;
		answer[3] = 0;
		return 1 + 1;
	}
	return 0;
}

static u32 onAuth(u16 *msg, u16 *answer)
{
	if(g_role != ROLE_CHILD || memcmp((const u8*)msg + 16, g_child.parent.mac, 6) != 0) return 0;
	answer[2] = 0;
	answer[3] = 0;
	return 1 + 1;
}

static u32 onAssRequest(u16 *msg, u16 *answer)
{
	if(g_role != ROLE_CHILD || memcmp((const u8*)msg + 16, g_child.parent.mac, 6) != 0) return 0;
	answer[2] = 12; // Timeout, unless the parent answers in time (onAssResp()).
	answer[3] = 0;
	answer[4] = 0;
	g_child.assAnswer = answer;
	g_child.assState  = 1;
	return 1 + ASS_FRAMES;
}

static void onStart(const u16 *msg)
{
	const u8 *const req = (const u8*)msg;
	const u32 old = lock();
	g_host.ssidSize = get16(req + 16) > 32 ? 32 : get16(req + 16);
	copy(g_host.ssid, req + 18, 32);
	g_host.period  = get16(req + 50);
	g_host.channel = get16(req + 54);
	u32 infoSize = get16(req + 60);
	if(infoSize > MAX_GAME_INFO) infoSize = MAX_GAME_INFO;
	const u8 *const info = GAME_PTR(get32(req + 62));
	if(info != NULL) copy(g_host.info, info, infoSize);
	g_host.infoSize = (info != NULL ? infoSize : 0);
	g_host.nextBeaconMs = g_sv->getMs();
	for(u32 i = 1; i <= MAX_AID; i++) g_kids[i].used = false;
	g_mp.state = 0;
	unlock(old);
	g_role = ROLE_PARENT;
}

// MA_MP: keep it for the core. Flag bit 15: the values whose bit (2, 4, 8, 16) is clear stay as they were.
static u32 onMpRequest(u16 *msg, u16 *answer)
{
	if(g_role != ROLE_PARENT) return 0;
	if(g_mp.state != 0)
	{
		answer[2] = 8; // Busy, like WL.
		return 1;
	}
	const u32 flags = msg[8];
	const bool keep = (flags & 0x8000) != 0;
	if(!keep || (flags & 2))  g_mp.txop = msg[10];
	if(!keep || (flags & 4))  g_mp.bitmap = msg[11];
	if(!keep || (flags & 8))  g_mp.p4 = msg[12];
	if(!keep || (flags & 16)) g_mp.size = msg[14];
	g_mp.retry    = msg[9];
	g_mp.wmHeader = msg[15];
	if(g_mp.size > MAX_DATA) g_mp.size = MAX_DATA;
	const u8 *const data = GAME_PTR(get32((const u8*)msg + 32));
	if(data != NULL) copy(g_mp.data, data, g_mp.size);
	// TXOP: the time for each answer, or with bit 15 clear its size in bytes.
	g_mp.replySize = (g_mp.txop & 0x8000) ? ((g_mp.txop & 0x7FFF) > 208 ? ((g_mp.txop & 0x7FFF) - 208) / 4 : 0) : g_mp.txop;
	if(g_mp.replySize > MAX_DATA) g_mp.replySize = MAX_DATA;
	g_mp.state = 1;
	return 1;
}

static void onKeyData(const u16 *msg)
{
	u32 size = msg[8];
	if(size > MAX_DATA) size = MAX_DATA;
	const u8 *const data = GAME_PTR(get32((const u8*)msg + 20));
	const u32 old = lock();
	g_key.wmHeader = msg[9];
	if(data != NULL) copy(g_key.data, data, size);
	g_key.size = (data != NULL ? size : 0);
	unlock(old);
}

static void onGameInfo(const u16 *msg)
{
	u32 size = msg[8];
	if(size > MAX_GAME_INFO) size = MAX_GAME_INFO;
	const u32 old = lock();
	copy(g_host.info, (const u8*)msg + 18, size);
	g_host.infoSize = size;
	unlock(old);
}

static u32 wlRequest(u16 *msg)
{
	u16 *const answer = msg + 8 + msg[7];
	switch(msg[6])
	{
		case 0x000: // MLME_Reset
		case 0x301: // DEV_Shutdown
		case 0x302: // DEV_Idle
			g_role = ROLE_NONE;
			g_reset = true;
			return 0;
		case 0x002: // MLME_Scan
			g_wantedNow = true;
			g_shared->localWanted = 1; // The core doesn't run while it is offline, so the host has to see it right away.
			return g_sv->getIp() != NULL ? onScan(msg, answer) : 0;
		case 0x003: return onJoin(msg, answer);
		case 0x004: return onAuth(msg, answer);
		case 0x006:
		case 0x007: return onAssRequest(msg, answer);
		case 0x005: // MLME_Deauth
		case 0x008: // MLME_Disass
			if(g_role == ROLE_CHILD) g_reset = true;
			g_role = ROLE_NONE;
			return 0;
		case 0x009: // MLME_Start. The host still does its part (beacon reports).
			g_wantedNow = true;
			g_shared->localWanted = 1; // The core doesn't run while it is offline, so the host has to see it right away.
			onStart(msg);
			return 0;
		case 0x101: onKeyData(msg); return 0;
		case 0x102: return onMpRequest(msg, answer);
		case 0x245: onGameInfo(msg); return 0;
	}
	return 0;
}

static void init(DswShared *shared, const DswServices *services)
{
	g_shared = shared;
	g_sv = services;
	services->udpListen(PORT, onUdp);
	shared->wlRequest = wlRequest;
}

#ifndef TUNNEL_TEST
__attribute__((section(".header"), used))
#endif
const DswModule g_module = {
	.magic = DSW_MODULE_MAGIC,
	.option = DSW_OPT_TUNNELING,
#ifndef TUNNEL_TEST
	.startAddr = (uint32_t)__run_start__,
	.endAddr = (uint32_t)__run_end__,
#endif
	.init = init,
	.run = run,
};
