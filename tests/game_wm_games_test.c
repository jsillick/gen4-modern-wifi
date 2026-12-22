// SPDX-License-Identifier: GPL-3.0-or-later
// Native test of the lookups of game_wm.c with the real ARM7 code of games: the request table, the functions for
// answering the ARM9 and the buffer for reports. Argument: a folder with the ARM7 binaries of games (ndstool -7), which
// are never part of the repository. Each binary's parts are placed where NitroSDK's autoload puts them.
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pc.h"
#include "types.h"
#include "platform.h"
#include "wifi/game_net.h"
#include "wifi/wifi.h"

#define GN_TEST
typedef uintptr_t GnWord;
static u8 vramStat = 1;
static u32 regIme = 1, fifoSend;
static u16 fifoCnt;
#define REG_VRAMSTAT       vramStat
#define REG_IME            regIme
#define REG_IPC_FIFO_CNT   fifoCnt
#define REG_IPC_FIFO_SEND  fifoSend
#define GN_ADDR(ptr)       ((GnWord)(ptr) - IO_MAP) // See pc.h
#define GN_PTR(addr)       ((void*)(IO_MAP + (u32)(addr)))
#define GN_CALL_ORIG(id, msg)  ((void)(id), (void)(msg))

DswShared g_shared;
bool wifiGetAp(Ar6kAp *const out) { (void)out; return false; }
const u8* wifiGetMac(void) { static const u8 mac[6]; return mac; }
bool AR6K_htcCanSend(void) { return true; }
u32 AR6K_wmiSend(const u8 dst[6], const u16 type, const void *const data, const u32 size)
{
	(void)dst; (void)type; (void)data; (void)size; return 0;
}

#include "../source/arm7/game_wm.c"

// The search for the halt of main.c.
#define IDLE_PTR(addr)   GN_PTR(addr)
#define IDLE_ADDR(func)  ((u32)(uintptr_t)(func))
static void coIdle(void) {}
static u32 g_veneers[4], g_numVeneers, g_halt, g_idlePos;
#include "idle.inc"

#define CHECK(x) do { if(!(x)) { printf("check failed: %s (line %d)\n", #x, __LINE__); exit(1); } } while(0)

#define ARM7_BASE  (0x02380000u)

// The game's memory: main RAM (also for the ARM7 binary itself), ARM7 WRAM and VRAM.
static void mapMemory(void)
{
	mapIo(0x02000000, 0x800000);
	mapIo(0x037F8000, 0x18000);
	mapIo(0x06000000, 0x40000);
}

static void clearMemory(void)
{
	memset(GN_PTR(0x02000000), 0, 0x800000);
	memset(GN_PTR(0x037F8000), 0, 0x18000);
	memset(GN_PTR(0x06000000), 0, 0x40000);
}

// The autoload list of NitroSDK: (address, size, bss size) for each part, behind the static part. Found by its
// module parameters: list start, list end, start of the parts in the binary.
static bool placeParts(const u8 *const bin, const u32 size)
{
	memcpy(GN_PTR(ARM7_BASE), bin, size);
	for(u32 off = 0; off + 12 <= size; off += 4)
	{
		u32 w[3];
		memcpy(w, bin + off, 12);
		if(!(w[0] > ARM7_BASE && w[0] < w[1] && w[1] <= ARM7_BASE + size && w[2] > ARM7_BASE && w[2] < w[0])) continue;
		if((w[1] - w[0]) % 12 != 0 || w[1] - w[0] > 48) continue;

		u32 src = w[2] - ARM7_BASE;
		for(u32 e = w[0] - ARM7_BASE; e < w[1] - ARM7_BASE; e += 12)
		{
			u32 part[3];
			memcpy(part, bin + e, 12);
			if(src + part[1] > size) return false;
			const bool known = (part[0] >= 0x02000000 && part[0] + part[1] <= 0x02800000)
			                || (part[0] >= 0x037F8000 && part[0] + part[1] <= 0x03810000)
			                || (part[0] >= 0x06000000 && part[0] + part[1] <= 0x06040000);
			if(!known) return false;
			memcpy(GN_PTR(part[0]), bin + src, part[1]);
			src += part[1];
		}
		return true;
	}
	return false;
}

static void resetState(void)
{
	g_haveOrig = false;
	g_getBuffer = NULL;
	g_returnResult = NULL;
	g_busy = NULL;
	g_bufferPtr = NULL;
	g_mutex = NULL;
}

// Returns false if the game has no table in VRAM (not one of the games with this wireless library).
static bool checkGame(const char *const name, const u8 *const bin, const u32 size)
{
	clearMemory();
	resetState();
	if(!placeParts(bin, size))
	{
		printf("%s: no autoload list of this form\n", name);
		return false;
	}

	// GnWord has 64 bits here, the game's table 32. So the table is checked as a copy.
	static GnWord copy[WM_API_COUNT];
	u32 table = 0;
	for(u32 a = EXT_START; a + WM_API_COUNT * 4 <= VRAM_SCAN_END && table == 0; a += 4)
	{
		for(u32 i = 0; i < WM_API_COUNT; i++) copy[i] = ((const u32*)GN_PTR(a))[i];
		if(isOriginalTable(copy)) table = a;
	}
	if(table == 0)
	{
		printf("%s: no table in VRAM\n", name);
		return false;
	}
	useTable(copy);
	CHECK(g_haveOrig && isOurTable(copy));

	vramStat = 0;
	findFunctions(); CHECK(g_getBuffer == NULL); // Not while the code isn't in VRAM.
	vramStat = 1;
	findFunctions(); CHECK(g_getBuffer != NULL && g_returnResult != NULL);
	CHECK(g_bufferPtr != NULL && g_mutex != NULL); // Also found the buffer for reports in interrupts.
	CHECK(((GnWord)GN_ADDR(g_getBuffer) & 3) == 0 && ((GnWord)GN_ADDR(g_returnResult) & 1) == 0);
	CHECK((GN_ADDR(g_busy) & 0xFF7FFFFF) == 0x027FFF96);

	// The halt in the ARM7 main loop.
	g_numVeneers = 0; g_halt = 0; g_idlePos = WRAM_START;
	for(u32 i = 0; i < 30; i++) checkIdle();
	CHECK(g_numVeneers >= 1 && *(const u32*)GN_PTR(g_veneers[0]) == IDLE_ADDR(coIdle));

	printf("%s: table %08X, Disable %08X, buffer %08X, answer %08X, halt %08X (%u veneers)\n", name, table,
	       (u32)g_orig[WM_APIID_DISABLE], (u32)GN_ADDR(g_getBuffer), (u32)GN_ADDR(g_returnResult), g_halt, g_numVeneers);
	return true;
}

int main(int argc, char **argv)
{
	if(argc < 2)
	{
		printf("game_wm_games: no folder given, skipped\n");
		return 0;
	}
	mapMemory();

	DIR *const dir = opendir(argv[1]);
	CHECK(dir != NULL);
	u32 games = 0, withTable = 0;
	static u8 bin[0x80000];
	struct dirent *entry;
	while((entry = readdir(dir)) != NULL)
	{
		const size_t len = strlen(entry->d_name);
		if(len < 6 || strcmp(entry->d_name + len - 5, ".arm7") != 0) continue;
		char path[1024];
		snprintf(path, sizeof(path), "%s/%s", argv[1], entry->d_name);
		FILE *const f = fopen(path, "rb");
		CHECK(f != NULL);
		const u32 size = (u32)fread(bin, 1, sizeof(bin), f);
		fclose(f);
		games++;
		// Diamond, Pearl, Platinum, HeartGold and SoulSilver must work (see isTestedGame()).
		const bool gen4 = strncmp(entry->d_name, "D_", 2) == 0 || strncmp(entry->d_name, "P_", 2) == 0
		               || strncmp(entry->d_name, "PL_", 3) == 0 || strncmp(entry->d_name, "HG_", 3) == 0
		               || strncmp(entry->d_name, "SS_", 3) == 0;
		const bool found = checkGame(entry->d_name, bin, size);
		CHECK(found || !gen4);
		withTable += found;
	}
	closedir(dir);
	CHECK(games > 0);
	printf("game_wm_games OK (%u games, %u with the table in VRAM)\n", games, withTable);
	return 0;
}
