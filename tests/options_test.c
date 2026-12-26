// SPDX-License-Identifier: GPL-3.0-or-later
// Reading and writing the options file (ds_wifi_options.h).
#include <assert.h>
#include <string.h>
#include "../include/ds_wifi_options.h"

#define M DSW_OPT_MODERN_WIFI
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

	assert(parse("[wifi]\nmodern_wifi = 1\nremote_input = 0\n") == M);
	assert(parse("modern_wifi=1\r\nremote_input=1\r\n") == (M | R));
	assert(parse("  modern_wifi\t=\t1  \n") == M);
	assert(parse("modern_wifi = 1") == M);                 // No line break at the end.
	assert(parse("modern_wifi = 1\nmodern_wifi = 0\n") == 0); // The last one counts.
	// The tunneling option of earlier versions is gone: ignored like any unknown key.
	assert(parse("[wifi]\nmodern_wifi = 1\ntunneling = 1\nremote_input = 1\n") == (M | R));

	// Not quite a value or a key.
	assert(parse("modern_wifi = 2\n") == 0);
	assert(parse("modern_wifi = 10\n") == 0);
	assert(parse("modern_wifi_x = 1\n") == 0);
	assert(parse("; modern_wifi = 1\n") == 0);
	assert(parse("modern_wifi 1\n") == 0);

	// An option without its requirement is off.
	assert(parse("remote_input = 1\n") == 0);

	// The text stops at a zero byte.
	const char zero[] = "modern_wifi = 1\n\0remote_input = 1\n";
	assert(dswParseOptions(zero, sizeof(zero) - 1) == M);

	// Turning options on and off takes what they need or what needs them along.
	assert(dswSetOption(0, R, 1) == (M | R));
	assert(dswSetOption(0, M, 1) == M);
	assert(dswSetOption(M | R, M, 0) == 0);
	assert(dswSetOption(M | R, R, 0) == M);

	// Written and read again.
	char text[DSW_OPTIONS_TEXT_SIZE];
	for(uint32_t o = 0; o < 4; o++)
	{
		const uint32_t n = dswFormatOptions(text, o);
		assert(n < sizeof(text) && strlen(text) == n);
		assert(parse(text) == dswFixOptions(o));
	}
	dswFormatOptions(text, M | R);
	assert(strcmp(text, "[wifi]\nmodern_wifi = 1\nremote_input = 1\n") == 0);
	return 0;
}
