// SPDX-License-Identifier: GPL-3.0-or-later AND MIT
/*
 *   This file is part of Luma3DS
 *   Copyright (C) 2026 Luma3DS contributors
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
 */

// Parts are based on DSiWifi under the MIT License (LICENSES/MIT.txt):
// SPDX-FileCopyrightText: 2021 Max Thomas (DSiWifi, https://maxthomas.dev)
// Protocol based on DSiWifi and the NWM system module.

#include <string.h>
#include "types.h"
#include "wifi/ar6k_htc.h"
#include "wifi/ar6k_boot.h"
#include "wifi/ar6k_sdio.h"
#include "platform.h"


// Function 1 registers.
#define MBOX0_END             (0x1000u) // Accessing the last byte marks the end of a message.
#define REG_ERROR_INT_STATUS  (0x402u)
#define REG_LOOKAHEAD_VALID   (0x405u)
#define REG_LOOKAHEAD0        (0x408u)
#define REG_INT_ENABLE        (0x418u) // 4 registers.

#define ERROR_INT_TX_OVERFLOW (1u)

#define MSG_READY             (1u)
#define MSG_CONNECT           (2u)
#define MSG_CONNECT_RESP      (3u)
#define MSG_SETUP_COMPLETE    (4u)

#define FLAG_NEED_CREDITS     (1u) // Send.
#define FLAG_TRAILER          (2u) // Receive.

#define TRAILER_CREDITS       (1u)

#define MAX_FRAME_SIZE        (2048u)
#define NUM_ENDPOINTS         (9u)

typedef struct
{
	u8 endpoint;
	u8 flags;
	u16 size;       // Without header and padding.
	u8 trailerSize; // Receive only.
	u8 unused;
} FrameHeader;
static_assert(sizeof(FrameHeader) == 6, "Error: FrameHeader has the wrong size!");

#define TRY(expr)  do {const u32 tryRes = (expr); if(tryRes != 0) return tryRes;} while(0)


static u32 g_credits = 0;
static u8 g_endpoints[AR6K_SVC_NUM] = {0};
alignas(32) static u8 g_rxBuf[MAX_FRAME_SIZE];



static u32 paddedSize(const u32 size)
{
	return (size + AR6K_BLOCK_SIZE - 1) & ~(AR6K_BLOCK_SIZE - 1);
}

// Frames go to and come from the mailbox in one command. Each command takes a while, so a command per block limited us
// to about 195 big frames per second, and a command per byte made a big packet take several frames. In case a chip
// doesn't take that, the fallbacks are a command per block and, for writes, per byte.
#ifdef __ARM11__
static bool g_singleBlocks = true; // gba/wifi/tmio.c can only read single blocks.
static bool g_bytesOnly = true;
#else
static bool g_singleBlocks = false;
static bool g_bytesOnly = false;
#endif
#define MAX_SEND_SIZE ((sizeof(FrameHeader) + AR6K_HTC_MAX_SEND + AR6K_BLOCK_SIZE - 1) & ~(AR6K_BLOCK_SIZE - 1))
alignas(4) static u8 g_txBuf[MAX_SEND_SIZE];

static u32 transferFrame(const bool write, const u32 addr, u8 *const buf, const u32 size)
{
	const u32 blocks = size / AR6K_BLOCK_SIZE;
	if(!g_singleBlocks && blocks > 1)
	{
		const u32 res = (write ? AR6K_writeBlocks(1, addr, buf, blocks) : AR6K_readBlocks(1, addr, buf, blocks));
		if(res == 0) return 0;
		// Nothing counts until the last byte of the mailbox is reached, so starting again is fine.
		g_singleBlocks = true;
	}
	for(u32 i = 0; i < size; i += AR6K_BLOCK_SIZE)
	{
		if(write) TRY(AR6K_writeBlocks(1, addr + i, buf + i, 1));
		else      TRY(AR6K_readBlocks(1, addr + i, buf + i, 1));
	}
	return 0;
}

typedef struct
{
	const u8 *part[3];
	u32 partSize[3];
} FrameParts;

// The next size bytes of the frame, zeros after its end.
static void copyParts(FrameParts *const parts, u8 *out, u32 size)
{
	for(u32 i = 0; i < 3 && size > 0; i++)
	{
		const u32 n = (parts->partSize[i] < size ? parts->partSize[i] : size);
		memcpy(out, parts->part[i], n);
		parts->part[i]     += n;
		parts->partSize[i] -= n;
		out  += n;
		size -= n;
	}
	memset(out, 0, size);
}

static u32 writeFrame(FrameParts parts, const u32 paddedTotal)
{
	if(paddedTotal > MAX_SEND_SIZE) return AR6K_ERR_PROTOCOL;
	u32 addr = MBOX0_END - paddedTotal;
	if(!g_bytesOnly)
	{
		const FrameParts start = parts;
		copyParts(&parts, g_txBuf, paddedTotal);
		if(transferFrame(true, addr, g_txBuf, paddedTotal) == 0) return 0;

		g_bytesOnly = true;
		parts = start;
	}

	while(addr < MBOX0_END)
	{
		copyParts(&parts, g_txBuf, 1);
		TRY(AR6K_write8(1, addr++, g_txBuf[0]));
	}

	return 0;
}

static u32 sendFrame(const u8 endpoint, const u8 flags, const void *const head, const u32 headSize,
                     const void *const data, const u32 dataSize)
{
	const FrameHeader header = {endpoint, flags, headSize + dataSize, 0, 0};
	const FrameParts parts = {{(const u8*)&header, (const u8*)head, (const u8*)data}, {sizeof(header), headSize, dataSize}};
	TRY(writeFrame(parts, paddedSize(sizeof(header) + headSize + dataSize)));

	u8 err;
	TRY(AR6K_read8(1, REG_ERROR_INT_STATUS, &err));
	return (err & ERROR_INT_TX_OVERFLOW ? AR6K_ERR_OVERFLOW : 0);
}

static void parseTrailer(const u8 *trailer, u32 size)
{
	while(size >= 2)
	{
		const u32 recordSize = trailer[1];
		if(recordSize > size - 2) break;

		if(trailer[0] == TRAILER_CREDITS)
		{
			// Pairs of endpoint and credits.
			for(u32 i = 0; i + 1 < recordSize; i += 2) g_credits += trailer[2 + i + 1];
		}

		trailer += 2 + recordSize;
		size -= 2 + recordSize;
	}
}

u32 AR6K_htcReceive(Ar6kPacket *const packet, const u32 timeoutMs)
{
	const u32 start = getMs();
	while(1)
	{
		u8 valid;
		TRY(AR6K_read8(1, REG_LOOKAHEAD_VALID, &valid));
		if(valid & 1) break;
		if(getMs() - start >= timeoutMs) return AR6K_ERR_TIMEOUT;

		coWait();
	}

	// Get the size from the first 4 bytes without taking them out of the mailbox.
	u32 lookahead;
	TRY(AR6K_readReg32(REG_LOOKAHEAD0, &lookahead));
	const u32 frameSize = paddedSize(sizeof(FrameHeader) + (lookahead>>16));
	if((lookahead & 0xFFu) >= NUM_ENDPOINTS || frameSize > MAX_FRAME_SIZE) return AR6K_ERR_PROTOCOL;

	TRY(transferFrame(false, MBOX0_END - frameSize, g_rxBuf, frameSize));
	if(memcmp(g_rxBuf, &lookahead, 4) != 0) return AR6K_ERR_PROTOCOL;

	const FrameHeader *const header = (const FrameHeader*)g_rxBuf;
	const u8 *const data = &g_rxBuf[sizeof(FrameHeader)];
	u32 size = header->size;
	if(header->flags & FLAG_TRAILER)
	{
		const u32 trailerSize = header->trailerSize;
		if(trailerSize > size) return AR6K_ERR_PROTOCOL;
		size -= trailerSize;
		parseTrailer(data + size, trailerSize);
	}

	packet->endpoint = header->endpoint;
	packet->size     = size;
	packet->data     = data;

	return 0;
}

bool AR6K_htcCanSend(void)
{
	return g_credits != 0;
}

u32 AR6K_htcSend(const u8 endpoint, const void *const head, const u32 headSize,
                 const void *const data, const u32 dataSize)
{
	if(headSize + dataSize > AR6K_HTC_MAX_SEND) return AR6K_ERR_PROTOCOL;

	while(g_credits == 0)
	{
		Ar6kPacket dropped;
		TRY(AR6K_htcReceive(&dropped, 1000));
	}
	g_credits--;

	return sendFrame(endpoint, FLAG_NEED_CREDITS, head, headSize, data, dataSize);
}

// Waits for a control message.
static u32 receiveMsg(const u16 id, const u32 minSize, const u8 **const msg)
{
	Ar6kPacket packet;
	TRY(AR6K_htcReceive(&packet, 2000));

	*msg = packet.data;
	const bool ok = packet.endpoint == 0 && packet.size >= minSize && *(const u16*)packet.data == id;
	return (ok ? 0 : AR6K_ERR_PROTOCOL);
}

static u32 connectService(const Ar6kService service)
{
	// ID, service, flags, meta data size and padding.
	// Flags: Reduce credit dribble at half of the credits. Not for control.
	const u16 msg[4] = {MSG_CONNECT, 0x100u + service, (service == AR6K_SVC_WMI ? 0 : 5), 0};
	TRY(sendFrame(0, 0, msg, sizeof(msg), NULL, 0));

	// ID (2), service (2), status, endpoint, max message size (2), meta data size, padding.
	const u8 *resp;
	TRY(receiveMsg(MSG_CONNECT_RESP, 10, &resp));
	if(((const u16*)resp)[1] != msg[1] || resp[4] != 0 || resp[5] == 0 || resp[5] >= NUM_ENDPOINTS)
		return AR6K_ERR_PROTOCOL;
	g_endpoints[service] = resp[5];

	return 0;
}

u32 AR6K_htcStart(void)
{
	// ID, credits, credit size.
	const u8 *msg;
	g_credits = 0;
	TRY(receiveMsg(MSG_READY, 6, &msg));
	const u32 credits = ((const u16*)msg)[1];

	for(u32 i = 0; i < AR6K_SVC_NUM; i++) TRY(connectService(i));

	const u16 complete = MSG_SETUP_COMPLETE;
	TRY(sendFrame(0, 0, &complete, sizeof(complete), NULL, 0));
	g_credits = credits;

	return 0;
}

#ifdef __ARM11__
u32 AR6K_htcStop(void)
{
	for(u32 i = 0; i < 4; i++) TRY(AR6K_write8(1, REG_INT_ENABLE + i, 0));

	u32 res = 0;
	for(u32 i = 0; i < 100 && res == 0; i++)
	{
		Ar6kPacket dropped;
		res = AR6K_htcReceive(&dropped, 0);
	}
	return (res == AR6K_ERR_TIMEOUT ? 0 : res);
}
#endif

u8 AR6K_htcGetEndpoint(const Ar6kService service)
{
	return g_endpoints[service];
}
