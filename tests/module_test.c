// SPDX-License-Identifier: GPL-3.0-or-later
// The option files as built, checked and prepared the way loaders do it (ds_wifi_module.h).
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../include/ds_wifi_module.h"

// The words of DswModule, as the native pointers are 64 bits.
enum { W_MAGIC, W_OPTION, W_START, W_END, W_FILE_SIZE, W_SUM, W_INIT, W_RUN, W_COUNT };

static uint32_t sum(const uint32_t *words, uint32_t size)
{
	return dswAddSum(0x4D575344u, words + W_INIT, words + size / 4);
}

static void check(const char *path, uint32_t coreStart)
{
	FILE *f = fopen(path, "rb");
	if(f == NULL) { printf("Can't open %s\n", path); exit(1); }
	uint32_t words[DSW_MODULE_SIZE / 4] = {0};
	const uint32_t size = (uint32_t)fread(words, 1, sizeof(words), f);
	fclose(f);

	const uint32_t slot = DSW_MODULE_SLOT(coreStart, 0);
	assert(size >= W_COUNT * 4 && size % 4 == 0);
	assert(words[W_MAGIC] == DSW_MODULE_MAGIC && words[W_OPTION] == DSW_OPT_TUNNELING);
	assert(words[W_START] == slot && words[W_END] >= slot + size && words[W_END] <= slot + DSW_MODULE_SIZE);
	assert(words[W_FILE_SIZE] == 0 && words[W_SUM] == 0);
	assert(words[W_INIT] > slot && words[W_INIT] < slot + size && words[W_RUN] > slot && words[W_RUN] < slot + size);

	// What a loader writes, and the check of the core: any change to the code breaks it.
	words[W_FILE_SIZE] = size;
	words[W_SUM] = sum(words, size);
	const uint32_t good = words[W_SUM];
	words[size / 4 - 1] ^= 1;
	assert(sum(words, size) != good);
}

int main(int argc, char **argv)
{
	assert(argc == 3);
	assert(DSW_MODULE_SLOT(0x0DFCC000u, 0) == 0x0DFAC000u && DSW_MODULE_SLOT(0x0DFCC000u, 1) == 0x0DF8C000u);
	assert(DSW_MODULES_START(0x0CF98000u) == 0x0CF58000u);
	assert(dswModuleOption(0) == DSW_OPT_TUNNELING && dswModuleOption(1) == DSW_OPT_REMOTE_INPUT);
	check(argv[1], 0x0DFCC000u);
	check(argv[2], 0x0CF98000u);
	return 0;
}
