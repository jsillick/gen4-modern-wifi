// SPDX-License-Identifier: GPL-3.0-or-later
// source/arm11/wifi_networks.c with made-up settings.
#include <assert.h>
#include <stdio.h>
#include "arm11/wifi_networks.c"

#define SETTINGS  (0x3FE00u)
static u8 g_flash[0x40000];
void NSPI_init(void) {}
void spiflash_read(u32 offset, u32 size, u32 *buf)
{
	assert(size % 4 == 0 && offset <= sizeof(g_flash) - size);
	memcpy(buf, g_flash + offset, size);
}

static u8* slotOf(const u32 i) { return g_flash + SETTINGS - 0x400 - (3 - i) * 0x200; }
static void setCrc(u8 *const slot)
{
	for(u32 i = 0; i < 0x200; i += 0x100)
	{
		const u16 crc = crc16(slot + i, 0xFE);
		slot[i + 0xFE] = (u8)crc;
		slot[i + 0xFF] = crc>>8;
	}
}
static void setSlot(const u32 i, const char *const name, const u8 security)
{
	u8 *const slot = slotOf(i);
	memset(slot, 0, 0x200);
	strcpy((char*)slot + 0x40, name);
	slot[0xE8] = strlen(name);
	slot[0x181] = security;
	memset(slot + 0x100, 0x10 + i, 32);
	setCrc(slot);
}

int main(void)
{
	assert(crc16((const u8*)"123456789", 9) == 0xBB3D); // CRC-16/ARC.
	DswNetwork n[DSW_MAX_NETWORKS];
	assert(readWifiNetworks(n) == 0); // Empty flash.
	memset(g_flash, 0xFF, sizeof(g_flash));
	g_flash[0x20] = (u8)(SETTINGS / 8);
	g_flash[0x21] = SETTINGS / 8>>8;
	assert(readWifiNetworks(n) == 0);

	setSlot(0, "Home", 6);
	setSlot(1, "Open", 0);
	setSlot(2, "Guest", 7);
	assert(readWifiNetworks(n) == 2 && n[0].ssidSize == 4 && memcmp(n[0].ssid, "Home", 5) == 0 && n[0].pmk[31] == 0x10);
	assert(n[1].ssidSize == 5 && memcmp(n[1].ssid, "Guest", 6) == 0 && n[1].pmk[0] == 0x12 && n[2].ssidSize == 0);
	slotOf(0)[0x41] ^= 1;               assert(readWifiNetworks(n) == 1);
	slotOf(2)[0x100] ^= 1;              assert(readWifiNetworks(n) == 0);
	setSlot(0, "Home", 4); slotOf(0)[0xE8] = 33; setCrc(slotOf(0)); assert(readWifiNetworks(n) == 0);
	setSlot(0, "Home", 4); slotOf(0)[0xE7] = 0xFF; setCrc(slotOf(0)); assert(readWifiNetworks(n) == 0);
	puts("Networks OK");
	return 0;
}
