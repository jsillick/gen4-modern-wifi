// SPDX-License-Identifier: GPL-3.0-or-later
// include/arm11/remote_input.h: the player's buttons together with the ones from another device.
#include <assert.h>
#include <stdio.h>
#include "arm11/remote_input.h"

// What the game sees. The hardware uses the real buttons where there is no override.
static u32 seen(const u32 *const maps, const u32 held, const u32 remote)
{
	const u32 pad = remoteInputMakePad(maps, held, remote), sel = pad>>16;
	return (~pad & sel) | (held & 0x3FFu & ~sel);
}

int main(void)
{
	static const u32 none[10] = {0};
	for(u32 held = 0; held < 0x400; held++)
	{
		assert(remoteInputMakePad(none, held, 0) == GWO_PAD(0, 0)); // Nothing changes without remote input.
		if((held & 0x30) == 0x30 || (held & 0xC0) == 0xC0) continue;
		assert(seen(none, 0, held) == held && seen(none, held, held) == held);
		for(u32 remote = 1; remote < 0x1000; remote++)
		{
			const u32 both = seen(none, held, remote);
			assert((both & 0x30) != 0x30 && (both & 0xC0) != 0xC0);
			assert((both & 0x30F) == ((held | remote) & 0x30F)); // All others are simply added.
		}
	}
	assert(seen(none, 1u<<5, 1u<<4) == 0 && seen(none, 1u<<5, 1u<<6) == 0x60);
	assert(seen(none, 0, 0xC00) == 0 && seen(none, 1u<<28, 1) == 1); // X, Y and the real stick do nothing without a map.

	// A is on Y, B on A or X, and the real stick also moves.
	const u32 maps[10] = {1u<<11, 1u<<0 | 1u<<10, 0, 0, 1u<<4 | 1u<<28, 1u<<5 | 1u<<29, 0, 0, 0, 0};
	assert(seen(maps, 1u<<11, 0) == 1 && seen(maps, 0, 1u<<11) == 1);
	assert(seen(maps, 0, 1u<<0) == 2 && seen(maps, 1u<<10, 1u<<3) == (2 | 1u<<3));
	assert(seen(maps, 1u<<28, 0) == 1u<<4 && seen(maps, 1u<<28, 1u<<6) == (1u<<4 | 1u<<6));
	assert(seen(maps, 1u<<28, 1u<<5) == 0);
	assert(remoteInputMakePad(maps, 1u<<3, 0)>>16 == 0x33); // Only the changed ones have an override then.
	puts("Remote input OK");
	return 0;
}
