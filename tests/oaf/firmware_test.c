// SPDX-License-Identifier: GPL-3.0-or-later
// source/arm9/wifi_firmware.c and ctrnand.c with a made-up eMMC and a made-up system module with random "firmware".
// AES is replaced by something simple that also depends on the key, the slot and the counter.
#include "disk.h"
#include "arm9/fat_ro.c"
#include "arm9/wifi_firmware.h"
#include "gen3_firmware.h"

// Instead of the fixed addresses.
alignas(32) static u8 g_request[32], g_firmware[GEN3_FIRMWARE_SIZE + 64];
alignas(4) static u8 g_work[WIFI_WORK_SIZE];
#undef GEN3_REQUEST_ADDR
#undef GEN3_FIRMWARE_ADDR
#undef GEN3_WORK_ADDR
#define GEN3_REQUEST_ADDR   g_request
#define GEN3_FIRMWARE_ADDR  g_firmware
#define GEN3_WORK_ADDR      g_work

static u16 g_socinfo;
#include "arm9/drivers/cfg9.h"
static Cfg9* fakeCfg9(void);
#define getCfg9Regs fakeCfg9
#define get32 get32Nand
#include "arm9/ctrnand.c"
#undef get32
#define get32 get32Ncch
#include "arm9/wifi_firmware.c"

#define BASE         (0x100000u)
#define CTR_START    (5000u)  // In sectors.
#define FAT_START    (37u)
#define FAT_SECTORS  (40000u)
#define EMMC_SECTORS (CTR_START + FAT_START + FAT_SECTORS + 100)

static u8 g_emmc[EMMC_SECTORS * 512];
static u8 g_module[0x40000], g_expected[0x10000];
static u32 g_moduleSize, g_expectedSize, g_inits = 0;
static u8 g_keyY[64][16];

// ---- Hardware ----

static Cfg9* fakeCfg9(void)
{
	static u8 regs[sizeof(Cfg9)];
	memcpy(regs + offsetof(Cfg9, socinfo), &g_socinfo, 2);
	return (Cfg9*)regs;
}
void invalidateDCacheRange(const void *base, size_t size) { (void)base; (void)size; }
void flushDCacheRange(const void *base, size_t size) { (void)base; (void)size; }

// The real one, because the counter for the eMMC is part of it.
void sha(const u32 *data, u32 size, u32 *const hash, u16 params, u16 endian)
{
	assert(params == (SHA_IN_BIG | SHA_256_MODE) && endian == SHA_OUT_BIG && ((uintptr_t)data & 3) == 0);
	static const u32 k[64] = {
		0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
		0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
		0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
		0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
	u32 h[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
	const u32 blocks = (size + 9 + 63) / 64;
	for(u32 b = 0; b < blocks; b++)
	{
		u8 buf[64] = {0};
		const u32 pos = b * 64;
		if(pos < size) memcpy(buf, (const u8*)data + pos, size - pos < 64 ? size - pos : 64);
		if(size >= pos && size < pos + 64) buf[size - pos] = 0x80;
		if(b == blocks - 1) for(u32 i = 0; i < 4; i++) buf[63 - i] = (size * 8)>>(i * 8);
		u32 w[64], s[8];
		for(u32 i = 0; i < 16; i++) w[i] = (u32)buf[i*4]<<24 | buf[i*4+1]<<16 | buf[i*4+2]<<8 | buf[i*4+3];
#define R(x, n) ((x)>>(n) | (x)<<(32 - (n)))
		for(u32 i = 16; i < 64; i++) w[i] = w[i-16] + (R(w[i-15],7) ^ R(w[i-15],18) ^ w[i-15]>>3) + w[i-7] + (R(w[i-2],17) ^ R(w[i-2],19) ^ w[i-2]>>10);
		memcpy(s, h, 32);
		for(u32 i = 0; i < 64; i++)
		{
			const u32 t1 = s[7] + (R(s[4],6) ^ R(s[4],11) ^ R(s[4],25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + k[i] + w[i];
			const u32 t2 = (R(s[0],2) ^ R(s[0],13) ^ R(s[0],22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
			memmove(s + 1, s, 28);
			s[4] += t1;
			s[0] = t1 + t2;
		}
		for(u32 i = 0; i < 8; i++) h[i] += s[i];
	}
	for(u32 i = 0; i < 8; i++) hash[i] = __builtin_bswap32(h[i]);
}

void aesSetKeyY(u8 slot, const u8 key[16]) { memcpy(g_keyY[slot], key, 16); }
void aesCtr(u8 slot, const u8 ctr[16], u32 block, void *data, u32 size)
{
	assert(size % 16 == 0 && ((uintptr_t)data & 3) == 0);
	u32 key = slot * 0x9E3779B1u;
	for(u32 i = 0; i < 16; i++) key = (key ^ g_keyY[slot][i] ^ ctr[i]<<8) * 0x01000193u;
	for(u32 i = 0; i < size / 4; i++) ((u32*)data)[i] ^= (key + block + i / 4) * 0x85EBCA6Bu + i % 4;
}

// What the controller returns. The checksum isn't part of it, so the highest byte is 0.
static const u32 CID[4] = {0x33221100, 0x77665544, 0xBBAA9988, 0x00EEDDCC};
u32 SDMMC_getCid(const u8 dev, u32 out[4])
{
	assert(dev == SDMMC_DEV_eMMC);
	// Like getResponse() in tmio.c.
	out[0] = CID[3]<<8 | CID[2]>>24;
	out[1] = CID[2]<<8 | CID[1]>>24;
	out[2] = CID[1]<<8 | CID[0]>>24;
	out[3] = CID[0]<<8;
	return SDMMC_ERR_NONE;
}
static u32 g_initResult = SDMMC_ERR_NONE;
u32 SDMMC_init(const u8 dev) { assert(dev == SDMMC_DEV_eMMC); g_inits++; return g_initResult; }
u32 SDMMC_deinit(const u8 dev) { assert(dev == SDMMC_DEV_eMMC); g_inits--; return SDMMC_ERR_NONE; }
u32 SDMMC_getSectors(const u8 dev) { assert(dev == SDMMC_DEV_eMMC); return EMMC_SECTORS; }
u32 SDMMC_readSectors(const u8 dev, u32 sector, void *const buf, const u16 count)
{
	assert(dev == SDMMC_DEV_eMMC && count != 0 && ((uintptr_t)buf & 3) == 0);
	if(sector >= EMMC_SECTORS || count > EMMC_SECTORS - sector) return SDMMC_ERR_SECT_RW;
	memcpy(buf, g_emmc + (size_t)sector * 512, (size_t)count * 512);
	return SDMMC_ERR_NONE;
}

// ---- The module ----

static u8 random8(void) { return rand()>>8; }
static void put32(u8 *const p, const u32 val) { memcpy(p, &val, 4); }

static u32 makeCode(u8 *code, const bool withPool)
{
	static const u32 sizes[4] = {6001, 488, 790, 56};
	static const u32 addrs[4] = {MAIN_ADDR, DATA_ADDR, STUB_ADDR, MAIN_ADDR};
	u32 size = 0, start[4], end[4];
	while(size < 0x3000) code[size++] = random8();
	size += 0x4000; // Zeros. Something to compress.

	memcpy(g_expected, "A6FW", 4);
	g_expectedSize = 36;
	for(u32 i = 0; i < 4; i++)
	{
		start[i] = BASE + size;
		for(u32 j = 0; j < sizes[i]; j++) g_expected[g_expectedSize++] = code[size++] = random8();
		end[i] = BASE + size;
		size += 1 + rand() % 40;
		put32(&g_expected[4 + i * 8], addrs[i]);
		put32(&g_expected[8 + i * 8], sizes[i]);
	}

	size = (size + 0x803) & ~3u;
	const u32 pool[16] = {MAIN_ADDR, 0, end[0], start[0], BASE + 9, BASE, BASE + 9, BASE, end[1], start[1], DATA_ADDR,
	                      end[2], start[2], withPool ? STUB_ADDR : 1, end[3], start[3]};
	memcpy(&code[size], pool, sizeof(pool));
	return size + sizeof(pool) + 0x100;
}

// Backwards LZSS. Only looks for repeated bytes, that's enough for the zeros.
static u32 compress(u8 *out, const u8 *in, const u32 size)
{
	static u8 rev[0x20000]; // From the end to the start.
	u32 pos = size, n = 0;
	while(pos > 0x3100) // The start stays as it is, so the rest can be decompressed in place.
	{
		u8 *const flags = &rev[n++];
		*flags = 0;
		for(u32 bit = 0; bit < 8; bit++)
		{
			u32 len = 0;
			while(len < 18 && pos + 2 < size && in[pos - 1 - len] == in[pos + 2 - len]) len++; // 3 bytes back.
			if(len >= 3)
			{
				*flags |= 0x80>>bit;
				rev[n++] = (len - 3)<<4;
				rev[n++] = 0;
				pos -= len;
			}
			else rev[n++] = in[--pos];
		}
	}

	memcpy(out, in, pos);
	for(u32 i = 0; i < n; i++) out[pos + i] = rev[n - 1 - i];
	u32 outSize = pos + n, pad = 0;
	for(; (outSize & 3) != 0; pad++) out[outSize++] = 0xFF;
	put32(&out[outSize], (8 + pad)<<24 | (n + 8 + pad));
	put32(&out[outSize + 4], size - outSize - 8);
	assert(size > outSize + 8);
	return outSize + 8;
}

static u8* makeModule(const bool compressed, const bool encrypted, const u32 exeFsOffset, const bool withPool)
{
	static u8 code[0x20000];
	memset(g_module, 0, sizeof(g_module));
	memset(code, 0, sizeof(code));
	const u32 codeSize = makeCode(code, withPool);
	u8 *const exHeader = g_module + NCCH_EXHEADER, *const exeFs = g_module + exeFsOffset * MEDIA_UNIT, *const data = exeFs + 0x200;
	u32 size = codeSize;
	if(compressed) size = compress(data, code, codeSize);
	else memcpy(data, code, codeSize);

	for(u32 i = 0; i < 0x100; i++) g_module[i] = random8();
	for(u32 i = 0; i < 8; i++) g_module[NCCH_PARTITION_ID + i] = random8();
	const u32 units = (0x200 + size + 0x1FF) / MEDIA_UNIT;
	memcpy(g_module + NCCH_MAGIC, "NCCH", 4);
	put32(g_module + NCCH_EXHEADER_SIZE, 0x400);
	put32(g_module + NCCH_EXEFS_OFFSET, exeFsOffset);
	put32(g_module + NCCH_EXEFS_SIZE, units);
	g_module[NCCH_FLAGS + 7] = encrypted ? 2 : 4;
	exHeader[EXHEADER_FLAG] = compressed ? 1 : 0;
	put32(exHeader + EXHEADER_TEXT_ADDR, BASE);
	memcpy(exeFs, ".code\0\0", 8);
	put32(exeFs + 12, size);
	sha((u32*)exHeader, 0x400, (u32*)(g_module + NCCH_EXHEADER_HASH), SHA_IN_BIG | SHA_256_MODE, SHA_OUT_BIG);
	sha((u32*)data, size, (u32*)(exeFs + EXEFS_FIRST_HASH), SHA_IN_BIG | SHA_256_MODE, SHA_OUT_BIG);
	if(encrypted)
	{
		decryptSection(g_module, 1, exHeader, 0x800);
		decryptSection(g_module, 2, exeFs, units * MEDIA_UNIT);
	}
	g_moduleSize = (exeFsOffset + units) * MEDIA_UNIT;
	return g_module;
}

// ---- The eMMC ----

#define APP  "title/00040130/00002d02/content/00000021.app"
static void makeEmmc(const bool withApp)
{
	const u8 slot = (g_socinfo & SOCINFO_LGR1 ? 5 : 4);
	alignas(4) u8 hash[32];
	sha(CID, 16, (u32*)hash, SHA_IN_BIG | SHA_256_MODE, SHA_OUT_BIG);

	f_unlink(APP);
	if(withApp) writeFile(APP, g_module, g_moduleSize);

	memset(g_emmc, 0x5A, sizeof(g_emmc));
	memset(g_emmc, 0, 512);
	memcpy(g_emmc + 0x100, "NCSD", 4);
	const u8 types[8] = {1, 4, 3, 3, 1}; // The first one is for DSi mode.
	memcpy(g_emmc + 0x110, types, 8);
	put32(g_emmc + 0x124, 100);
	put32(g_emmc + 0x120 + 4 * 8, CTR_START);
	put32(g_emmc + 0x124 + 4 * 8, FAT_START + FAT_SECTORS);
	u8 *const ctr = g_emmc + CTR_START * 512;
	memset(ctr, 0, 512);
	ctr[0x1FE] = 0x55;
	ctr[0x1FF] = 0xAA;
	put32(ctr + 0x1C6, FAT_START);
	put32(ctr + 0x1CA, FAT_SECTORS);
	memcpy(ctr + FAT_START * 512, g_disk, FAT_SECTORS * 512);
	aesCtr(slot, hash, CTR_START * 32, ctr, (FAT_START + FAT_SECTORS) * 512);
}

static u32 g_error;
static u32 get(const u32 maxSize)
{
	static u8 out[0x10000] __attribute__((aligned(4)));
	memset(out, 0xAA, sizeof(out));
	const u32 size = readWifiFirmware(out, maxSize, g_work, &g_error);
	for(u32 i = maxSize; i < sizeof(out); i++) assert(out[i] == 0xAA);
	if(size == 0 && getenv("V") != NULL) printf("error %u\n", g_error); // To see why a test fails.
	assert(g_inits == 0 && (size == 0) == (g_error != GEN3_FW_OK));
	if(size != 0) assert(size == g_expectedSize && memcmp(out, g_expected, size) == 0);
	return size;
}
static u32 error(void) { makeEmmc(true); assert(get(0x8000) == 0); return g_error; }

int main(void)
{
	// Check our SHA-256 first: "abc".
	alignas(4) u8 hash[32];
	alignas(4) static const char abc[4] = "abc";
	sha((const u32*)abc, 3, (u32*)hash, SHA_IN_BIG | SHA_256_MODE, SHA_OUT_BIG);
	assert(memcmp(hash, "\xba\x78\x16\xbf\x8f\x01\xcf\xea", 8) == 0);

	makeDisk(FAT_SECTORS, FM_FAT, 1024);
	assert(f_mkdir("title") == FR_OK && f_mkdir("title/00040130") == FR_OK && f_mkdir("title/00040130/00002d02") == FR_OK &&
	       f_mkdir("title/00040130/00002d02/content") == FR_OK && f_mkdir("title/00040130/00002d02/content/cmd") == FR_OK);
	writeFile("title/00040130/00002d02/content/00000016.tmd", "abc", 3);

	for(u32 i = 0; i < 20; i++)
	{
		srand(i);
		g_socinfo = (i % 2 == 0 ? 7 : 1); // New 3DS and old one.
		makeModule(true, true, 6, true);   makeEmmc(true); assert(get(0x8000) != 0);
		makeModule(false, true, 6, true);  makeEmmc(true); assert(get(0x8000) != 0);
		makeModule(true, false, 5, true);  makeEmmc(true); assert(get(0x8000) != 0);
	}

	// Space.
	makeModule(true, true, 6, true);
	makeEmmc(true);
	assert(get(g_expectedSize) == g_expectedSize && get(g_expectedSize - 1) == 0 && get(36) == 0 && get(0) == 0);

	// Damaged or unknown modules.
	makeModule(true, true, 6, false);                                   assert(error() == GEN3_FW_ERR_UNKNOWN);
	makeModule(true, true, 6, true)[g_moduleSize / 2] ^= 1;             assert(error() == GEN3_FW_ERR_CODE);
	makeModule(true, true, 6, true)[0x300] ^= 1;                        assert(error() == GEN3_FW_ERR_EXHEADER);
	makeModule(true, true, 6, true)[0] ^= 1;                            assert(error() == GEN3_FW_ERR_EXHEADER); // Wrong key.
	makeModule(true, true, 6, true)[NCCH_FLAGS + 3] = 1;                assert(error() == GEN3_FW_ERR_NCCH);     // Newer key.
	makeModule(true, true, 6, true)[NCCH_FLAGS + 7] |= 0x20;            assert(error() == GEN3_FW_ERR_NCCH);
	put32(makeModule(true, true, 6, true) + NCCH_EXEFS_OFFSET, ~0u);    assert(error() == GEN3_FW_ERR_EXEFS);
	put32(makeModule(true, true, 6, true) + NCCH_EXEFS_SIZE, ~0u>>1);   assert(error() == GEN3_FW_ERR_EXEFS);
	makeModule(true, true, 6, true)[NCCH_MAGIC] = 0;                    assert(error() == GEN3_FW_ERR_NCCH);
	makeModule(true, true, 6, true); g_moduleSize /= 2;                 assert(error() == GEN3_FW_ERR_EXEFS);
	makeModule(true, true, 6, true); g_moduleSize = 0;                  assert(error() == GEN3_FW_ERR_READ);

	// Compressed data that is damaged, but has a correct hash.
	for(u32 i = 0; i < 3000; i++)
	{
		makeModule(true, false, 5, true);
		u8 *const exeFs = g_module + 5 * MEDIA_UNIT;
		const u32 size = get32(exeFs + 12);
		const u32 range = (i % 2 == 0 ? 8 : size);
		for(u32 j = 0; j < 3; j++) exeFs[0x200 + size - 1 - (u32)rand() % range] = random8();
		static u8 code[MAX_CODE_SIZE];
		memcpy(code, exeFs + 0x200, size);
		decompress(code, size, (i % 3 == 0 ? size + 100 : MAX_CODE_SIZE));
	}

	// A damaged eMMC.
	makeModule(true, true, 6, true);
	makeEmmc(true);
	g_initResult = SDMMC_ERR_NO_CARD; assert(get(0x8000) == 0 && g_error == GEN3_FW_ERR_EMMC); g_initResult = SDMMC_ERR_NONE;
	g_socinfo ^= 6;                   assert(get(0x8000) == 0 && g_error == GEN3_FW_ERR_MBR);  g_socinfo ^= 6; // Wrong key.
	g_emmc[0x100] ^= 1;               assert(get(0x8000) == 0 && g_error == GEN3_FW_ERR_NCSD); g_emmc[0x100] ^= 1;
	g_emmc[0x114] = 3;                assert(get(0x8000) == 0 && g_error == GEN3_FW_ERR_NCSD); g_emmc[0x114] = 1;
	put32(g_emmc + 0x140, ~0u);       assert(get(0x8000) == 0 && g_error == GEN3_FW_ERR_NCSD); put32(g_emmc + 0x140, CTR_START);
	put32(g_emmc + 0x144, EMMC_SECTORS); assert(get(0x8000) == 0 && g_error == GEN3_FW_ERR_NCSD); put32(g_emmc + 0x144, FAT_START + FAT_SECTORS);
	g_emmc[(CTR_START + FAT_START) * 512 + 510] ^= 1; assert(get(0x8000) == 0 && g_error == GEN3_FW_ERR_FAT);
	makeEmmc(false);                  assert(get(0x8000) == 0 && g_error == GEN3_FW_ERR_NO_FILE);

	// The request of the ARM11.
	makeEmmc(true);
	Gen3Request *const req = (Gen3Request*)g_request;
	handleFirmwareRequest(); // Nothing.
	assert(req->state == GEN3_REQ_NONE && g_firmware[0] == 0);
	req->magic = GEN3_REQUEST_MAGIC;
	req->state = GEN3_REQ_WAITING;
	handleFirmwareRequest();
	assert(req->state == GEN3_REQ_WAITING);
	req->notMagic = ~GEN3_REQUEST_MAGIC;
	handleFirmwareRequest();
	assert(req->state == GEN3_REQ_DONE && req->error == GEN3_FW_OK && req->size == g_expectedSize && memcmp(g_firmware, g_expected, g_expectedSize) == 0);
	g_firmware[0] = 0;
	handleFirmwareRequest(); // Only once.
	assert(g_firmware[0] == 0);
	makeEmmc(false);
	req->state = GEN3_REQ_WAITING;
	handleFirmwareRequest();
	assert(req->state == GEN3_REQ_DONE && req->error == GEN3_FW_ERR_NO_FILE && req->size == 0);

	puts("Firmware OK");
	return 0;
}
