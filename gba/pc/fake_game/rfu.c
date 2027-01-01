// SPDX-License-Identifier: GPL-3.0-or-later
// Like main.c, but for the Wireless Adapter: Uses the functions that g3Patch() replaces like the library in Emerald. The
// parent sends data once per frame and the child answers in the interrupt.

#include <stdint.h>
#include <stdbool.h>

#define START_COMMAND ((uint32_t (*)(void))(0x082E3428 | 1))
#define CHECK_ID      ((uint32_t (*)(uint32_t))(0x082E6D6C | 1))
#define GET_ID        ((uint32_t (*)(void))(0x0800A468 | 1))
#define SET_ERROR     ((void (*)(uint32_t, uint32_t, uint32_t, uint32_t))(0x0800AF18 | 1))
#define ERROR_BUFFER  ((volatile uint32_t*)0x02022B00)
#define FRAMES        (600u)

typedef struct
{
	volatile int32_t state;
	uint8_t reqLength, reqNext, reqCommand, ackLength, ackNext, ackCommand, timer;
	int32_t timerState;
	volatile uint8_t timerActive;
	volatile uint16_t error;
	volatile uint8_t isMaster;
	uint8_t recoveryCount;
	void (*callbackM)(uint32_t command, uint32_t error);
	void (*callbackS)(uint32_t command);
	void (*callbackId)(void);
	uint32_t *txPacket, *rxPacket;
	volatile uint8_t sending;
} Status;

typedef struct
{
	volatile uint32_t role; // Written by emulator_test.c. 1: parent, 2: child.
	volatile uint32_t step, sent, received, errors, event, id, frames;
	volatile uint32_t wireless; // gWirelessCommType, for GetMultiplayerId(). See below.
	uint32_t tx[29], rx[29];
	Status status;
} Data;
#define DATA   ((Data*)0x02000000)
#define STATUS (*(Status*volatile*)0x03007868)

static uint32_t command(const uint32_t cmd, const uint32_t *const words, const uint32_t num)
{
	Status *const s = STATUS;
	if(!s->isMaster) DATA->errors |= 1;
	if(s->sending) DATA->errors |= 64; // The library stops with an error then.
	s->sending    = 1;
	s->reqCommand = cmd;
	s->reqLength  = num;
	s->error      = 0;
	for(uint32_t i = 0; i < num; i++) DATA->tx[1 + i] = words[i];
	START_COMMAND();
	while(s->sending);
	if(s->error != 0) DATA->errors |= 0x100u<<s->error;
	return DATA->rx[1];
}

static uint32_t pattern(const uint32_t num, const uint32_t i) { return (num + 1) * 0x9E3779B1u + i; }

static void receive(const uint32_t header, const uint32_t words)
{
	if(command(0x26, 0, 0) == 0) return;
	if(DATA->rx[1] != header || DATA->rx[2] != DATA->received) DATA->errors |= 2;
	for(uint32_t i = 1; i < words; i++) if(DATA->rx[2 + i] != pattern(DATA->received, i)) DATA->errors |= 4;
	DATA->received++;
}

static void send(const uint32_t header, const uint32_t words)
{
	uint32_t data[20] = {header, DATA->sent};
	for(uint32_t i = 1; i < words; i++) data[1 + i] = pattern(DATA->sent, i);
	DATA->sent++;
	command(0x25, data, 1 + words);
}

static void onParent(const uint32_t event)
{
	DATA->event = event;
}

static void onChild(const uint32_t event)
{
	if(event == 0x28)
	{
		const uint32_t old = DATA->received;
		receive(76, 19);
		if(DATA->received != old) { send(12u<<8, 3); return; }
	}
	else if(event != 0x27)
	{
		DATA->step = 100; // Disconnected.
		return;
	}
	command(0x27, 0, 0);
}

static void waitFrame(void)
{
	while(*(volatile uint16_t*)0x4000006 >= 160);
	while(*(volatile uint16_t*)0x4000006 < 160);
	DATA->frames++;
}

void interrupt(void); // See below.

int main(void)
{
	for(uint32_t i = 0; i < sizeof(Data) / 4; i++) ((volatile uint32_t*)DATA)[i] = 0;
	Status *const s = STATUS = &DATA->status;
	s->txPacket = DATA->tx;
	s->rxPacket = DATA->rx;
	s->timer    = 3;
	s->isMaster = 1;
	*(volatile uint32_t*)0x3007FFC = (uint32_t)interrupt;
	*(volatile uint16_t*)0x4000004 = 150<<8 | 0x20; // The games restart the sound in line 150.
	*(volatile uint16_t*)0x4000200 = 0x44; // Timer 3 and VCount.
	*(volatile uint16_t*)0x4000208 = 1;
	while(DATA->role == 0) waitFrame();

	const bool parent = DATA->role == 1;
	if(GET_ID() != 0) DATA->errors |= 32; // The cable isn't connected.
	DATA->wireless = 1;
	if(GET_ID() != 7) DATA->errors |= 32;
	if(CHECK_ID(1) != 0x8001) DATA->errors |= 8;
	command(0x10, 0, 0);
	command(0x17, (const uint32_t[1]){0x003C0420}, 1);
	command(0x16, (const uint32_t[6]){0x1234, 1, 2, 3, 4, DATA->role}, 6);
	DATA->step = 1;
	if(parent)
	{
		s->callbackS = onParent;
		command(0x19, 0, 0);
		do { waitFrame(); command(0x1A, 0, 0); } while(s->ackLength == 0);
		command(0x1B, 0, 0);
		DATA->step = 2;
		bool again = false;
		while(DATA->sent < FRAMES || DATA->received < FRAMES)
		{
			waitFrame();
			if(DATA->sent == FRAMES) { receive(12u<<8, 3); continue; }
			DATA->event = 0;
			if(again) command(0x37, 0, 0);
			else      send(76, 19);
			while(DATA->event == 0);
			again = DATA->event != 0x28 && DATA->rx[1] == 0;
			receive(12u<<8, 3);
		}
		DATA->step = 3;
		for(uint32_t i = 0; i < 30; i++) waitFrame();
		command(0x30, (const uint32_t[1]){1}, 1);
		// An error. emulator_test.c checks if it hears about it.
		*(volatile uint32_t*)0x03005008 = 0x00F0<<16;
		*(volatile uint32_t*)0x03005010 = 0x0701<<16 | 0x0026;
		SET_ERROR(0x00F02701, 1, 2, 1);
		if(ERROR_BUFFER[0] != 0x00F02701 || (ERROR_BUFFER[1] & 0xFFFFFF) != 0x010102) DATA->errors |= 128;
		DATA->step = 100;
	}
	else
	{
		s->callbackS = onChild;
		command(0x1C, 0, 0);
		do { waitFrame(); command(0x1D, 0, 0); } while(s->ackLength == 0);
		DATA->id = DATA->rx[1] & 0xFFFF;
		command(0x1E, 0, 0);
		command(0x1F, (const uint32_t[1]){DATA->id}, 1);
		do waitFrame(); while(command(0x20, 0, 0)>>24 == 1);
		if(command(0x21, 0, 0)>>24 != 0) DATA->errors |= 16;
		DATA->step = 2;
		command(0x27, 0, 0);
	}
	while(1) waitFrame();
}

// Replaced by g3Patch().
__asm__(".section .slot1, \"ax\"\n.thumb\npush {lr}\nb .\n.space 32\n"
        ".section .slot2, \"ax\"\n.thumb\npush {lr}\nb .\n.space 32\n"
        // GetMultiplayerId() like in the games. The number of the adapter is always 7 here.
        ".section .slot3, \"ax\"\n.thumb\npush {lr}\nldr r0, 2f\nldrb r0, [r0]\ncmp r0, #1\nbeq 1f\n"
        "ldr r0, 3f\nldr r0, [r0]\nlsl r0, r0, #26\nlsr r0, r0, #30\nb 4f\n"
        ".align 2\n2: .word 0x02000000 + 32\n3: .word 0x04000128\n1: mov r0, #7\n4: pop {r1}\nbx r1\n"
        // SetLinkErrorBuffer().
        ".section .slot7, \"ax\"\n.thumb\nb .\n.align 2\n.space 16\n.word 0x02022B00\n"
        ".section .slot4, \"ax\"\n.thumb\n.global timer\n.thumb_func\ntimer:\npush {lr}\nb .\n.space 32\n"
        ".section .slot5, \"ax\"\n.thumb\npush {lr}\nb .\n.space 32\n"
        ".section .slot6, \"ax\"\n.thumb\npush {lr}\nb .\n.space 32\n");

// Calls the handler in system mode, because the stack for interrupts is too small.
__asm__(".text\n.arm\n.global interrupt\ninterrupt:\n"
        "mov r0, #0x4000000\nadd r0, r0, #0x200\n"
        "ldrh r1, [r0, #2]\ntst r1, #4\nmovne r1, #4\nstrneh r1, [r0, #2]\nbxne lr\n"
        "mov r1, #0x40\nstrh r1, [r0, #2]\n"
        "ldrh r1, [r0]\nmrs r2, spsr\npush {r0-r2, lr}\nbic r3, r1, #0x40\nstrh r3, [r0]\n"
        "msr cpsr_c, #0x1F\npush {lr}\nldr r0, =timer\nmov lr, pc\nbx r0\npop {lr}\n"
        "msr cpsr_c, #0x92\npop {r0-r2, lr}\nstrh r1, [r0]\nmsr spsr_cf, r2\nbx lr\n.pool\n");
