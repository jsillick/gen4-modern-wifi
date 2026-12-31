// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <tuple>
#include <vector>
#include "types.h"
// Passes the TCP connections and UDP packets of an emulated console on to our test server on this computer (server/), whatever
// address they go to. The server gets 8 bytes first: address and port of the console and the port the game wants. With UDP in
// front of each packet, in both directions. UDP packets to another console go there directly.
class Relay
{
public:
	using u8 = melonDS::u8; using u16 = melonDS::u16; using u32 = melonDS::u32; using u64 = melonDS::u64;
	static inline int port = 0; // Of the server on 127.0.0.1, 0: none.
	std::function<void(const u8 *ip, u32 size)> toConsole;
	~Relay();
	void fromConsole(const u8 *ip, u32 size, u64 now);
	void poll(u64 now); // "now" are microseconds of the console.
	void setAddress(const u8 *ip);
	u32 connections = 0, profile = 0, friends = 0, resent = 0, toPeer = 0, fromPeer = 0;
	static inline u32 latency = 0; // Of all packets to the console, in microseconds of its time.
	static inline u32 lose = 0; // Percent of the packets between consoles that get lost.
private:
	static inline std::mutex lock; static inline std::map<u32, Relay*> consoles;
	std::deque<std::pair<u64, std::vector<u8>>> late; // When, what.
	void deliver(std::vector<u8> p);
	std::vector<std::vector<u8>> inbox; // From other consoles. With the lock, their threads write here.
	struct Tcp { int fd; u8 console[4], remote[4]; u16 cport, rport; u32 next, una, nxt, window, mss; u64 sentAt; std::string out; bool ended, finSent; };
	std::map<std::tuple<u32, u16, u16>, Tcp> tcps; int udpFd = -1; u8 lastRemote[4] = {}; u64 polled = 0;
	void send(Tcp &c, u32 seq, u8 flags, const char *data, u32 size);
	void push(Tcp &c, u64 now);
	void packet(u8 protocol, const u8 *from, const u8 *to, u8 *payload, u32 size);
};
