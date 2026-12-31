// SPDX-License-Identifier: GPL-3.0-or-later
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <vector>
#include "relay.h"
enum { FIN = 1, SYN = 2, RST = 4, PSH = 8, ACK = 16 };
static Relay::u32 get(const Relay::u8 *p, const int n) { Relay::u32 v = 0; for(int i = 0; i < n; i++) v = v << 8 | p[i]; return v; }
static void put(Relay::u8 *p, const Relay::u32 v, const int n) { for(int i = 0; i < n; i++) p[i] = v >> 8 * (n - 1 - i); }
static Relay::u16 sum(const Relay::u8 *p, const Relay::u32 n, Relay::u32 s)
{
	for(Relay::u32 i = 0; i < n; i++) s += i & 1 ? p[i] : p[i] << 8;
	while(s >> 16) s = (s & 0xFFFF) + (s >> 16);
	return ~s;
}
static int local(const int type)
{
	sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_port = htons(Relay::port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	const int fd = socket(AF_INET, type, 0); if(fd < 0) return -1;
	fcntl(fd, F_SETFD, FD_CLOEXEC); // macOS has no SOCK_CLOEXEC.
	if(connect(fd, (sockaddr*)&a, sizeof(a)) != 0) { close(fd); return -1; }
	if(type == SOCK_STREAM) { const int on = 1; setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on)); }
	return fd;
}
void Relay::setAddress(const u8 *ip) { std::lock_guard<std::mutex> l(lock); std::erase_if(consoles, [this](const auto &c) { return c.second == this; }); consoles[get(ip, 4)] = this; }
Relay::~Relay()
{
	{ std::lock_guard<std::mutex> l(lock); std::erase_if(consoles, [this](const auto &c) { return c.second == this; }); }
	 for(auto &c : tcps) close(c.second.fd);
	if(udpFd >= 0) close(udpFd);
}

void Relay::packet(const u8 protocol, const u8 *from, const u8 *to, u8 *payload, const u32 size)
{
	std::vector<u8> p(20 + size); p[0] = 0x45; put(&p[2], 20 + size, 2); p[5] = 1; p[8] = 64; p[9] = protocol; memcpy(&p[12], from, 4); memcpy(&p[16], to, 4);
	put(&p[10], sum(&p[0], 20, 0), 2);
	const u32 pseudo = protocol + size + get(from, 2) + get(from + 2, 2) + get(to, 2) + get(to + 2, 2);
	put(payload + (protocol == 6 ? 16 : 6), sum(payload, size, pseudo), 2); memcpy(&p[20], payload, size);
	deliver(std::move(p));
}
void Relay::deliver(std::vector<u8> p) { if(latency) late.emplace_back(polled + latency, std::move(p)); else toConsole(p.data(), p.size()); }
void Relay::send(Tcp &c, const u32 seq, const u8 flags, const char *data, const u32 size)
{
	std::vector<u8> t(20 + size); put(&t[0], c.rport, 2); put(&t[2], c.cport, 2); put(&t[4], seq, 4); put(&t[8], c.next, 4); t[12] = 0x50; t[13] = flags; put(&t[14], 0x2000, 2);
	memcpy(t.data() + 20, data, size); packet(6, c.remote, c.console, t.data(), t.size());
}
// Sends what fits into the console's window. "una" is what it hasn't confirmed yet, "out" the data from there on.
void Relay::push(Tcp &c, const u64 now)
{
	while(!c.finSent)
	{
		const u32 at = c.nxt - c.una, left = c.out.size() - at, room = c.window > at ? c.window - at : 0, n = std::min({left, room, c.mss});
		const bool fin = c.ended && n == left; if(n == 0 && !fin) return;
		send(c, c.nxt, ACK | (n ? PSH : 0) | (fin ? FIN : 0), c.out.data() + at, n); c.nxt += n + fin; c.finSent = fin; c.sentAt = now;
	}
}
void Relay::poll(const u64 now)
{
	if(now - polled < 1000) return; // Not more often than each millisecond.
	polled = now; char d[4096];
	while(!late.empty() && late.front().first <= now) { const auto p = std::move(late.front().second); late.pop_front(); toConsole(p.data(), p.size()); }
	std::vector<std::vector<u8>> packets;
	{ std::lock_guard<std::mutex> l(lock); packets.swap(inbox); }
	for(const auto &p : packets) { deliver(p); fromPeer++; }
	if(udpFd >= 0) for(int n; (n = recv(udpFd, d, sizeof(d), MSG_DONTWAIT)) >= 8;)
	{
		std::vector<u8> u(n); put(&u[0], get((u8*)d + 6, 2), 2); put(&u[2], get((u8*)d + 4, 2), 2); put(&u[4], n, 2); memcpy(u.data() + 8, d + 8, n - 8);
		packet(17, lastRemote, (u8*)d, u.data(), n);
	}
	for(auto i = tcps.begin(); i != tcps.end();)
	{
		Tcp &c = i->second;
		if(!c.ended && c.out.size() < 32768)
		{
			const int n = recv(c.fd, d, sizeof(d), MSG_DONTWAIT);
			if(n > 0)
			{
				// The server says that a friend is there.
				const std::string s(d, n); if(c.rport == 29900 && s.find("\\bm\\100\\") != s.npos && s.find("|s|0|") == s.npos) friends++;
				c.out += s;
			}
			else if(n == 0 || (errno != EAGAIN && errno != EINTR)) c.ended = true;
		}
		if(c.nxt != c.una && now - c.sentAt > 1000000) { c.nxt = c.una; c.finSent = false; resent++; }
		push(c, now);
		if(c.finSent && c.una == c.nxt) { close(c.fd); i = tcps.erase(i); } else ++i;
	}
}
void Relay::fromConsole(const u8 *p, u32 size, const u64 now)
{
	const u32 head = (p[0] & 15) * 4; size = std::min(size, get(p + 2, 2)); if(size < head + 8) return;
	const u8 *const t = p + head; const u16 from = get(t, 2), to = get(t + 2, 2); u8 id[8]; memcpy(id, p + 12, 4); put(id + 4, from, 2); put(id + 6, to, 2);
	if(p[9] == 17)
	{
		{
			std::lock_guard<std::mutex> l(lock); const auto other = consoles.find(get(p + 16, 4));
			if(other != consoles.end() && other->second != this)
			{
				toPeer++; if(toPeer * 61 % 100 < lose) return;
				other->second->inbox.emplace_back(p, p + size); return;
			}
		}
		if(udpFd < 0 && (udpFd = local(SOCK_DGRAM)) < 0) return;
		std::string d((char*)id, 8); d.append((const char*)t + 8, size - head - 8); memcpy(lastRemote, p + 16, 4);
		(void)!::send(udpFd, d.data(), d.size(), 0); return;
	}
	if(p[9] != 6 || size < head + 20) return;
	const u32 seq = get(t + 4, 4), ack = get(t + 8, 4), off = std::min<u32>((t[12] >> 4) * 4, size - head), n = size - head - off; const u8 fl = t[13];
	const auto key = std::make_tuple(get(p + 16, 4), from, to); auto i = tcps.find(key);
	if(fl & RST) { if(i != tcps.end()) { close(i->second.fd); tcps.erase(i); } return; }
	if(fl & SYN)
	{
		if(i != tcps.end() && i->second.next == seq + 1) { send(i->second, i->second.una - 1, SYN | ACK, "", 0); return; }
		if(i != tcps.end()) { close(i->second.fd); tcps.erase(i); }
		Tcp c = {}; c.fd = local(SOCK_STREAM); memcpy(c.console, p + 12, 4); memcpy(c.remote, p + 16, 4); c.cport = from; c.rport = to; c.next = seq + 1; c.una = c.nxt = 1001;
		c.window = get(t + 14, 2); c.mss = 536; for(u32 k = 20; k + 4 <= off && t[k] != 0; k += t[k] == 1 ? 1 : std::max<u32>(t[k + 1], 2)) if(t[k] == 2) c.mss = std::min<u32>(get(t + k + 2, 2), 1460);
		if(c.fd < 0) { send(c, 0, RST | ACK, "", 0); return; }
		(void)!::send(c.fd, id, 8, MSG_NOSIGNAL); connections++; profile += to == 29900; send(c, 1000, SYN | ACK, "", 0); tcps[key] = c; return;
	}
	if(i == tcps.end()) return;
	Tcp &c = i->second;
	if(fl & ACK)
	{
		const u32 got = ack - c.una; c.window = get(t + 14, 2);
		if(got <= c.out.size() + c.finSent) { c.out.erase(0, std::min<size_t>(got, c.out.size())); c.una = ack; if((int)(c.nxt - ack) < 0) c.nxt = ack; if(got) c.sentAt = now; }
	}
	if(n == 0 && !(fl & FIN)) { push(c, now); return; }
	if(seq == c.next)
	{
		if(n) { (void)!::send(c.fd, t + off, n, MSG_NOSIGNAL); c.next += n; }
		if(fl & FIN) { c.next++; shutdown(c.fd, SHUT_WR); }
	}
	send(c, c.nxt, ACK, "", 0); push(c, now);
}
