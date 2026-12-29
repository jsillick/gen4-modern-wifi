// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Jake Sillick
#pragma once

#include "types.h"


#ifdef __cplusplus
extern "C"
{
#endif

// Packet layer between us and the running firmware (HTC).
// Returns the same errors as ar6k_sdio.h/ar6k_boot.h or this one.
#define AR6K_ERR_PROTOCOL  (7u) // Unexpected data from the chip.

#define AR6K_HTC_MAX_SEND  (1600u) // Ethernet frames of the game. The mailbox has 2048 bytes.

// Services for AR6K_htcGetEndpoint().
typedef enum
{
	AR6K_SVC_WMI  = 0u,
	AR6K_SVC_BE   = 1u, // Best effort data.
	AR6K_SVC_BK   = 2u, // Background data.
	AR6K_SVC_VI   = 3u, // Video data.
	AR6K_SVC_VO   = 4u, // Voice data.
	AR6K_SVC_NUM  = 5u
} Ar6kService;

typedef struct
{
	u8 endpoint;
	u16 size;
	const u8 *data; // Valid until the next receive or send. 2 bytes aligned.
} Ar6kPacket;


// Waits for the firmware and connects all services.
u32 AR6K_htcStart(void);

u8 AR6K_htcGetEndpoint(const Ar6kService service);

// Sends 2 buffers as one packet. May receive and drop packets while waiting for credits.
// Whether AR6K_htcSend() can send without waiting. While it waits for credits, it throws away what it receives.
bool AR6K_htcCanSend(void);

u32 AR6K_htcSend(const u8 endpoint, const void *const head, const u32 headSize,
                 const void *const data, const u32 dataSize);

// Waits for a packet. Returns AR6K_ERR_TIMEOUT if there is none.
u32 AR6K_htcReceive(Ar6kPacket *const packet, const u32 timeoutMs);

#ifdef __cplusplus
} // extern "C"
#endif
