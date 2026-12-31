// SPDX-License-Identifier: GPL-3.0-or-later
// Shows a colour: blue: no core, red: not connected, green: connected. A bar moves each frame.
#include "shared.h"
#define R16(a) (*(volatile uint16_t*)(a))
#define R32(a) (*(volatile uint32_t*)(a))
__attribute__((section(".start"), naked, target("arm"))) void _start(void) { __asm__("ldr sp, =0x022F0000\n b main9\n .pool"); }
void main9(void)
{
	R32(0x04000208) = 0; R16(0x04000304) = 0x8003; R32(0x04000000) = 0x00020000; *(volatile uint8_t*)0x04000240 = 0x80;
	volatile uint16_t *const fb = (volatile uint16_t*)0x06800000;
	for(uint32_t frame = 0;; frame++)
	{
		while(R16(0x04000006) == 192); while(R16(0x04000006) != 192);
		TP->frames9++;
		const uint16_t c = TP->mode == 0 ? 0x7C00 : TP->connected ? 0x03E0 : 0x001F;
		for(uint32_t y = 0; y < 16; y++) for(uint32_t x = 0; x < 256; x++) fb[(frame % 12 * 16 + y) * 256 + x] = x < (frame & 255) ? 0x7FFF : c;
	}
}
