// SPDX-License-Identifier: GPL-3.0-or-later
// Stands in for a game to test the added code without one: Has the functions at the addresses of Emerald and calls them
// like it does. emulator_test.c reads the results from the memory.

#include <stdint.h>

typedef uint32_t (*LinkMain1)(uint8_t *advance, uint16_t *sendCmd, uint16_t *recvCmds);
#define LINK_MAIN1  ((LinkMain1)(0x0800B638 | 1))
#define LINK_VSYNC  ((void (*)(void))(0x0800B9B8 | 1))
#define GET_ID      ((uint32_t (*)(void))(0x0800A468 | 1))
#define LINK        ((volatile uint8_t*)0x03003170)
#define COMMANDS    (600u)

typedef struct
{
	volatile uint32_t done, status, num, id, buttons;
	uint16_t log[2000][16];
} Result;
#define RESULT ((Result*)0x02000000)

int main(void)
{
	for(uint32_t i = 0; i < 0xFC0; i++) LINK[i] = 0;
	for(uint32_t i = 0; i < sizeof(Result) / 4; i++) ((volatile uint32_t*)RESULT)[i] = 0;

	uint8_t advance = 0;
	uint16_t send[8] = {0}, receive[4][8];
	uint32_t sent = 0, ready = 0;
	for(uint32_t frame = 0; ; frame++)
	{
		while(*(volatile uint16_t*)0x4000006 >= 160);
		while(*(volatile uint16_t*)0x4000006 < 160);
		LINK_VSYNC();
		RESULT->buttons = ~*(volatile uint16_t*)0x4000130 & 0x3FF;

		const uint32_t status = LINK_MAIN1(&advance, send, receive[0]);
		RESULT->status = status;
		RESULT->id = GET_ID();
		advance = 0;
		if(frame == 5) advance = 1;
		if((status & 0x40) == 0)
		{
			if((status & 0x20) && (status>>2 & 7) == 2 && ++ready == 60) advance = 1;
			continue;
		}
		if((status & 0x100) == 0 && RESULT->num < 2000)
		{
			for(uint32_t i = 0; i < 16; i++) RESULT->log[RESULT->num][i] = receive[i / 8][i % 8];
			RESULT->num++;
		}
		if(sent < COMMANDS && (frame & 7) != 0)
		{
			send[0] = 0x1000 | (status & 3);
			send[1] = sent++;
			for(uint32_t i = 2; i < 8; i++) send[i] = send[1] * 0x3D1 * i + (status & 3);
		}
		if(sent == COMMANDS) RESULT->done++;
	}
}

// Replaced by g3Patch().
__asm__(".section .slot1, \"ax\"\n.thumb\npush {lr}\nb .\n.space 32\n"
        ".section .slot2, \"ax\"\n.thumb\npush {lr}\nb .\n.space 32\n"
        ".section .slot3, \"ax\"\n.thumb\npush {lr}\nb .\n.space 32\n");
