// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Jake Sillick
// The start of pokemon-gen3-3ds-link.bin. The file has one program for each loader, because they run in very different places:
// next to Nintendo's AgbBg with Luma3DS (gba_wifi.h) and alone on a CPU core with open_agb_firm (gba_wifi_oaf.h). A loader
// reads this, and then only its own program. Loaders copy this file.
#pragma once

#include <stdint.h>

#define GEN3_LINK_FILE   "/_nds/pokemon-gen3-3ds-link.bin" // After the SD card's device, for example "sdmc:".

// Only for this header. The programs have their own versions, so a change to one doesn't matter for the other loader.
#define GEN3_LINK_MAGIC  (0x314C3347u) // "G3L1"

typedef struct
{
	uint32_t offset;         // In the file, a multiple of 32.
	uint32_t size;
} Gen3LinkProgram;

typedef struct
{
	uint32_t magic;
	uint32_t fileSize;
	Gen3LinkProgram luma;    // Starts with GbwHeader.
	Gen3LinkProgram oaf;     // Starts with GwoHeader.
} Gen3LinkHeader;

// Whether the header belongs to a whole file of this size and program (one of the two in it) is inside of it.
static inline int gen3LinkIsValid(const Gen3LinkHeader *header, const Gen3LinkProgram *program, uint32_t fileSize)
{
	return header->magic == GEN3_LINK_MAGIC && header->fileSize == fileSize && program->offset >= sizeof(*header) &&
	       program->offset % 32 == 0 && program->offset <= fileSize && program->size <= fileSize - program->offset;
}
