// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ds_wifi.h"
#include "types.h"

// Checks the option files in their slots and starts them. In the first run().
void modulesInit(DswShared *shared);
// Runs them for a moment. In each run of the core.
void modulesRun(void);
// Received UDP data (see NetUdpFunc).
void modulesUdp(u16 port, const u8 srcIp[4], u16 srcPort, const u8 *data, u32 size);
