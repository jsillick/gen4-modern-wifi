// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Jake Sillick
#pragma once

#include "types.h"


#ifdef __cplusplus
extern "C"
{
#endif

// Everything needed for the WPA-PSK and WPA2-PSK key exchange. The WiFi chip encrypts the data itself.
// No hardware access so it can be tested on a PC.
#define SHA1_SIZE  (20u)
#define MD5_SIZE   (16u)


void hmacSha1(const void *const key, const u32 keySize, const void *const data, const u32 size, u8 out[SHA1_SIZE]);

// Only for the key exchange with TKIP as the pairwise cipher.
void hmacMd5(const void *const key, const u32 keySize, const void *const data, const u32 size, u8 out[MD5_SIZE]);

// RC4 that throws the first skip bytes of the key stream away. Encrypts and decrypts data in place.
// Only for the key exchange with TKIP as the pairwise cipher.
void rc4Skip(const u8 *const key, const u32 keySize, const u32 skip, u8 *const data, const u32 size);

// Key expansion (PRF-n of IEEE 802.11).
void wpaPrf(const void *const key, const u32 keySize, const char *const label,
            const void *const data, const u32 size, u8 *out, u32 outSize);

// Calculates the tables for aesUnwrap(), which does it itself if needed. Call it before the key exchange to save time.
void aesPrepare(void);

// AES-128 key unwrap (RFC 3394). size is the wrapped size. out gets size - 8 bytes.
// Returns false if the data is corrupted or the key is wrong.
bool aesUnwrap(const u8 key[16], const u8 *const in, const u32 size, u8 *const out);

#ifdef __cplusplus
} // extern "C"
#endif
