// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Jake Sillick
#pragma once

#include "types.h"


#ifdef __cplusplus
extern "C"
{
#endif

// Minimal IPv4: Gets an address with DHCP, answers ARP and pings and receives UDP.
// No hardware access so it can be tested on a PC.
#define NET_MAX_PACKET  (1000u) // Biggest packet we send.

// Sends an ethernet packet. Errors must be handled by the owner.
typedef void (*NetSendFunc)(const u8 dst[6], const u16 type, const void *const data, const u32 size);

// Received UDP data for our address.
typedef void (*NetUdpFunc)(const u16 port, const u8 *const data, const u32 size);


// The seed should be random.
void netInit(const u8 mac[6], const u32 seed, const NetSendFunc send, const NetUdpFunc udp);

// Handles a received ethernet packet.
void netHandle(const u8 src[6], const u16 type, const u8 *const data, const u32 size);

// Must be called regularly with the passed time.
void netTick(const u32 ms);

// True if the network doesn't answer anymore. Connect again.
bool netIsLost(void);

// Returns our address or NULL if we don't have one (yet).
const u8* netGetIp(void);

#ifdef __ARM11__
// For talking to the same program on another console. netUdp also gets broadcasts for this port. netSendPeer() sends a
// broadcast until the first packet has arrived there, and only to the console that has sent it after that.
#define NET_PEER_PORT      (4952u)
#define NET_MAX_PEER_DATA  (512u)
void netSendPeer(const void *const data, const u32 size);
#endif

#ifdef __cplusplus
} // extern "C"
#endif
