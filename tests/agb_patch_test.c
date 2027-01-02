// SPDX-License-Identifier: GPL-3.0-or-later
// usage: agb_patch_test pokemon-gen3-3ds-link.bin
// arm9/source/agb_wifi.c of Luma3DS adds the program for GBA games to something that has the same code as AgbBg in the
// places where Luma looks. Damaged or missing files must not change anything.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "agb_wifi.inc" // agb_wifi.c with rand() as REG_PRNG.

#define MAX_SIZE   0x100000u
#define CODE_OFFS  0xC00u
#define CODE_SIZE  0x20000u
#define BSS_SIZE   0x2000u
#define FAST_OFFS  0x1000u  // The code for AXIWRAM.
#define FAST_SIZE  0x10000u
#define VARS       (FAST_MEM_ADDR + FAST_SIZE + 0x100u)

// ---- What the code needs from Luma ----
static u8 fileData[0x80000]; static u32 fileSize, filePos; static int opened; static bool noFile, readFails;
static const char *address = NULL; static bool isAddress; // wifi_address.txt
FRESULT f_open(FIL *fp, const TCHAR *path, BYTE mode)
{
	assert(opened == 0); // One after the other.
	isAddress = strcmp(path, "sdmc:/_nds/wifi_address.txt") == 0;
	if(isAddress) { assert(mode == FA_READ); if(address == NULL) return FR_NO_FILE; opened++; return FR_OK; }
	assert(strcmp(path, "sdmc:/_nds/pokemon-gen3-3ds-link.bin") == 0 && mode == FA_READ);
	if(noFile) return FR_NO_FILE;
	fp->obj.objsize = fileSize; filePos = 0; opened++; return FR_OK;
}
FRESULT f_close(FIL *fp) { (void)fp; opened--; return FR_OK; }
FRESULT f_lseek(FIL *fp, FSIZE_t pos) { (void)fp; filePos = pos; return FR_OK; }
FRESULT f_read(FIL *fp, void *buf, UINT size, UINT *read)
{
	if(isAddress) { *read = (strlen(address) < size ? strlen(address) : size); memcpy(buf, address, *read); return FR_OK; }
	(void)fp; if(readFails && size > 100) return FR_DISK_ERR;
	*read = (size > fileSize - filePos ? fileSize - filePos : size); memcpy(buf, fileData + filePos, *read); filePos += *read; return FR_OK;
}
static u32 firmwareSize = 0x7FFD;
u32 readWifiNetworks(DswNetwork networks[DSW_MAX_NETWORKS]) { memset(networks, 0, DSW_MAX_NETWORKS * sizeof(DswNetwork)); networks[0].ssidSize = 4; return 1; }
u32 readWifiFirmware(void *out, u32 maxSize) { assert(((uintptr_t)out & 3) == 0 && maxSize == 0x8000); memset(out, 0x5A, firmwareSize); return firmwareSize; }
u8 *memsearch(u8 *start, const void *pattern, u32 size, u32 patternSize)
{
	for(u32 i = 0; i + patternSize <= size; i++) if(memcmp(start + i, pattern, patternSize) == 0) return start + i;
	return NULL;
}

// ---- AgbBg ----
static u8 image[MAX_SIZE] __attribute__((aligned(8))), before[MAX_SIZE];
static u8 *const code = image + CODE_OFFS;
static u32 baseAddr;
static void put(u32 offset, const void *data, u32 size) { memcpy(code + offset, data, size); }
static void put32(u32 offset, u32 val) { put(offset, &val, 4); }
static u32 blTarget(u32 offset, u32 addr) { return readThumbBl((const u16*)(code + offset), addr); }
#define FAST_ADDR(offset) (FAST_MEM_ADDR + (offset) - FAST_OFFS)
enum { INIT = 0x100, INPUT = 0x3002, PRESENT = 0x4000, LOADED = 0x5000, EVENT = 0x6000, NOTICE = 0x7002 };
static void makeAgbBg(void)
{
	memset(image, 0xEE, sizeof(image));
	Cxi *const cxi = (Cxi*)image; memset(cxi, 0, sizeof(*cxi));
	cxi->exHeader.systemControlInfo.textCodeSet.address = baseAddr;
	cxi->exHeader.systemControlInfo.dataCodeSet.size = 0x4000; cxi->exHeader.systemControlInfo.bssSize = BSS_SIZE;
	const u32 params[4] = {baseAddr + FAST_OFFS, FAST_SIZE, FAST_MEM_ADDR + FAST_SIZE, 0x8000}; put(0x40, params, 16);
	static const u8 init[] = {0x24, 0x48, 0x00, 0xF0, 0x21, 0xF9, 0x20, 0x68}; put(INIT, init, 8);
	static const u8 input[] = {0x40, 0x20, 0x20, 0x40, 0x20, 0x21, 0x21, 0x40, 0x40, 0x00, 0x49, 0x08}; put(INPUT, input, 12); put32(INPUT + 0x36, VARS);
	static const u8 present[] = {0x00, 0x92, 0x01, 0x90, 0x04, 0x9A, 0x73, 0x46, 0x28, 0x46, 0x02, 0x91}; put(PRESENT, present, 12);
	writeThumbBl((u16*)(code + PRESENT + 12), FAST_ADDR(PRESENT + 12), FAST_ADDR(0x8000));
	static const u8 loaded[] = {0x12, 0xF0, 0xEA, 0xFD, 0xC0, 0x17, 0x40, 0x1C, 0x29, 0xD0}; put(LOADED, loaded, 10);
	writeThumbBl((u16*)(code + LOADED + 10), FAST_ADDR(LOADED + 10), FAST_ADDR(0x2000));
	static const u8 event[] = {0x1B, 0x48, 0x70, 0xB5, 0x00, 0x25, 0x1B, 0x4C, 0x01, 0x7C, 0x00, 0x29, 0x04, 0xD0, 0x05, 0x74, 0xE0, 0x79, 0x02, 0x21, 0x08, 0x43, 0xE0, 0x71};
	put(EVENT, event, 24); put32(EVENT + 0x70, VARS + 0x40); put32(EVENT + 0x74, VARS + 0x80);
	static const u8 notice[] = {0x0B, 0x49, 0x08, 0x46, 0xD8, 0x30}; put(NOTICE, notice, 6); put32(NOTICE + 0x2E, VARS + 0x100);
	memcpy(before, image, sizeof(before));
}
static u32 add(u32 maxSize) { const u32 res = addAgbWifi((Cxi*)image, code, CODE_SIZE, maxSize, true); assert(opened == 0); return res; }
// AgbBg must be the same. What is behind it doesn't matter.
static void checkFails(u32 maxSize) { assert(add(maxSize) == 0 && memcmp(image, before, CODE_OFFS + CODE_SIZE) == 0); makeAgbBg(); }

int main(int argc, char **argv)
{
	FILE *const f = argc > 1 ? fopen(argv[1], "rb") : NULL;
	if(f == NULL) { puts("Build the binaries first."); return 77; }
	fileSize = fread(fileData, 1, sizeof(fileData), f); fclose(f);
	Gen3LinkHeader *const link = (Gen3LinkHeader*)fileData;
	const u32 start = link->luma.offset, size0 = link->luma.size;
	const u8 *const program = fileData + start;
	GbwHeader *const file = (GbwHeader*)program;
	baseAddr = file->loadAddr - 0x30000;

	makeAgbBg();
	noFile = true;    checkFails(MAX_SIZE); noFile = false;
	readFails = true; checkFails(MAX_SIZE); readFails = false;
	file->magic++;    checkFails(MAX_SIZE); file->magic--;
	link->magic++;    checkFails(MAX_SIZE); link->magic--;
	fileSize -= 32;   checkFails(MAX_SIZE); fileSize += 32; // Not copied completely.
	link->luma.size -= 32;   checkFails(MAX_SIZE); link->luma.size = size0;
	link->luma.size = 8;     checkFails(MAX_SIZE); link->luma.size = size0;
	link->luma.offset += 4;  checkFails(MAX_SIZE); link->luma.offset = start;
	link->luma.offset = fileSize - 32;  checkFails(MAX_SIZE); link->luma.offset = start;
	link->luma.offset = 0xFFFFFFE0u;    checkFails(MAX_SIZE); link->luma.offset = start;
	const u32 oldEnd = file->endAddr; file->endAddr = file->dataAddr + 0x8000; checkFails(MAX_SIZE); file->endAddr = oldEnd;
	const u32 whole = fileSize; fileSize = 10; checkFails(MAX_SIZE); fileSize = whole;
	checkFails(CODE_OFFS + 0x30000 + size0 + 0x8000); // No space.
	checkFails(CODE_OFFS + CODE_SIZE);
	static const u32 places[] = {INIT, INPUT, PRESENT, LOADED, EVENT, NOTICE};
	for(u32 i = 0; i < 6; i++) { code[places[i]] ^= 1; before[CODE_OFFS + places[i]] ^= 1; checkFails(MAX_SIZE); } // Unknown code.

	for(u32 i = 0; i < 3; i++)
	{
		firmwareSize = (const u32[]){0x8000, 0x7FFD, 0}[i];
		address = (const char*[]){NULL, "192.168.1.50\r\n", "garbage"}[i];
		makeAgbBg();
		const u32 size = add(MAX_SIZE), codeSize = size - CODE_OFFS;
		assert(size != 0 && codeSize % 0x200 == 0 && size <= MAX_SIZE);
		for(u32 j = size; j < MAX_SIZE; j++) assert(image[j] == 0xEE);
		for(u32 j = CODE_SIZE; j < 0x30000; j++) assert(code[j] == 0); // .bss
		const GbwHeader *const h = (GbwHeader*)(code + 0x30000);
		assert(memcmp(code + 0x30000 + sizeof(*h), program + sizeof(*h), size0 - sizeof(*h)) == 0);
		const GbwData *const d = (GbwData*)(code + 0x30000 + size0);
		assert(d->random[0] != d->random[1] && d->networks[0].ssidSize == 4 && d->firmwareSize == firmwareSize);
		assert(memcmp(d->wantedIp, (i == 1 ? "\xC0\xA8\x01\x32" : "\0\0\0\0"), 4) == 0);
		for(u32 j = 0; j < firmwareSize; j++) assert(d->firmware[j] == 0x5A);
		for(const u8 *p = d->firmware + firmwareSize; p < image + size; p++) assert(*p == 0);
		assert(h->endAddr % 4 == 0 && h->endAddr <= oldEnd && h->endAddr - h->dataAddr >= sizeof(GbwData) + firmwareSize && h->endAddr - h->runAddr <= codeSize - 0x30000);
		assert(h->initOriginal == (baseAddr + INIT + 2 + 4 + 0x242 | 1));
		assert(h->presentOriginal == (FAST_ADDR(0x8000) | 1) && h->loadedOriginal == (FAST_ADDR(0x2000) | 1));
		assert(h->padState == VARS && h->state == VARS + 0x86 && h->events == VARS + 0x2C && h->noticeState == VARS + 0x1DC && h->remoteInput == 1);
		assert(blTarget(INPUT, FAST_ADDR(INPUT)) == (h->inputHook & ~1u));
		assert(blTarget(PRESENT + 12, FAST_ADDR(PRESENT + 12)) == (h->presentHook & ~1u));
		assert(blTarget(LOADED + 10, FAST_ADDR(LOADED + 10)) == (h->loadedHook & ~1u));
		assert(blTarget(INIT + 2, baseAddr + INIT + 2) == (h->initHook & ~1u) - h->runAddr + h->loadAddr);
		const SystemControlInfo *const info = &((Cxi*)image)->exHeader.systemControlInfo;
		assert(info->bssSize == 0 && info->dataCodeSet.size == 0x4000 + codeSize - CODE_SIZE);
		// Only the 4 hooks (4 bytes each) differ.
		u32 changed = 0; for(u32 j = 0; j < CODE_SIZE; j += 2) changed += memcmp(code + j, before + CODE_OFFS + j, 2) != 0;
		assert(changed <= 8);
	}
	puts("AgbBg patch OK");
	return 0;
}
