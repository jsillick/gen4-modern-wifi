// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Jake Sillick
// The address that a console should ask the router for, in a small text file on the SD card that only contains it, for
// example "192.168.1.50". The 3DS system remembers an address and always asks for it. We can't read that one, so without this
// the console may have another address in games than in the system. nds-bootstrap reads the same file. Loaders copy this file.
#pragma once

#include <stdint.h>

#define DSW_ADDRESS_FILE      "/_nds/wifi_address.txt" // After the SD card's device, for example "sdmc:".
#define DSW_ADDRESS_MAX_SIZE  (32u)                    // Longer files are read up to here.

// Sets ip to the address in the text. 0.0.0.0 if it's not one for a console: the router chooses then.
static inline void dswParseAddress(const char *text, uint32_t size, uint8_t ip[4])
{
	uint32_t pos = 0, num[4] = {0, 0, 0, 0};
	int ok = 1;
	while(pos < size && (text[pos] == ' ' || text[pos] == '\t')) pos++;
	for(uint32_t i = 0; i < 4 && ok; i++)
	{
		if(i != 0) ok = pos < size && text[pos++] == '.';
		uint32_t digits = 0;
		for(; pos < size && text[pos] >= '0' && text[pos] <= '9' && digits < 4; pos++, digits++)
			num[i] = num[i] * 10 + (uint32_t)(text[pos] - '0');
		ok = ok && digits >= 1 && digits <= 3 && num[i] <= 255;
	}
	if(pos < size && text[pos] != '\0' && text[pos] != '\r' && text[pos] != '\n' && text[pos] != ' ' && text[pos] != '\t') ok = 0;
	if(num[0] == 0 || num[0] == 127 || num[0] >= 224) ok = 0;
	for(uint32_t i = 0; i < 4; i++) ip[i] = (uint8_t)(ok ? num[i] : 0);
}
