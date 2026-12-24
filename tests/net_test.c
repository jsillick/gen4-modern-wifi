// SPDX-License-Identifier: GPL-3.0-or-later
// net.c's neighbors: the other consoles it sends to directly. When more are heard than it keeps, the oldest goes, and
// sending to that one asks for its address again.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "wifi/net.h"

#define CHECK(x) do { if(!(x)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while(0)

static const u8 MAC[6] = {2, 0, 0, 0, 0, 1}, OURS[4] = {192, 168, 1, 50};
static const u8 ROUTER_MAC[6] = {2, 0, 0, 0, 0, 0xFE}, ROUTER[4] = {192, 168, 1, 1};

static u8 g_sent[1600];
static u16 g_sentType;
static u32 g_sentSize, g_sentCount;
static void onSend(const u8 dst[6], const u16 type, const void *const data, const u32 size)
{
	(void)dst;
	CHECK(size <= sizeof(g_sent));
	memcpy(g_sent, data, size);
	g_sentType = type;
	g_sentSize = size;
	g_sentCount++;
}
static void onUdp(const u16 port, const u8 srcIp[4], const u16 srcPort, const u8 *const data, const u32 size)
{
	(void)port; (void)srcIp; (void)srcPort; (void)data; (void)size;
}

// An IPv4 UDP packet, without a UDP checksum.
static void udpFrom(const u8 srcMac[6], const u8 src[4], const u8 dst[4], u16 srcPort, u16 dstPort, const u8 *d, u32 s)
{
	u8 p[600] = {0x45, 0, (28 + s) >> 8, 28 + s, 0, 1, 0, 0, 64, 17};
	memcpy(p + 12, src, 4);
	memcpy(p + 16, dst, 4);
	u32 sum = 0;
	for(u32 i = 0; i < 20; i += 2) sum += p[i] << 8 | p[i + 1];
	while(sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
	p[10] = ~sum >> 8;
	p[11] = ~sum;
	u8 *const u = p + 20;
	u[0] = srcPort >> 8; u[1] = srcPort; u[2] = dstPort >> 8; u[3] = dstPort; u[4] = (8 + s) >> 8; u[5] = 8 + s;
	memcpy(u + 8, d, s);
	netHandle(srcMac, 0x800, p, 28 + s);
}

static void dhcpAnswer(u8 type)
{
	CHECK(g_sentType == 0x800 && g_sentSize >= 28 + 240);
	u8 d[300] = {2, 1, 6};
	memcpy(d + 4, g_sent + 28 + 4, 4); // The request's id.
	memcpy(d + 16, OURS, 4);
	memcpy(d + 28, MAC, 6);
	const u8 o[] = {0x63, 0x82, 0x53, 0x63, 53, 1, type, 54, 4, 192, 168, 1, 1, 51, 4, 0, 0, 14, 16, 255};
	memcpy(d + 236, o, sizeof(o));
	static const u8 all[4] = {255, 255, 255, 255};
	udpFrom(ROUTER_MAC, ROUTER, all, 67, 68, d, sizeof(d));
}

static void consoleAt(u32 i, u8 ip[4], u8 mac[6])
{
	const u8 i4[4] = {192, 168, 1, 100 + i}, m[6] = {2, 0, 0, 0, 1, i};
	memcpy(ip, i4, 4);
	memcpy(mac, m, 6);
}

int main(void)
{
	netInit(MAC, 1234, onSend, onUdp);
	dhcpAnswer(2); // Offer.
	dhcpAnswer(5); // Ack.
	CHECK(netGetIp() != NULL && memcmp(netGetIp(), OURS, 4) == 0);

	// More consoles than it keeps, each heard by its broadcast on a tunnel port.
	static const u8 all[4] = {255, 255, 255, 255};
	const u32 consoles = 20;
	for(u32 i = 0; i < consoles; i++)
	{
		u8 ip[4], mac[6];
		consoleAt(i, ip, mac);
		udpFrom(mac, ip, all, 51717, 51717, (const u8*)"hi", 2);
	}

	// The newest are known.
	u8 ip[4], mac[6];
	consoleAt(consoles - 1, ip, mac);
	g_sentCount = 0;
	CHECK(netSendUdp(ip, 51717, "x", 1) && g_sentCount == 1 && g_sentType == 0x800);

	// The oldest isn't any more: the send fails and asks who has it.
	consoleAt(0, ip, mac);
	g_sentCount = 0;
	CHECK(!netSendUdp(ip, 51717, "x", 1));
	CHECK(g_sentCount == 1 && g_sentType == 0x806 && memcmp(g_sent + 24, ip, 4) == 0);

	// It answers, and the next send goes to it.
	u8 arp[28] = {0, 1, 8, 0, 6, 4, 0, 2};
	memcpy(arp + 8, mac, 6);
	memcpy(arp + 14, ip, 4);
	memcpy(arp + 18, MAC, 6);
	memcpy(arp + 24, OURS, 4);
	netHandle(mac, 0x806, arp, sizeof(arp));
	g_sentCount = 0;
	CHECK(netSendUdp(ip, 51717, "x", 1) && g_sentCount == 1 && g_sentType == 0x800);

	printf("net OK\n");
	return 0;
}
