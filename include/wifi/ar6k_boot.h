// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Jake Sillick
#pragma once

#include "types.h"


#ifdef __cplusplus
extern "C"
{
#endif

// Firmware start through the boot ROM (BMI). Returns the same errors as
// ar6k_sdio.h or one of these.
#define AR6K_ERR_OVERFLOW  (4u) // The chip didn't empty the mailbox fast enough.
#define AR6K_ERR_RESET     (5u) // The chip didn't restart.
#define AR6K_ERR_BOARD     (6u) // The board data is invalid.
#define AR6K_ERR_FW_FILE   (14u) // ARM11 only: The firmware is missing or invalid.
#define AR6K_ERR_NO_FW     (16u) // The firmware in the chip's RAM didn't start. Only restarting DS mode helps.

// Chip RAM with parameters shared between the firmware and us. 0x500400 on the AR6002 of older DSi, 0x520000 on the
// AR6013/AR6014 of newer DSi and the 3DS. Valid after AR6K_restartFirmware() has read the chip ID.
#define AR6K_HOST_INTEREST  (AR6K_hostInterest())
u32 AR6K_hostInterest(void);



// Reads 4 bytes from the mailbox.
u32 AR6K_mboxRead32(u32 *const out);

// Asks the boot ROM for the chip version. Only before the firmware is started.
u32 AR6K_bmiGetTargetId(u32 *const version, u32 *const type);

// ARM7: Restarts the firmware that the 3DS system left in the chip's RAM. We never upload a firmware ourselves.
// ARM11: Uploads g_firmware and starts it, because the chip gets reset before.
// Function 1 must be enabled.
u32 AR6K_restartFirmware(void);

#ifdef __cplusplus
} // extern "C"
#endif
