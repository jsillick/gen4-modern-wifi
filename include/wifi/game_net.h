// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "types.h"
#include "wifi/ar6k_wmi.h"

#ifdef __cplusplus
extern "C"
{
#endif

// Frames between our connection and the game's own network code (Nintendo Wi-Fi Connection). The game sends and
// receives through its wireless library, which game_wm.c answers. This part only queues the frames, so it can be
// tested on a PC. Only one side may add to a queue and only one side may take from it.

#define GAME_NET_MAX_DATA  (1500u) // Without the ethernet header. The game uses at most this, like ethernet.
// Bytes, powers of 2. The frames take only as much room as they need, so the many small ones of trades, battles and
// connecting to other players fit dozens of times. Bursts of them must not get lost.
#define GAME_NET_RX_BYTES  (0x2000u)
#define GAME_NET_TX_BYTES  (0x2000u)

typedef struct
{
	u8 dst[6];
	u8 src[6];
	u16 type;       // Ethernet type.
	u16 size;
	u8 data[];
} GameFrame;

// Turns the queues on or off. Off empties them. Called by game_wm.c when the game connects or disconnects.
void gameNetEnable(const bool on);
bool gameNetEnabled(void);

// Core side, see wifiUpdate(). Copies a received packet for the game.
void gameNetHandle(const Ar6kEthPacket *const packet);

// Core side. Sends what the game wants to send. Returns an error of AR6K_wmiSend().
u32 gameNetSend(void);

// Game side. Copies a frame for sending. False if the queue is full or the frame is too big.
bool gameNetQueue(const u8 dst[6], const u16 type, const void *const data, const u32 size);

// Game side. The oldest received frame or NULL. Valid until gameNetPop().
const GameFrame* gameNetPeek(void);
void gameNetPop(void);

// Frames received for the game plus frames sent for it. The core keeps running in the game's spare time while this
// changes (see coIdle() in main.c).
u32 gameNetMoved(void);

// ARM7 only, see game_wm.c. Called by the host once per frame and after each run(), see DswShared.netCheck.
void gameNetCheck(void);

// ARM7 only: Gives the next received frame to the game if it can take it. With interrupts off. Also part of
// gameNetCheck().
void gameNetDeliver(void);

#ifdef __cplusplus
} // extern "C"
#endif
