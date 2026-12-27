// SPDX-License-Identifier: GPL-3.0-or-later
// The radio of the DS inside of the 3DS, for packets between 2 consoles without a router. Doesn't use interrupts.
// The registers and the start sequence are the ones from GBATEK and DSWiFi (MIT, Stephen Stair and Antonio Niño Díaz).
#pragma once

#include "types.h"

#define DS_RADIO_MAX_DATA         (512u)
#define DS_RADIO_CALIBRATION_SIZE (0x200u) // The start of the flash chip on the Wi-Fi board.

// What dsRadioStart() does. Also returned on errors: the step that failed.
typedef enum
{
	DS_RADIO_OK          = 0,
	DS_RADIO_CALIBRATION = 1, // The data from the flash chip is damaged.
	DS_RADIO_CHIP        = 2, // Starts the Atheros chip and then switches the antenna to the radio of the DS.
	DS_RADIO_ID          = 3, // Reads the ID of the radio.
	DS_RADIO_RAM         = 4,
	DS_RADIO_BASEBAND    = 5, // The chip behind the registers. Its first and last register.
	DS_RADIO_RF          = 6, // The one behind that, for the channel.
	DS_RADIO_SETTINGS    = 7,
	DS_RADIO_RECEIVER    = 8  // It has to say that it's ready.
} DsRadioStep;

typedef struct
{
	uintptr_t ioBase;            // Where the registers at 0x10100000 are mapped.
	void (*sleepUs)(u32 us);     // At least this time.
	u32 (*getMs)(void);          // Any clock that counts up. May overflow.
	void (*step)(DsRadioStep s); // Before each step, can be NULL.
	// Starts the firmware of the Atheros chip. The radio of the DS is a part of it and gets no clock otherwise. The chip
	// must not be reset after that. Returns whether it worked.
	bool (*prepare)(void);
	// Waits until the radio can be used, before each access. Can be NULL.
	void (*waitAccess)(void);
} DsRadioHost;

typedef struct
{
	u16 id;          // 0x1440: DS, 0xC340: DS Lite and later.
	u16 baseband;    // Register 0.
	u8 rfType;       // 2 or 3.
	u8 mac[6];
	u32 received;    // Packets of the other console.
	u32 foreign;     // All others, for example of routers.
	u32 damaged;     // Had to start over with an empty buffer.
	u32 broken;      // Packets with a wrong checksum.
	u32 sent;
	u32 failed;
	u32 stuck;       // The hardware never finished these.
	u16 lastStatus;  // What the hardware said about the last one.
	// Registers from the last call of dsRadioGetInfo(), or from before the radio was turned off.
	u16 rfPins, rfStatus, powerState, txBusy;
	u16 bbDifferent; // Baseband registers that don't have the value that was written. Some are read only.
} DsRadioInfo;

// calibration: DS_RADIO_CALIBRATION_SIZE bytes, copied. channel: 1-13.
u32 dsRadioStart(const DsRadioHost *host, const u8 *calibration, u32 channel);
void dsRadioStop(void);          // Gives the antenna back.
bool dsRadioIsOk(void);          // False if it has to be started again.

bool dsRadioCanSend(void);       // The last packet is done.
// To everyone in reach. Some packets get lost. The radio could repeat them until the other one confirms them, but most of
// these confirmations don't arrive on the 3DS, so it only wasted time. The data doesn't have to be aligned.
bool dsRadioSend(const void *data, u32 size);
// Returns the size of a packet from the other console or 0. data: DS_RADIO_MAX_DATA bytes.
u32 dsRadioReceive(u8 from[6], void *data);
const DsRadioInfo* dsRadioGetInfo(void);
