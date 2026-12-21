// SPDX-License-Identifier: GPL-3.0-or-later
// The tests run on 64 bit PCs, where the addresses of the console may not be usable (macOS reserves the first 4 GB). So
// CMakeLists.txt adds IO_MAP to them. The lower 32 bits stay the same.
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>

static inline void mapIo(const uint32_t addr, const size_t size)
{
	void *const wanted = (void*)(IO_MAP + addr);
	if(mmap(wanted, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) == wanted) return;
	printf("Can't map %p\n", wanted);
	exit(1);
}
