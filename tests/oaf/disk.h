// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// A disk in memory with FatFs on it.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "ff.h"
#include "diskio.h"

#define DISK_SECTORS  (150000u)

static u8 *g_disk;
static u32 g_diskSectors;
static FATFS g_fs;

DSTATUS disk_status(BYTE drive) { (void)drive; return 0; }
DSTATUS disk_initialize(BYTE drive) { (void)drive; return 0; }
DRESULT disk_read(BYTE drive, BYTE *buf, LBA_t sector, UINT count)
{
	(void)drive;
	assert(sector + count <= g_diskSectors);
	memcpy(buf, g_disk + (size_t)sector * 512, (size_t)count * 512);
	return RES_OK;
}
DRESULT disk_write(BYTE drive, const BYTE *buf, LBA_t sector, UINT count)
{
	(void)drive;
	assert(sector + count <= g_diskSectors);
	memcpy(g_disk + (size_t)sector * 512, buf, (size_t)count * 512);
	return RES_OK;
}
DRESULT disk_ioctl(BYTE drive, BYTE cmd, void *buf)
{
	(void)drive;
	if(cmd == GET_SECTOR_COUNT) *(LBA_t*)buf = g_diskSectors;
	if(cmd == GET_BLOCK_SIZE) *(DWORD*)buf = 1;
	return RES_OK;
}

static void makeDisk(const u32 sectors, const BYTE format, const u32 clusterSize)
{
	static BYTE work[32768];
	free(g_disk);
	g_disk = calloc(sectors, 512);
	g_diskSectors = sectors;
	const MKFS_PARM parm = {format | FM_SFD, 1, 1, 512, clusterSize};
	assert(f_mkfs("", &parm, work, sizeof(work)) == FR_OK && f_mount(&g_fs, "", 1) == FR_OK);
}

static void writeFile(const char *const path, const void *const data, const u32 size)
{
	FIL f;
	UINT written;
	assert(f_open(&f, path, FA_CREATE_ALWAYS | FA_WRITE) == FR_OK);
	assert(f_write(&f, data, size, &written) == FR_OK && written == size && f_close(&f) == FR_OK);
}
