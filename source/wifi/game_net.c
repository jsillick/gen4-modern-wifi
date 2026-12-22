// SPDX-License-Identifier: GPL-3.0-or-later
/*
    Queues between our connection and the game's network code. The core adds received frames and takes the game's frames
    in run(). game_wm.c adds the game's frames in the game's wireless thread and gives received ones to the game in the
    interrupt handler of the host. Both queues have only one writer and one reader, so moving the index is enough.
*/

#include <string.h>
#include "types.h"
#include "wifi/game_net.h"
#include "wifi/net.h"
#include "wifi/ar6k_htc.h"

#define MAX_SENDS         (16u) // Per update. Trades and battles send dozens of small frames each second.
#define WRAP              (0xFFFFu) // In GameFrame.size: The next frame is at the start of the buffer.

typedef struct
{
	u8 *buf;
	u32 bytes;
	volatile u32 in, out; // Only ever increased. Positions are these modulo bytes.
	// gameNetEnable() can run in the middle of the reader, which then may still be working with a frame. So only the
	// reader moves its position: To flushTo, once it sees a new count of flushes.
	volatile u32 flushTo, flushes;
	u32 flushed;
} Ring;

static u32 g_rxBuf[GAME_NET_RX_BYTES / 4];
static u32 g_txBuf[GAME_NET_TX_BYTES / 4];
static Ring g_rx = {(u8*)g_rxBuf, GAME_NET_RX_BYTES, 0, 0, 0, 0, 0};
static Ring g_tx = {(u8*)g_txBuf, GAME_NET_TX_BYTES, 0, 0, 0, 0, 0};
static volatile bool g_enabled = false;
static u32 g_moved = 0; // Frames, see gameNetMoved().

static_assert((GAME_NET_RX_BYTES & (GAME_NET_RX_BYTES - 1)) == 0, "Error: GAME_NET_RX_BYTES must be a power of 2!");
static_assert((GAME_NET_TX_BYTES & (GAME_NET_TX_BYTES - 1)) == 0, "Error: GAME_NET_TX_BYTES must be a power of 2!");
static_assert(sizeof(GameFrame) == 16, "Error: GameFrame must keep the frames 4 bytes aligned!");

// The other side must see the frame only after it's complete.
#define BARRIER() __asm__ volatile("" ::: "memory")

static u32 frameBytes(const u32 size)
{
	return (sizeof(GameFrame) + size + 3) & ~3u;
}

// Room for a frame with size bytes of data or NULL if the ring is full. Publish it with ringPush().
static GameFrame* ringReserve(Ring *const ring, const u32 size, u32 *const advance)
{
	const u32 need = frameBytes(size), pos = ring->in & (ring->bytes - 1), left = ring->bytes - pos;
	const u32 skip = (need > left ? left : 0); // Frames are never split.
	if(ring->in - ring->out + skip + need > ring->bytes) return NULL;

	// Less than a header left is skipped without a mark, see ringPeek().
	if(skip >= sizeof(GameFrame)) ((GameFrame*)&ring->buf[pos])->size = WRAP;
	*advance = skip + need;
	return (GameFrame*)&ring->buf[(pos + skip) & (ring->bytes - 1)];
}

static void ringPush(Ring *const ring, const u32 advance)
{
	BARRIER();
	ring->in += advance;
}

static GameFrame* ringPeek(Ring *const ring)
{
	if(ring->out == ring->in) return NULL;
	BARRIER();
	const u32 pos = ring->out & (ring->bytes - 1);
	GameFrame *frame = (GameFrame*)&ring->buf[pos];
	if(ring->bytes - pos < sizeof(GameFrame) || frame->size == WRAP)
	{
		ring->out += ring->bytes - pos;
		if(ring->out == ring->in) return NULL;
		frame = (GameFrame*)ring->buf;
	}
	return frame;
}

static void ringPop(Ring *const ring)
{
	const GameFrame *const frame = ringPeek(ring); // Also skips to the start.
	if(frame == NULL) return;
	BARRIER();
	ring->out += frameBytes(frame->size);
}

static void askFlush(Ring *const ring)
{
	ring->flushTo = ring->in;
	BARRIER();
	ring->flushes++;
}

// By the reader before it looks at the queue.
static void flushIfAsked(Ring *const ring)
{
	const u32 flushes = ring->flushes;
	if(flushes == ring->flushed) return;
	ring->flushed = flushes;
	BARRIER();
	// Never back to frames that are already gone.
	if((s32)(ring->flushTo - ring->out) > 0) ring->out = ring->flushTo;
}

void gameNetEnable(const bool on)
{
	// The writers check this first, so nothing new gets in while the queues are emptied.
	g_enabled = false;
	askFlush(&g_rx);
	askFlush(&g_tx);
	g_enabled = on;
}

u32 gameNetMoved(void)
{
	return g_moved;
}

bool gameNetEnabled(void)
{
	return g_enabled;
}

void gameNetHandle(const Ar6kEthPacket *const packet)
{
	if(!g_enabled || packet->kind != AR6K_PACKET_DATA) return;
	if(packet->size > GAME_NET_MAX_DATA) return;

	u32 advance;
	GameFrame *const frame = ringReserve(&g_rx, packet->size, &advance);
	if(frame == NULL) return;
	memcpy(frame->dst, packet->dst, 6);
	memcpy(frame->src, packet->src, 6);
	frame->type = packet->type;
	frame->size = packet->size;
	memcpy(frame->data, packet->data, packet->size);
	ringPush(&g_rx, advance);
	g_moved++;
}

u32 gameNetSend(void)
{
	for(u32 i = 0; i < MAX_SENDS && g_enabled; i++)
	{
		flushIfAsked(&g_tx);
		const GameFrame *const frame = ringPeek(&g_tx);
		// Without credits sending would wait and throw away the frames for the game. The chip gives them back with the
		// next frames it sends us, so the rest waits for the next update.
		if(frame == NULL || !AR6K_htcCanSend()) break;
		const u32 res = AR6K_wmiSend(frame->dst, frame->type, frame->data, frame->size);
		// If it was asked in the meantime, the frame is gone already.
		const u32 flushed = g_tx.flushed;
		flushIfAsked(&g_tx);
		if(g_tx.flushed == flushed) ringPop(&g_tx);
		g_moved++;
		if(res != 0) return res;
	}

	return 0;
}

bool gameNetQueue(const u8 dst[6], const u16 type, const void *const data, const u32 size)
{
	if(!g_enabled || size > GAME_NET_MAX_DATA) return false;

	u32 advance;
	GameFrame *const frame = ringReserve(&g_tx, size, &advance);
	if(frame == NULL) return false;
	memcpy(frame->dst, dst, 6);
	frame->type = type;
	frame->size = size;
	memcpy(frame->data, data, size);
	ringPush(&g_tx, advance);

	return true;
}

const GameFrame* gameNetPeek(void)
{
	flushIfAsked(&g_rx);
	return (g_enabled ? ringPeek(&g_rx) : NULL);
}

void gameNetPop(void)
{
	flushIfAsked(&g_rx);
	ringPop(&g_rx);
}
