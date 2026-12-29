// SPDX-License-Identifier: GPL-3.0-or-later
// Native test of arm9/source/twl_wifi.c of Luma3DS: decrypting TwlBg's DS launcher, finding the code it changes and
// reading pokemon-modern-wifi-3ds.bin. Needs a copy of the launcher from TwlBg (not part of this repo):
//   launcher_patch_test <launcher.srl> <pokemon-modern-wifi-3ds.bin> <pokemon-modern-wifi-dsi.bin> [<decrypted launcher.srl>]
// macOS only: the AES of the 3DS is replaced by CommonCrypto.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <CommonCrypto/CommonCryptor.h>
#include "twl_wifi_stubs.h"

void addTwlWifi(u8 *code, u32 codeSize);

// The file that f_open() opens instead of sdmc:/_nds/pokemon-modern-wifi-3ds.bin, and the text of
// sdmc:/_nds/wifi_options.ini. NULL: there is none.
static const char *corePath, *optionsText = "[wifi]\nmodern_wifi = 1\n";
// The file that f_open() opens instead of sdmc:/_nds/pokemon-modern-wifi-input-3ds.bin. NULL: there is none.
static char *inputPath;
FRESULT f_open(FIL *file, const char *path, int mode)
{
	(void)mode;
	if(optionsText != NULL && strcmp(path, "sdmc:/_nds/wifi_options.ini") == 0)
	{
		*file = tmpfile();
		fputs(optionsText, *file);
		rewind(*file);
		return FR_OK;
	}
	if(inputPath != NULL && strcmp(path, "sdmc:/_nds/pokemon-modern-wifi-input-3ds.bin") == 0)
	{
		*file = fopen(inputPath, "rb");
		return *file != NULL ? FR_OK : FR_NO_FILE;
	}
	if(corePath == NULL || strcmp(path, "sdmc:/_nds/pokemon-modern-wifi-3ds.bin") != 0) return FR_NO_FILE;
	*file = fopen(corePath, "rb");
	return *file != NULL ? FR_OK : FR_NO_FILE;
}
FRESULT f_read(FIL *file, void *buf, UINT size, UINT *read) { *read = fread(buf, 1, size, *file); return FR_OK; }
FRESULT f_lseek(FIL *file, u32 offset) { return fseek(*file, offset, SEEK_SET) == 0 ? FR_OK : FR_NO_FILE; }
FRESULT f_close(FIL *file) { fclose(*file); return FR_OK; }
u32 f_size(FIL *file) { long pos = ftell(*file); fseek(*file, 0, SEEK_END); long n = ftell(*file); fseek(*file, pos, SEEK_SET); return n; }

u8 *memsearch(u8 *start, const void *pattern, u32 size, u32 patternSize)
{
	for(u32 i = 0; i + patternSize <= size; i++) if(memcmp(start + i, pattern, patternSize) == 0) return start + i;
	return NULL;
}

static void reverseBlocks(u8 *d, u32 n)
{
	for(u32 i = 0; i < n; i += 16) for(int j = 0; j < 8; j++) { u8 t = d[i + j]; d[i + j] = d[i + 15 - j]; d[i + 15 - j] = t; }
}

void twlModcrypt(void *data, u32 size, const u8 *key, const u8 *ctr)
{
	u8 k[16], c[16];
	for(int i = 0; i < 16; i++) { k[i] = key[15 - i]; c[i] = ctr[15 - i]; }
	reverseBlocks(data, size);
	CCCryptorRef r; size_t moved;
	CCCryptorCreateWithMode(kCCEncrypt, kCCModeCTR, kCCAlgorithmAES, ccNoPadding, c, k, 16, NULL, 0, 0, kCCModeOptionCTR_BE, &r);
	CCCryptorUpdate(r, data, size, data, size, &moved);
	CCCryptorRelease(r);
	reverseBlocks(data, size);
}

static u8 *load(const char *path, u32 *size)
{
	FILE *f = fopen(path, "rb");
	if(f == NULL) { printf("Can't open %s\n", path); exit(77); }
	fseek(f, 0, SEEK_END); *size = ftell(f); fseek(f, 0, SEEK_SET);
	u8 *buf = malloc(*size);
	if(fread(buf, 1, *size, f) != *size) exit(1);
	fclose(f);
	return buf;
}

static u32 rd(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }

#define CHECK(x) do { if(!(x)) { printf("check failed: %s (line %d)\n", #x, __LINE__); return 1; } } while(0)

int main(int argc, char **argv)
{
	if(argc < 4) { printf("usage: %s launcher.srl pokemon-modern-wifi-3ds.bin pokemon-modern-wifi-dsi.bin [decrypted.srl]\n", argv[0]); return 77; }
	u32 n, binSize;
	u8 *launcher = load(argv[1], &n), *bin = load(argv[2], &binSize);

	// The key and the counters in the header decrypt it.
	u8 *dec = malloc(n); memcpy(dec, launcher, n);
	twlModcrypt(dec + rd(dec + 0x220), rd(dec + 0x224), dec, dec + 0x300);
	twlModcrypt(dec + rd(dec + 0x228), rd(dec + 0x22C), dec, dec + 0x314);
	if(argc > 4) { u32 m; u8 *want = load(argv[4], &m); CHECK(m == n && memcmp(dec, want, n) == 0); }

	// Inside of other code, like in TwlBg.
	const u32 pad = 0x1000, total = n + 2 * pad;
	u8 *code = calloc(1, total), *before = malloc(total);
	memcpy(code + pad, launcher, n); memcpy(before, code, total);

	// Without pokemon-modern-wifi-3ds.bin, or with the one for the DSi, nothing changes.
	corePath = NULL; addTwlWifi(code, total); CHECK(memcmp(code, before, total) == 0);
	corePath = argv[3]; addTwlWifi(code, total); CHECK(memcmp(code, before, total) == 0);
	// Nor with Modern Wi-Fi off or without the options file.
	corePath = argv[2];
	optionsText = "modern_wifi = 0\n"; addTwlWifi(code, total); CHECK(memcmp(code, before, total) == 0);
	optionsText = NULL; addTwlWifi(code, total); CHECK(memcmp(code, before, total) == 0);
	optionsText = "modern_wifi = 1\n";

	corePath = argv[2];
	addTwlWifi(code, total);
	CHECK(memcmp(code, before, total) != 0);
	u8 *l = code + pad;

	// Decrypt the result and check what changed.
	twlModcrypt(l + rd(l + 0x220), rd(l + 0x224), l, l + 0x300);
	twlModcrypt(l + rd(l + 0x228), rd(l + 0x22C), l, l + 0x314);
	u32 changedArm9 = 0, changedArm7i = 0;
	for(u32 i = rd(l + 0x20); i < rd(l + 0x20) + rd(l + 0x2C); i++) changedArm9 += l[i] != dec[i];
	for(u32 i = rd(l + 0x1D0); i < rd(l + 0x1D0) + rd(l + 0x1DC); i++) changedArm7i += l[i] != dec[i];
	printf("Changed bytes: ARM9 %u, ARM7i %u\n", changedArm9, changedArm7i);
	CHECK(changedArm9 > 0 && changedArm9 <= 44 && changedArm7i > 0 && changedArm7i <= 36);
	CHECK(rd(l + 0x1C0) == rd(l + rd(l + 0x48)) && rd(l + 0x1CC) != 0); // ARM9i now points to our file.
	const u8 *program = l + rd(l + 0x1C0) + 4 + 16;
	CHECK(memcmp(program, bin, 0x10) == 0 && memcmp(program + 0x28, bin + 0x28, binSize - 0x28) == 0);
	CHECK(rd(program + 0x1C) == ((binSize + 3) & ~3u)); // DslInfo.coreSize
	const u8 *dslFile = program - 16;
	CHECK(rd(dslFile + 8) == 0 && rd(dslFile + 12) == 0); // No option files without their options.

	// With remote input on, its file (next to the core's) follows the program, ready for its slot.
	const char *slash = strrchr(argv[2], '/');
	const size_t dirLen = slash ? (size_t)(slash - argv[2] + 1) : 0;
	inputPath = malloc(dirLen + 64);
	memcpy(inputPath, argv[2], dirLen);
	strcpy(inputPath + dirLen, "pokemon-modern-wifi-input-3ds.bin");
	u32 inputSize;
	u8 *input = load(inputPath, &inputSize);
	memcpy(code, before, total);
	optionsText = "modern_wifi = 1\nremote_input = 1\n";
	addTwlWifi(code, total);
	CHECK(rd(dslFile + 8) == inputSize && rd(dslFile + 12) == 0);
	const u8 *module = program + rd(dslFile + 4);
	CHECK(memcmp(module, input, 16) == 0 && memcmp(module + 24, input + 24, inputSize - 24) == 0);
	CHECK(rd(module + 16) == inputSize); // fileSize
	u32 sum = 0x4D575344u;
	for(u32 i = 24; i < inputSize; i += 4) sum = (sum << 1 | sum >> 31) + rd(module + i);
	CHECK(rd(module + 20) == sum);
	optionsText = "modern_wifi = 1\n";
	inputPath = NULL;

	// A launcher where the code is different stays unchanged.
	memcpy(code, before, total);
	u8 *l2 = code + pad;
	twlModcrypt(l2 + rd(l2 + 0x228), rd(l2 + 0x22C), l2, l2 + 0x314);
	for(u32 i = rd(l2 + 0x1D0); i + 4 <= rd(l2 + 0x1D0) + rd(l2 + 0x1DC); i += 4) if(rd(l2 + i) == 0x13C00903) l2[i] ^= 1;
	twlModcrypt(l2 + rd(l2 + 0x228), rd(l2 + 0x22C), l2, l2 + 0x314);
	memcpy(before, code, total);
	addTwlWifi(code, total);
	CHECK(memcmp(code, before, total) == 0);

	puts("Launcher patch OK");
	return 0;
}
