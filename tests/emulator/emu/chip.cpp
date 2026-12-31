// SPDX-License-Identifier: GPL-3.0-or-later
// Our own implementation of melonDS's class DSi_NWifi (same header, no melonDS code changed): the simulated AR6014 and
// WPA2 router from tests/sim.c, made into the body of a class by make_chip.py, behind the emulated SDIO controller. The linker takes this one
// instead of the one in libcore.a. The network only exists in here, nothing reaches the PC's network.
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <cstdarg>
#include "DSi.h"
#include "DSi_NWifi.h"
#include "chip.h"
#include "zeroed.h"
#include "relay.h"
using melonDS::u8; using melonDS::u32;
extern "C" {
void hmacSha1(const void*, u32, const void*, u32, u8*);
void hmacMd5(const void*, u32, const void*, u32, u8*);
void rc4Skip(const u8*, u32, u32, u8*, u32);
void wpaPrf(const void*, u32, const char*, const void*, u32, u8*, u32);
void coPoll(void) {} // Called by wpa_crypto.c
}
namespace melonDS
{
[[noreturn]] static void failChip(const char *fmt, ...)
{
	char s[256]; va_list a; va_start(a, fmt); vsnprintf(s, sizeof(s), fmt, a); va_end(a);
	throw std::runtime_error(s);
}
#define FAIL(...) failChip(__VA_ARGS__)

struct Chip
{
	ChipStats stats;
	FILE *pcap = nullptr;
	u64 now = 0; // Microseconds of the emulated console.
	u64 func1OffAt = 0;

#include "sim_chip.inc"

	Relay relay;
	Chip() { relay.toConsole = [this](const u8 *p, u32 n) { ethFrom(AP, MAC, 0x800, p, n); }; aesInit(); setSecurity(""); arpAnswers = true; func0[2] = 2; selected = true; }
	~Chip() { if(pcap) fclose(pcap); }

	void capture(const u8 *dst, const u8 *src, const u8 *type, const u8 *data, u32 size)
	{
		if(!pcap) return;
		const u32 h[4] = {(u32)(now / 1000000), (u32)(now % 1000000), 14 + size, 14 + size};
		fwrite(h, 16, 1, pcap); fwrite(dst, 6, 1, pcap); fwrite(src, 6, 1, pcap); fwrite(type, 2, 1, pcap); fwrite(data, size, 1, pcap);
	}
	// Queued frames for the console, for the capture.
	u32 seen = 0;
	void captureQueue()
	{
		if(seen > qTail) seen = 0; // The chip was started again.
		for(; seen != qTail; seen++)
		{
			const u8 *f = queue[seen % 512].data;
			if(f[0] != 2) continue;
			const u32 n = f[2] | f[3] << 8; if(n < 28) continue;
			const u8 *d = f + 6; capture(d + 2, d + 8, d + 22, d + 24, n - 4 - 24);
			stats.framesToConsole++;
		}
	}
	// A tiny web server for http://conntest.nintendowifi.net/, which the connection test of the games asks for.
	struct Tcp { u32 next, mine; std::string got; bool answered = false; };
	std::map<u32, Tcp> tcps;
	void tcpSend(const u8 *to, const u8 *from, u16 sp, u16 dp, u32 seq, u32 ack, u8 flags, const std::string &data)
	{
		u8 p[1500] = {0x45, 0, (u8)((40 + data.size()) >> 8), (u8)(40 + data.size()), 0, 1, 0, 0, 64, 6}; memcpy(p + 12, from, 4); memcpy(p + 16, to, 4);
		const u16 c = ipSum(p, 20, 0); p[10] = c >> 8; p[11] = c;
		u8 *const t = p + 20; const u32 n = 20 + data.size();
		const u8 h[20] = {(u8)(sp >> 8), (u8)sp, (u8)(dp >> 8), (u8)dp, (u8)(seq >> 24), (u8)(seq >> 16), (u8)(seq >> 8), (u8)seq, (u8)(ack >> 24), (u8)(ack >> 16), (u8)(ack >> 8), (u8)ack, 0x50, flags, 0x20, 0, 0, 0, 0, 0};
		memcpy(t, h, 20); memcpy(t + 20, data.data(), data.size());
		u32 ps = 6 + n; for(int i = 0; i < 8; i += 2) ps += p[12 + i] << 8 | p[13 + i];
		const u16 k = ipSum(t, n, ps); t[16] = k >> 8; t[17] = k; ethFrom(AP, MAC, 0x800, p, 20 + n);
	}
	void tcp(const u8 *p, u32 total)
	{
		enum { FIN = 1, SYN = 2, RST = 4, PSH = 8, ACK = 16 };
		const u8 *t = p + 20; const u16 sp = t[0] << 8 | t[1], dp = t[2] << 8 | t[3]; const u32 seq = t[4] << 24 | t[5] << 16 | t[6] << 8 | t[7]; const u8 fl = t[13];
		const u32 key = (u32)sp << 16 | dp, off = 20 + (t[12] >> 4) * 4, n = total > off ? total - off : 0;
		auto answer = [&](u32 s, u32 a, u8 f, const std::string &x = "") { tcpSend(p + 12, p + 16, dp, sp, s, a, f, x); };
		if(fl & RST) { tcps.erase(key); return; }
		if(dp != 80) { fprintf(stderr, "[net] TCP to %u.%u.%u.%u:%u refused\n", p[16], p[17], p[18], p[19], dp); if(fl & SYN) answer(0, seq + 1, RST | ACK); return; }
		if(fl & SYN) { Tcp c; c.next = seq + 1; c.mine = 1001; tcps[key] = c; stats.tcp++; answer(1000, seq + 1, SYN | ACK); return; }
		auto i = tcps.find(key); if(i == tcps.end()) return; Tcp &c = i->second;
		if(seq != c.next) { answer(c.mine, c.next, ACK); return; }
		c.next += n; c.got.append((const char*)p + off, n);
		if(!c.answered && c.got.find("\r\n\r\n") != std::string::npos)
		{
			std::string host; const size_t h = c.got.find("Host: "); if(h != std::string::npos) host = c.got.substr(h + 6, c.got.find('\r', h) - h - 6);
			fprintf(stderr, "[net] HTTP %s, host %s\n", c.got.substr(0, c.got.find('\r')).c_str(), host.c_str()); stats.http++;
			const std::string html = "<html><head><title>HTML Page</title></head><body bgcolor=\"#FFFFFF\">This is test.html page</body></html>";
			const std::string r = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: " + std::to_string(html.size()) + "\r\nX-Organization: Nintendo\r\nConnection: close\r\n\r\n" + html;
			c.answered = true; answer(c.mine, c.next, ACK | PSH | FIN, r); c.mine += r.size() + 1;
		}
		else if(n) answer(c.mine, c.next, ACK);
		if(fl & FIN) { c.next++; answer(c.mine, c.next, ACK); }
	}
	// Traffic of the game itself, which sim.c doesn't expect.
	bool gameTraffic(const u8 *d, u32 size)
	{
		const u16 type = d[22] << 8 | d[23]; const u8 *p = d + 24;
		if(type == 0x806 && Relay::port && size >= 24 + 28 && p[7] == 1 && memcmp(p + 24, ROUTER, 4) != 0 && memcmp(p + 24, OURS, 4) != 0)
		{
			u8 a[28] = {0, 1, 8, 0, 6, 4, 0, 2}; memcpy(a + 8, AP, 6); memcpy(a + 14, p + 24, 4); memcpy(a + 18, MAC, 6); memcpy(a + 24, OURS, 4);
			ethFrom(AP, MAC, 0x806, a, 28); return true; // The router answers for the other console.
		}
		if(type != 0x800 || size < 24 + 28) return false;
		const u16 sp = p[20] << 8 | p[21], dp = p[22] << 8 | p[23];
		if(p[9] == 17 && dp == 67)
		{
			for(const u8 *o = p + 28 + 240; o < d + size && *o != 255; o += 2 + o[1])
				if(*o == 12 && o[1] == 12 && memcmp(o + 2, "Nintendo DSi", 12) == 0) return false; // The core's own.
			u8 t = 1; for(const u8 *o = p + 28 + 240; o < d + size && *o != 255; o += 2 + o[1]) if(*o == 53) t = o[2];
			u8 r[300] = {2, 1, 6}; memcpy(r + 4, p + 28 + 4, 4); memcpy(r + 16, OURS, 4); memcpy(r + 28, MAC, 6);
			const u8 o[] = {0x63,0x82,0x53,0x63, 53,1,(u8)(t == 1 ? 2 : 5), 54,4,0,0,0,0, 51,4,0,0,14,16, 1,4,255,255,255,0, 3,4,0,0,0,0, 6,4,0,0,0,0, 255};
			memcpy(r + 236, o, sizeof(o)); for(const u32 at : {9, 27, 33}) memcpy(r + 236 + at, ROUTER, 4); const u8 all[4] = {255,255,255,255}, bc[6] = {255,255,255,255,255,255};
			udp(ROUTER, all, bc, 67, 68, r, sizeof(r), false); stats.gameDhcp++; return true;
		}
		if(p[9] == 17)
		{
			stats.gameUdp++;
			if(dp != 53) { if(Relay::port) relay.fromConsole(p, size - 24, now); return true; }
			const u8 *q = p + 28; const u32 qs = (p[24] << 8 | p[25]) - 8; std::string name; u32 i = 12;
			while(i < qs && q[i] != 0) { name.append((const char*)q + i + 1, q[i]); name += '.'; i += q[i] + 1; }
			i += 5; if(i > qs || qs > 400) return true;
			fprintf(stderr, "[net] DNS query: %s\n", name.c_str()); stats.dns++;
			u8 r[512]; memcpy(r, q, i); r[2] = 0x81; r[3] = 0x80; r[6] = 0; r[7] = 1; r[8] = r[9] = r[10] = r[11] = 0;
			const u8 a[16] = {0xC0, 12, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, ROUTER[0], ROUTER[1], ROUTER[2], ROUTER[3]}; memcpy(r + i, a, 16);
			udp(ROUTER, p + 12, MAC, 53, sp, r, i + 16, false); return true;
		}
		if(p[9] == 6 && Relay::port) { relay.fromConsole(p, size - 24, now); return true; }
		if(p[9] == 6) { const u32 total = p[2] << 8 | p[3]; if(total >= 40 && total <= size - 24) tcp(p, total); return true; }
		return false;
	}
	void onHost(const u8 *f)
	{
		const u32 s = f[2] | f[3] << 8; const u8 *d = f + 6;
		if(f[0] == 1 && s >= 2) stats.lastCommand = d[0] | d[1] << 8;
		if(f[0] == 2 && !(d[1] & 2)) { capture(d + 2, d + 8, d + 22, d + 24, s > 24 ? s - 24 : 0); stats.framesFromConsole++; }
		if(f[0] == 2 && !(d[1] & 2) && gameTraffic(d, s)) { if((f[1] & 1) && ++credits >= 4) frame(1, NULL, 0); }
		else fromHost(f);
	}
	u8 read(u32 func, u32 a)
	{
		if(func == 0) return a == 3 ? func0[2] : func0[a];
		if(a >= 0x800 && a < 0x1000)
		{
			if(qHead == qTail) FAIL("mailbox read without a frame");
			auto &q = queue[qHead % 512]; const u8 v = q.data[a - (0x1000 - q.size)]; if(a == 0xFFF) qHead++; return v;
		}
		return rd(a);
	}
	void write(u32 func, u32 a, u8 v)
	{
		if(func != 0) { wr(a, v); captureQueue(); return; }
		if(a == 2 && (func0[2] & 2) && !(v & 2)) func1OffAt = now;
		if(a == 2 && !(func0[2] & 2) && (v & 2)) { stats.func1OffUs = now - func1OffAt; if(stats.func1OffUs > 50) stats.func1TooSlow++; }
		func0[a] = v;
	}
	ChipStats &update()
	{
		stats.running = running; stats.boots = boots; stats.keys = keysSet; stats.dhcpRenewals = renewals; stats.disconnects = disconnects; stats.server = relay.connections; stats.profile = relay.profile; stats.friends = relay.friends; stats.resent = relay.resent; stats.toPeer = relay.toPeer; stats.fromPeer = relay.fromPeer;
		return stats;
	}
};

static std::mutex g_lock;
static std::map<const void*, std::unique_ptr<Chip>> g_chips;
static std::map<const void*, const void*> g_byConsole;
static Chip& chipOf(const void *w) { std::lock_guard<std::mutex> l(g_lock); return *g_chips.at(w); }

ChipStats chipStats(const void *console)
{
	std::lock_guard<std::mutex> l(g_lock); auto i = g_byConsole.find(console);
	return i == g_byConsole.end() ? ChipStats() : g_chips.at(i->second)->update();
}
void chipIdentity(const void *console, const u8 *mac, const int id)
{
	std::lock_guard<std::mutex> l(g_lock); auto i = g_byConsole.find(console); if(i == g_byConsole.end()) return;
	Chip &c = *g_chips.at(i->second); memcpy(c.MAC, mac, 6); c.OURS[3] += id; c.relay.setAddress(c.OURS);
}
void chipCapture(const void *console, const char *path)
{
	std::lock_guard<std::mutex> l(g_lock); auto i = g_byConsole.find(console); if(i == g_byConsole.end()) return;
	FILE *f = fopen(path, "wb"); if(!f) return;
	const u32 h[6] = {0xA1B2C3D4, 0x00040002, 0, 0, 65535, 1}; fwrite(h, 24, 1, f); g_chips.at(i->second)->pcap = f;
}

DSi_NWifi::DSi_NWifi(melonDS::DSi& dsi, DSi_SDHost* host) : DSi_SDDevice(host),
	Mailbox{DynamicFIFO<u8>(1), DynamicFIFO<u8>(1), DynamicFIFO<u8>(1), DynamicFIFO<u8>(1), DynamicFIFO<u8>(1),
	        DynamicFIFO<u8>(1), DynamicFIFO<u8>(1), DynamicFIFO<u8>(1), DynamicFIFO<u8>(1)}, DSi(dsi)
{
	std::lock_guard<std::mutex> l(g_lock); g_chips[this].reset(makeZeroed<Chip>()); g_byConsole[&dsi] = this;
}
DSi_NWifi::~DSi_NWifi() { std::lock_guard<std::mutex> l(g_lock); g_chips.erase(this); g_byConsole.erase(&DSi); }
void DSi_NWifi::Reset() { TransferCmd = 0; TransferAddr = 0; RemSize = 0; IRQ = false; } // The controller's reset. The chip stays as it is.
void DSi_NWifi::DoSavestate(Savestate*) {}
void DSi_NWifi::SetIRQ_F1_Counter(u32) {}
void DSi_NWifi::MSTimer(u32) {}
void DSi_NWifi::SendACMD(MMCAppCommand, u32) {}

#define GUARD(chip, code) try { code } catch(const std::exception &e) { \
	if((chip).stats.errors++ < 20) fprintf(stderr, "[chip] %s\n", e.what()); \
	if((chip).stats.firstError.empty()) (chip).stats.firstError = e.what(); }

void DSi_NWifi::SendCMD(MMCCommand cmd, u32 param)
{
	Chip &c = chipOf(this); c.now = (u64)(DSi.ARM7Timestamp / 33.513982); c.stats.commands++; if(Relay::port && c.running) { c.relay.poll(c.now); c.captureQueue(); }
	const u32 func = param >> 28 & 7, a = param >> 9 & 0x1FFFF;
	switch((u32)cmd)
	{
		case 0: Host->SendResponse(0, true); return;
		case 5: Host->SendResponse(0x80000000u | 1u << 20, true); return;
		case 3: Host->SendResponse(1u << 16, true); return;
		case 7: Host->SendResponse(0, true); return;
		case 12: return;
		case 52:
		{
			u32 v = param & 0xFF;
			GUARD(c, if(param >> 31) c.write(func, a, v); else v = c.read(func, a);)
			Host->SendResponse(0x1000 | v, true); return;
		}
		case 53:
			TransferCmd = param; TransferAddr = a;
			RemSize = (param & 1u << 27) ? (param & 0x1FF) * 128 : (param & 0x1FF);
			c.stats.blockTransfers++;
			if(param >> 31) WriteBlock(); else ReadBlock();
			Host->SendResponse(0x1000, true); return;
	}
	fprintf(stderr, "[chip] unknown command %u %08X\n", (u32)cmd, param);
}
void DSi_NWifi::ContinueTransfer() { if(TransferCmd >> 31) WriteBlock(); else ReadBlock(); }
void DSi_NWifi::ReadBlock()
{
	if(RemSize == 0) return;
	Chip &c = chipOf(this); u8 data[0x200] = {0}; const u32 func = TransferCmd >> 28 & 7, len = Host->GetTransferrableLen(RemSize);
	GUARD(c, for(u32 i = 0; i < len; i++) { data[i] = c.read(func, TransferAddr); if(TransferCmd & 1u << 26) TransferAddr++; })
	RemSize -= Host->DataRX(data, len);
}
void DSi_NWifi::WriteBlock()
{
	if(RemSize == 0) return;
	Chip &c = chipOf(this); u8 data[0x200]; const u32 func = TransferCmd >> 28 & 7;
	const u32 len = Host->DataTX(data, Host->GetTransferrableLen(RemSize)); if(len == 0) return;
	GUARD(c, for(u32 i = 0; i < len; i++) { c.write(func, TransferAddr, data[i]); if(TransferCmd & 1u << 26) TransferAddr++; })
	RemSize -= len;
}
}
