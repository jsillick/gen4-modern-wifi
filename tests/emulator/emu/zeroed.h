// SPDX-License-Identifier: GPL-3.0-or-later
// A new object in memory that is all zero. Two things rely on it: melonDS's GPU reads members in its constructor that nothing has set
// yet, and the state of sim.c was static there. New memory is mostly zero on Linux, but not on macOS.
#pragma once
#include <cstring>
#include <new>
#include <utility>
template<typename T, typename... Args> T* makeZeroed(Args&&... args)
{
	void *p;
	if constexpr(alignof(T) > __STDCPP_DEFAULT_NEW_ALIGNMENT__) p = ::operator new(sizeof(T), std::align_val_t(alignof(T))); else p = ::operator new(sizeof(T));
	memset(p, 0, sizeof(T)); return new(p) T(std::forward<Args>(args)...);
}
