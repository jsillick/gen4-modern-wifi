// SPDX-License-Identifier: GPL-3.0-or-later
// The settings of libn3ds, but FatFs can format disks.
#include "arm9/fatfs/ffconf.h"
#undef FF_USE_MKFS
#define FF_USE_MKFS 1
