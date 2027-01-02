// SPDX-License-Identifier: GPL-3.0-or-later
// Reading the file with the wanted address (wifi_address.h).
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "../include/wifi_address.h"

// Returns the address as a number. The text has its exact size in memory, so reading behind it is an error.
static uint32_t parse(const char *text)
{
	const size_t size = strlen(text);
	char *const copy = malloc(size + (size == 0));
	memcpy(copy, text, size);
	uint8_t ip[4] = {9, 9, 9, 9};
	dswParseAddress(copy, (uint32_t)size, ip);
	free(copy);
	return (uint32_t)ip[0]<<24 | (uint32_t)ip[1]<<16 | (uint32_t)ip[2]<<8 | ip[3];
}

int main(void)
{
	assert(parse("192.168.1.50") == 0xC0A80132);
	assert(parse("192.168.1.50\n") == 0xC0A80132 && parse("192.168.1.50\r\n") == 0xC0A80132);
	assert(parse(" 10.0.0.7 \n") == 0x0A000007 && parse("010.000.000.007") == 0x0A000007);
	static const char *const bad[] = {"", "\n", "garbage", "192.168.1", "192.168.1.", "192.168..50", "192.168.1.256", "192.168.1.1000",
		"1920.168.1.50", "192.168.1.50.1", "192.168.1.50x", "192,168,1,50", "-1.2.3.4", "0.0.0.0", "127.0.0.1", "224.0.0.1", "255.255.255.255",
		"192.168.1.99999999999"};
	for(size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) assert(parse(bad[i]) == 0);
	return 0;
}
