// SPDX-License-Identifier: GPL-3.0-or-later
// source/arm9/fat_ro.c with disks that FatFs has made.
#include "disk.h"
#include "arm9/fat_ro.c"

#define START     (77u) // Of the partition.
#define BIG_SIZE  (300001u)

static u32 g_reads = 0, g_maxCount = 0, g_failAt = 0;
static bool readDisk(u32 sector, u32 count, void *buf)
{
	assert(sector >= START && count != 0 && sector - START + count <= g_diskSectors && ((uintptr_t)buf & 3) == 0);
	if(++g_reads == g_failAt) return false;
	if(count > g_maxCount) g_maxCount = count;
	memcpy(buf, g_disk + (size_t)(sector - START) * 512, (size_t)count * 512);
	return true;
}

static u8 g_data[BIG_SIZE];
alignas(4) static u8 g_buf[BIG_SIZE + 512];
static FatVolume v;

static bool isApp(const char *name, const void *arg) { (void)arg; return strlen(name) == 12 && strcmp(name + 8, ".app") == 0; }
static u32 readPath(const char *path)
{
	FatEntry e;
	memset(g_buf, 0xEE, sizeof(g_buf));
	return fatMount(&v, readDisk, START, g_diskSectors) && fatOpen(&v, path, &e) ? fatRead(&v, &e, g_buf, sizeof(g_buf) & ~511u) : 0;
}

static void test(const u32 sectors, const BYTE format, const u32 clusterSize, const bool is32)
{
	makeDisk(sectors, format, clusterSize);
	assert(f_mkdir("title") == FR_OK && f_mkdir("title/00040130") == FR_OK && f_mkdir("title/00040130/00002d02") == FR_OK);
	const char *const dir = "title/00040130/00002d02/content";
	assert(f_mkdir(dir) == FR_OK);
	char path[128];
	// Enough entries for several clusters, with long names and deleted ones between them.
	for(u32 i = 0; i < 300; i++)
	{
		sprintf(path, "%s/A much longer name than usual %u.tmd", dir, i);
		writeFile(path, g_data, 10);
		if(i % 3 == 0) assert(f_unlink(path) == FR_OK);
	}
	sprintf(path, "%s/cmd", dir);
	assert(f_mkdir(path) == FR_OK);

	// Two files that grow in turns are in many pieces.
	FIL a, b;
	UINT n;
	assert(f_open(&b, "other.bin", FA_CREATE_NEW | FA_WRITE) == FR_OK);
	sprintf(path, "%s/0000001a.app", dir);
	assert(f_open(&a, path, FA_CREATE_NEW | FA_WRITE) == FR_OK);
	for(u32 pos = 0; pos < BIG_SIZE;)
	{
		u32 size = clusterSize * (1 + pos % 3);
		if(size > BIG_SIZE - pos) size = BIG_SIZE - pos;
		assert(f_write(&a, g_data + pos, size, &n) == FR_OK && f_sync(&a) == FR_OK && f_write(&b, g_data, 100 + pos % 999, &n) == FR_OK && f_sync(&b) == FR_OK);
		pos += size;
	}
	assert(f_close(&a) == FR_OK && f_close(&b) == FR_OK);
	writeFile("whole.bin", g_data, BIG_SIZE);
	writeFile("small.BIN", g_data, 1);
	writeFile("Empty", g_data, 0);

	assert(readPath("title/00040130/00002d02/content/0000001a.app") == BIG_SIZE && v.is32 == is32);
	assert(memcmp(g_buf, g_data, BIG_SIZE) == 0);
	assert(readPath("TITLE/00040130/00002D02/content/0000001A.APP") == BIG_SIZE);
	g_maxCount = 0;
	assert(readPath("whole.bin") == BIG_SIZE && memcmp(g_buf, g_data, BIG_SIZE) == 0 && g_maxCount > 100); // At once.
	assert(readPath("small.bin") == 1 && g_buf[0] == g_data[0] && g_buf[512] == 0xEE);
	assert(readPath("empty") == 0 && readPath("none") == 0 && readPath("title") == 0 && readPath("small.bin/x") == 0 && readPath("title/none/x") == 0);

	FatEntry d, e;
	assert(fatOpen(&v, dir, &d) && d.isDir && fatFind(&v, &d, isApp, NULL, &e) && e.size == BIG_SIZE && !e.isDir);
	assert(fatRead(&v, &e, g_buf, BIG_SIZE - 1) == 0 && fatRead(&v, &e, g_buf, BIG_SIZE) == 0); // Needs full sectors.
	assert(fatOpen(&v, "title", &d) && !fatFind(&v, &d, isApp, NULL, &e));

	// Each read can fail.
	g_reads = 0;
	assert(readPath("title/00040130/00002d02/content/0000001a.app") == BIG_SIZE);
	const u32 total = g_reads;
	for(u32 i = 1; i <= total; i++)
	{
		g_reads = 0;
		g_failAt = i;
		assert(readPath("title/00040130/00002d02/content/0000001a.app") == 0);
	}
	g_failAt = 0;

	// Damaged disks: never outside of the partition or the buffers (readDisk() and the sanitizers check that) and no endless loop.
	u8 *const good = malloc((size_t)g_diskSectors * 512);
	memcpy(good, g_disk, (size_t)g_diskSectors * 512);
	const u32 meta = v.dataStart - START + 64 * v.clusterSectors; // Everything except for most of the files.
	for(u32 i = 0; i < 3000; i++)
	{
		u32 changed[8];
		for(u32 j = 0; j < 8; j++)
		{
			const u32 range = (i % 3 == 0 ? 90 : i % 3 == 1 ? 8192 : meta * 512);
			changed[j] = (u32)rand() % range;
			g_disk[changed[j]] = rand()>>8;
		}
		readPath("title/00040130/00002d02/content/0000001a.app");
		for(u32 j = 0; j < 8; j++) g_disk[changed[j]] = good[changed[j]];
	}

	// A file and a directory that never end.
	assert(readPath("title/00040130/00002d02/content/0000001a.app") == BIG_SIZE && fatOpen(&v, dir, &d));
	u8 *const fat = g_disk + (size_t)(v.fatStart - START) * 512;
	if(is32) memcpy(fat + d.cluster * 4, &d.cluster, 4);
	else memcpy(fat + d.cluster * 2, &d.cluster, 2);
	assert(readPath("title/00040130/00002d02/content/none") == 0);
	free(good);
}

int main(void)
{
	srand(1);
	for(u32 i = 0; i < BIG_SIZE; i++) g_data[i] = rand()>>8;
	test(40000, FM_FAT, 1024, false);
	test(DISK_SECTORS, FM_FAT, 8192, false);
	test(DISK_SECTORS, FM_FAT32, 512, true);

	// Not for us.
	makeDisk(4000, FM_FAT, 1024); // FAT12.
	assert(!fatMount(&v, readDisk, START, g_diskSectors));
	memset(g_disk, 0, 512);
	assert(!fatMount(&v, readDisk, START, g_diskSectors) && !fatMount(&v, readDisk, START, 0));
	puts("FAT OK");
	return 0;
}
