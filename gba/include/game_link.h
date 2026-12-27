/*
*   This file is part of Luma3DS
*   Copyright (C) 2016-2021 Aurora Wright, TuxSH
*
*   This program is free software: you can redistribute it and/or modify
*   it under the terms of the GNU General Public License as published by
*   the Free Software Foundation, either version 3 of the License, or
*   (at your option) any later version.
*
*   This program is distributed in the hope that it will be useful,
*   but WITHOUT ANY WARRANTY; without even the implied warranty of
*   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
*   GNU General Public License for more details.
*
*   You should have received a copy of the GNU General Public License
*   along with this program.  If not, see <http://www.gnu.org/licenses/>.
*
*   Additional Terms 7.b and 7.c of GPLv3 apply to this file:
*       * Requiring preservation of specified reasonable legal notices or
*         author attributions in that material or in the Appropriate Legal
*         Notices displayed by works containing it.
*       * Prohibiting misrepresentation of the origin of that material,
*         or requiring that modified versions of such material be marked in
*         reasonable ways as different from the original version.
*/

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
// Waits until the game has stopped its processor for the radio of the DS. Only for patched games without remote input.
void linkWaitWindow(void);

// For GbaHost. The packets go to the same program on another console.
u32 linkSendPacket(void *packet);
void linkReceivePacket(const void *packet, u32 size);
void linkSetResendMs(u32 ms); // How long to wait before a lost packet is sent again.

// Changes the game if it's a known one. Must be called after it was loaded and before it starts.
void linkPatchGame(void);
bool linkIsPatched(void);

#ifdef DS_RADIO_TEST
u32 linkLastWindow(void); // When the last one started, in ticks.
#endif
