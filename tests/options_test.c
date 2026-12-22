// SPDX-License-Identifier: GPL-3.0-or-later
// Reading and writing the options file (ds_wifi_options.h).
#include <assert.h>
#include <string.h>
#include "../include/ds_wifi_options.h"

#define M DSW_OPT_MODERN_WIFI
#define T DSW_OPT_TUNNELING
#define R DSW_OPT_REMOTE_INPUT

static uint32_t parse(const char *text)
{
	return dswParseOptions(text, (uint32_t)strlen(text));
}

int main(void)
{
	// Missing, empty or unknown means off.
	assert(dswParseOptions(NULL, 0) == 0);
	assert(parse("") == 0);
	assert(parse("garbage\n\x01\x02") == 0);

	assert(parse("[wifi]\nmodern_wifi = 1\ntunneling = 0\nremote_input = 0\n") == M);
	assert(parse("modern_wifi=1\r\ntunneling=1\r\nremote_input=1\r\n") == (M | T | R));
	assert(parse("  modern_wifi\t=\t1  \n") == M);
	assert(parse("modern_wifi = 1") == M);                 // No line break at the end.
	assert(parse("modern_wifi = 1\nmodern_wifi = 0\n") == 0); // The last one counts.

	// Not quite a value or a key.
	assert(parse("modern_wifi = 2\n") == 0);
	assert(parse("modern_wifi = 10\n") == 0);
	assert(parse("modern_wifi_x = 1\n") == 0);
	assert(parse("; modern_wifi = 1\n") == 0);
	assert(parse("modern_wifi 1\n") == 0);

	// An option without its requirement is off.
	assert(parse("tunneling = 1\nremote_input = 1\n") == 0);
	assert(parse("modern_wifi = 1\nremote_input = 1\n") == M);

	// The text stops at a zero byte.
	const char zero[] = "modern_wifi = 1\n\0tunneling = 1\n";
	assert(dswParseOptions(zero, sizeof(zero) - 1) == M);

	// Turning options on and off takes what they need or what needs them along.
	assert(dswSetOption(0, R, 1) == (M | T | R));
	assert(dswSetOption(0, T, 1) == (M | T));
	assert(dswSetOption(M | T | R, M, 0) == 0);
	assert(dswSetOption(M | T | R, T, 0) == M);
	assert(dswSetOption(M | T | R, R, 0) == (M | T));

	// Written and read again.
	char text[DSW_OPTIONS_TEXT_SIZE];
	for(uint32_t o = 0; o < 8; o++)
	{
		const uint32_t n = dswFormatOptions(text, o);
		assert(n < sizeof(text) && strlen(text) == n);
		assert(parse(text) == dswFixOptions(o));
	}
	dswFormatOptions(text, M | T);
	assert(strcmp(text, "[wifi]\nmodern_wifi = 1\ntunneling = 1\nremote_input = 0\n") == 0);
	return 0;
}
