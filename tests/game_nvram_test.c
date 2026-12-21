// SPDX-License-Identifier: GPL-3.0-or-later
// Native test of game_nvram.c: The virtual WFC connections with a simulated flash. With a folder of ARM7 binaries of
// games (ndstool -x game.nds -7 name.arm7) as argument it also finds the functions in them. They are never part of
// the repository.
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "platform.h"

#define GN_TEST
typedef uintptr_t GnWord;
static u32 regIme = 1;
#define REG_IME            regIme
#define GN_ADDR(ptr)       ((GnWord)(ptr))
#define GN_PTR(addr)       ((void*)(GnWord)(addr))

#include "../source/arm7/game_nvram.c"

#define CHECK(x) do { if(!(x)) { printf("check failed: %s (line %d)\n", #x, __LINE__); exit(1); } } while(0)

// ---- The flash ----
#define USER   (0x1FE00u)
#define DS     (USER - 0x400u)
#define TWL    (USER - 0xA00u)
static u8 flash[0x20000];
static u32 flashWrites;
static u32 flashReads;
static void flashRead(u32 addr, u32 size, u8 *buf) { memcpy(buf, flash + addr, size); flashReads++; }
static void flashWrite(u32 addr, u32 size, u8 *buf) { memcpy(flash + addr, buf, size); flashWrites++; }

static void dsSlot(u32 i, const char *ssid, u8 wepMode, const char *uid)
{
	u8 *p = flash + DS + i * 0x100;
	memset(p, 0, 0x100);
	memcpy(p + AP_SSID, ssid, strlen(ssid));
	if(wepMode) memset(p + AP_WEP_KEYS, 0x11, 16);
	p[AP_WEP_MODE] = wepMode;
	p[AP_CONFIGURED] = 1;
	p[0xC0] = 192; // Static IP, never shown: System Settings wins.
	memcpy(p + AP_UID_START, uid, AP_UID_END - AP_UID_START);
	setCrc(p);
}

static void emptyDsSlot(u32 i, const char *uid)
{
	u8 *p = flash + DS + i * 0x100;
	memset(p, 0, 0x100);
	p[AP_STATUS] = 0xFF;
	memcpy(p + AP_UID_START, uid, AP_UID_END - AP_UID_START);
	setCrc(p);
}

// type: 0 open, 7 WPA2-AES.
static void twlSlot(u32 i, const char *ssid, u8 type)
{
	u8 *p = flash + TWL + i * 0x200;
	memset(p, 0, 0x200);
	memset(p, 0x55, 0x40); // Proxy settings.
	memcpy(p + AP_SSID, ssid, strlen(ssid));
	p[AP_SSID_LENGTH] = strlen(ssid);
	p[AP_STATUS] = type ? 0x10 : 0;
	p[AP_CONFIGURED] = 1;
	if(type) memset(p + AP_WEP_KEYS, 0x22, 0x40); // Not WEP keys in this case.
	memset(p + 0x100, 0x77, 32);                   // PMK
	p[AP_TWL_WPA_TYPE] = type;
	setCrc(p);
	setCrc(p + 0x100);
}

static void makeFlash(void)
{
	memset(flash, 0xFF, sizeof(flash));
	flash[0x20] = (USER / 8) & 0xFF;
	flash[0x21] = (USER / 8) >> 8;
	for(u32 i = 0; i < 3; i++) emptyDsSlot(i, "ABCDEFGHIJKLMN");
	memset(flash + TWL, 0xFF, 0x600);
	g_view.loaded = false;
}

static u8 view[0x300];

// ---- The functions in real games ----
static int checkGames(const char *dir)
{
	DIR *d = opendir(dir);
	CHECK(d != NULL);
	int games = 0;
	struct dirent *e;
	while((e = readdir(d)) != NULL)
	{
		const size_t len = strlen(e->d_name);
		if(len < 6 || strcmp(e->d_name + len - 5, ".arm7") != 0) continue;
		char path[1024];
		snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
		FILE *f = fopen(path, "rb");
		CHECK(f != NULL);
		static u32 code[0x20000];
		const u32 words = fread(code, 1, sizeof(code), f) / 4;
		fclose(f);

		s32 at[F_COUNT];
		for(u32 i = 0; i < F_COUNT; i++)
		{
			at[i] = gameNvramFind(code, words, g_cmds[i]);
			CHECK(at[i] >= 0);
			u32 t[6] = {0};
			CHECK(gameNvramMakeTrampoline(t, &code[at[i]]));
			CHECK(t[3] == LDR_PC && t[4] == (u32)GN_ADDR(&code[at[i] + 3]));
			for(u32 j = 0; j < 3; j++)
			{
				if(!isPcRelativeLdr(code[at[i] + j])) { CHECK(t[j] == code[at[i] + j]); continue; }
				// Moved: loads the same value from t[5].
				const u32 *lit = &code[at[i] + j] + 2 + (code[at[i] + j] & 0xFFF) / 4;
				CHECK(t[5] == *lit && (t[j] & 0xFFFFF000u) == (0xE59F0000u | (code[at[i] + j] & 0xF000u)));
				CHECK((t[j] & 0xFFF) == 20 - (j * 4 + 8));
			}
		}
		// Close together, which scan() expects.
		for(u32 i = 1; i < F_COUNT; i++) CHECK(abs(at[i] - at[F_READ]) * 4 < 0x800);
		printf("%s: read %X, fast read %X, page write %X, page program %X\n", e->d_name,
		       at[0] * 4, at[1] * 4, at[2] * 4, at[3] * 4);
		games++;
	}
	closedir(d);
	return games;
}

int main(int argc, char **argv)
{
	g_testFuncs[F_READ] = g_testFuncs[F_FAST_READ] = flashRead;
	g_testFuncs[F_WRITE] = g_testFuncs[F_PROGRAM] = flashWrite;
	g_entry[F_WRITE] = (u32*)flash; // Found.

	// Finding the functions in made up code: the read function of Diamond's ARM7.
	static const u32 read[] = {0xE92D4010, 0xE24DD008, 0xE3510001, 0x3A00003E, 0, 0, 0, 0, 0xE59F30E0, 0xE1D300B0,
	                           0xE2100080, 0x1AFFFFFC, 0xE3A00C89, 0xE1C300B0, 0xE3A00003, 0xE59FC0C8};
	CHECK(gameNvramFind(read, 16, CMD_READ) == 0 && gameNvramFind(read, 16, CMD_PAGE_WRITE) == -1);
	CHECK(gameNvramFind(read + 1, 15, CMD_READ) == -1); // No start found.
	u32 t[6];
	CHECK(gameNvramMakeTrampoline(t, read) && t[0] == read[0] && t[1] == read[1] && t[2] == read[2]);
	static const u32 branch[] = {0xE92D4010, 0xEB000010, 0xE3510001};
	CHECK(!gameNvramMakeTrampoline(t, branch));
	static const u32 pcUse[] = {0xE92D4010, 0xE08F0000, 0xE3510001}; // add r0, pc, r0
	CHECK(!gameNvramMakeTrampoline(t, pcUse));
	static const u32 noPush[] = {0xE24DD008, 0xE3510001, 0xE3510001};
	CHECK(!gameNvramMakeTrampoline(t, noPush));

	// No network in System Settings: Nothing changes.
	makeFlash();
	dsSlot(1, "OldDS", 1, "UID-OF-SLOT-2!");
	memcpy(view, flash + DS, 0x300);
	static u8 buf[0x300];
	gameNvramLoad(flashRead); // By gameNvramCheck() before the functions are changed.
	hookRead(DS, 0x300, buf); CHECK(memcmp(buf, view, 0x300) == 0 && !g_view.virtualize);
	hookWrite(DS + 0x100, 0x100, view + 0x100); CHECK(flashWrites == 1);

	// Connections 1 and 3 of System Settings: the same places in the game. Its own DS slot isn't shown.
	makeFlash(); flashWrites = 0;
	memcpy(flash + DS + AP_UID_START, "UID-OF-SLOT-1!", 14); setCrc(flash + DS);
	dsSlot(1, "OldDS", 1, "UID-OF-SLOT-2!");
	twlSlot(0, "Home", 7);
	twlSlot(2, "Cafe", 0);
	memcpy(view, flash + DS, 0x300);
	gameNvramLoad(flashRead);
	const u32 loadReads = flashReads;
	hookRead(DS, 0x300, buf);
	CHECK(g_view.virtualize);
	CHECK(flashReads == loadReads + 1); // Only the game's own read.
	const u8 *p = buf;
	CHECK(crcOk(p) && memcmp(p + AP_SSID, "Home\0", 5) == 0 && p[AP_STATUS] == 0 && p[AP_WEP_MODE] == 0);
	CHECK(p[AP_CONFIGURED] == 1 && allBytes(p, 0x40, 0) && allBytes(p + AP_WEP_KEYS, 0x40, 0));
	CHECK(memcmp(p + AP_UID_START, "UID-OF-SLOT-1!", 14) == 0);
	p = buf + 0x100;
	CHECK(crcOk(p) && p[AP_STATUS] == 0xFF && memcmp(p + AP_UID_START, "UID-OF-SLOT-2!", 14) == 0); // Empty, real ID.
	p = buf + 0x200;
	CHECK(crcOk(p) && memcmp(p + AP_SSID, "Cafe\0", 5) == 0 && p[AP_CONFIGURED] == 4);
	CHECK(memcmp(p + AP_UID_START, "ABCDEFGHIJKLMN", 14) == 0);
	CHECK(memcmp(flash + DS, view, 0x300) == 0 && flashWrites == 0);
	for(u32 i = 0; i < sizeof(g_buf); i++) CHECK(g_buf[i] == 0); // No key left behind.

	// Parts of it, also with fast read, and other addresses unchanged.
	static u8 part[0x20];
	hookFastRead(DS + 0x130, 0x20, part); CHECK(memcmp(part, buf + 0x130, 0x20) == 0);
	hookRead(DS - 0x10, 0x20, part); CHECK(memcmp(part, flash + DS - 0x10, 0x10) == 0 && memcmp(part + 0x10, buf, 0x10) == 0);
	hookRead(0, 0x20, part); CHECK(memcmp(part, flash, 0x20) == 0);

	// The game changes the name of connection 2 in its settings: Only the view changes, and shows it.
	static u8 page[0x100];
	memcpy(page, buf + 0x100, 0x100); memcpy(page + AP_SSID, "Edit", 4); setCrc(page);
	hookWrite(DS + 0x100, 0x100, page);
	CHECK(flashWrites == 0 && memcmp(flash + DS, view, 0x300) == 0);
	hookRead(DS + 0x100, 0x100, buf + 0x100); CHECK(memcmp(buf + 0x100, page, 0x100) == 0);

	// A new WFC user ID in connection 1, with page program: Only that goes to the real slot (with page write).
	memcpy(page, buf, 0x100); memcpy(page + AP_UID_START, "NEW-USER-ID-01", 14); setCrc(page);
	hookProgram(DS, 0x100, page);
	CHECK(flashWrites == 1 && memcmp(flash + DS + AP_UID_START, "NEW-USER-ID-01", 14) == 0 && crcOk(flash + DS));
	CHECK(memcmp(flash + DS, view, AP_UID_START) == 0); // The real settings stay.
	CHECK(memcmp(flash + DS + 0x100, view + 0x100, 0x200) == 0);
	hookRead(DS, 0x100, buf); CHECK(memcmp(buf, page, 0x100) == 0);

	// The game sets DNS servers for connection 1 (Wiimmfi and the like): Only the view shows them, the flash keeps
	// System Settings. After a restart System Settings' ones are back.
	memcpy(page, buf, 0x100);
	static const u8 dns[8] = {164, 132, 44, 106, 8, 8, 8, 8};
	memcpy(page + 0xC8, dns, 8); setCrc(page);
	hookWrite(DS, 0x100, page);
	CHECK(flashWrites == 1 && memcmp(flash + DS + 0xC8, dns, 8) != 0);
	hookRead(DS, 0x100, buf); CHECK(memcmp(buf + 0xC8, dns, 8) == 0);
	gameNvramLoad(flashRead);
	hookRead(DS, 0x300, buf);
	CHECK(allBytes(buf + 0xC8, 8, 0) && memcmp(buf + AP_UID_START, "NEW-USER-ID-01", 14) == 0 && crcOk(buf));

	// IP address, gateway, subnet, DNS servers and MTU come from System Settings, also over the ones of the real DS slot.
	// A WEP network of System Settings is open for the game too.
	makeFlash(); flashWrites = 0;
	dsSlot(0, "OldDS", 1, "UID-OF-SLOT-1!");
	twlSlot(0, "Home", 7); twlSlot(1, "Wep", 0);
	static const u8 ipSettings[0x11] = {192, 168, 1, 50, 192, 168, 1, 1, 1, 1, 1, 1, 9, 9, 9, 9, 24};
	u8 *const tp = flash + TWL;
	memcpy(tp + 0xC0, ipSettings, sizeof(ipSettings)); tp[AP_MTU] = 0xDC; tp[AP_MTU + 1] = 0x05; setCrc(tp);
	u8 *const wp = flash + TWL + 0x200;
	memset(wp + AP_WEP_KEYS, 0x33, 13); wp[AP_WEP_MODE] = 1; setCrc(wp);
	gameNvramLoad(flashRead);
	hookRead(DS, 0x300, buf);
	CHECK(memcmp(buf + 0xC0, ipSettings, sizeof(ipSettings)) == 0 && buf[AP_MTU] == 0xDC && buf[AP_MTU + 1] == 0x05);
	CHECK(crcOk(buf) && memcmp(buf + AP_UID_START, "UID-OF-SLOT-1!", 14) == 0);
	CHECK(memcmp(buf + 0x100 + AP_SSID, "Wep", 4) == 0 && buf[0x100 + AP_WEP_MODE] == 0 && allBytes(buf + 0x100 + AP_WEP_KEYS, 0x40, 0));
	// A game that writes other IP settings doesn't change the flash.
	memcpy(page, buf, 0x100); memset(page + 0xC0, 0, 0x11); setCrc(page);
	hookWrite(DS, 0x100, page); CHECK(flashWrites == 0 && memcmp(flash + DS + 0xC0, "\xC0", 1) == 0);
	flashWrites = 3;

	// Writes elsewhere go through.
	static u8 other[0x10] = {1, 2, 3};
	hookWrite(0x1000, 0x10, other); CHECK(flashWrites == 4 && memcmp(flash + 0x1000, other, 0x10) == 0);

	// Three networks, the second broken: it stays empty in the game, the others keep their places.
	makeFlash();
	dsSlot(0, "OldDS", 0, "UID-OF-SLOT-1!");
	twlSlot(0, "A", 7); twlSlot(1, "B", 5); twlSlot(2, "C", 4);
	flash[TWL + 0x200 + 0x150] ^= 1; // Bad CRC of the second part.
	gameNvramLoad(flashRead);
	hookRead(DS, 0x300, buf);
	CHECK(memcmp(buf + AP_SSID, "A", 2) == 0 && buf[0x100 + AP_STATUS] == 0xFF);
	CHECK(memcmp(buf + 0x200 + AP_SSID, "C", 2) == 0);

	// Jake's case: the game's own slots 2 and 3 hold the same network as System Settings 2. Only System Settings shows.
	makeFlash();
	dsSlot(1, "Cafe", 0, "UID-OF-SLOT-2!");
	dsSlot(2, "Cafe", 0, "UID-OF-SLOT-3!");
	twlSlot(0, "Home", 7); twlSlot(1, "Cafe", 7);
	gameNvramLoad(flashRead);
	hookRead(DS, 0x300, buf);
	CHECK(memcmp(buf + AP_SSID, "Home", 5) == 0 && memcmp(buf + 0x100 + AP_SSID, "Cafe", 5) == 0);
	CHECK(buf[0x200 + AP_STATUS] == 0xFF && memcmp(buf + 0x200 + AP_UID_START, "UID-OF-SLOT-3!", 14) == 0);

	// A flash that doesn't look like the one of a DSi or 3DS.
	makeFlash(); flash[0x20] = 0; flash[0x21] = 0; twlSlot(0, "A", 7);
	gameNvramLoad(flashRead);
	hookRead(DS, 0x100, buf); CHECK(!g_view.virtualize);

	int games = 0;
	if(argc > 1) games = checkGames(argv[1]);
	printf("game_nvram OK (%d games)\n", games);
	return 0;
}
