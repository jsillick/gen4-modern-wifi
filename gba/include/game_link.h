// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Jake Sillick
#pragma once

#include "types.h"

// Exchanges data with the GBA game while it runs, see gen3_proto.h. This has to look at the registers all the time, so our
// only thread does it whenever it would wait for something else.

// Once per frame, called by AgbBg's own thread. Starts the thread on the first call.
void linkFrame(void (*thread)(void *), void *stackTop);

// Only for the thread. The first one returns when the game has started, so Wi-Fi doesn't slow that down.
void linkThreadStart(void *arg); // The argument of the thread.
void linkPoll(void);      // Returns after a short time.
void linkWait(s64 ns);

// For GbaHost. The packets go to the same program on another console.
u32 linkSendPacket(void *packet);
void linkReceivePacket(const void *packet, u32 size);

// Changes the game if it's a known one. Must be called after it was loaded and before it starts.
void linkPatchGame(void);
bool linkIsPatched(void);

// Whether the buttons are overridden at the moment. Only for hosts where nothing else writes these registers.
bool linkIsActive(void);

// If the game shows a communication error of the Wireless Adapter: Shows its reason and what happened before. Only with WIRELESS_LOG.
void linkShowError(void);
