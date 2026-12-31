// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <string>
#include "types.h"
#include "net/LocalMP.h"
struct Instance
{
	static inline std::atomic<bool> parked[2] = {{false}, {false}}; // Has done its frames, so nobody waits for its packets.
	int id = 0; std::atomic<bool> stopped{false};
	melonDS::u32 saveWrites = 0, savedBytes = 0, stockNetSent = 0;
	melonDS::u32 mp[6] = {};                        // send, recv, cmd, reply, ack, recv host
	melonDS::u32 beacons[2] = {}, mgmt[2] = {}, data[2] = {}; // [0] sent, [1] received
	void sawFrame(const melonDS::u8 *d, int n, bool sent)
	{
		if(n < 14) return; const int i = sent ? 0 : 1; const unsigned fc = d[12]; // 12 bytes TX header before the 802.11 frame
		if((fc & 0xFC) == 0x80) beacons[i]++; else if((fc & 0x0C) == 0) mgmt[i]++; else if((fc & 0x0C) == 8) data[i]++;
	}
};
