// SPDX-License-Identifier: GPL-3.0-or-later
#include "tunnel_pc.h"
#define g_module   g_moduleB
#define testFindWl testFindWlB
bool testFindWlB(void* (**alloc)(uint32_t, uint32_t), void (**post)(uint32_t, void*));
#include "../source/tunnel/tunnel.c"
