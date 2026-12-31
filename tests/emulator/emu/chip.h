// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>
#include "types.h"
namespace melonDS
{
struct ChipStats
{
	u32 commands = 0, blockTransfers = 0, boots = 0, keys = 0, lastCommand = 0, framesFromConsole = 0, framesToConsole = 0;
	u32 gameDhcp = 0, gameUdp = 0, dns = 0, tcp = 0, http = 0, server = 0, profile = 0, friends = 0, resent = 0, toPeer = 0, fromPeer = 0, dhcpRenewals = 0, disconnects = 0, errors = 0, func1TooSlow = 0;
	u64 func1OffUs = 0; bool running = false; std::string firstError;
};
ChipStats chipStats(const void *console); // All 0 in DS mode, which has no such chip.
void chipIdentity(const void *console, const u8 *mac, int id); // The chip has the same address as the DS wireless.
void chipCapture(const void *console, const char *path);
}
