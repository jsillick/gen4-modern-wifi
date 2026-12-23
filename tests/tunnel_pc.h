// SPDX-License-Identifier: GPL-3.0-or-later
// What tunnel.c needs on the PC (tunnel_test.c builds it twice, once for each console).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define TUNNEL_TEST
extern volatile uint32_t g_testIme;
#define REG_IME g_testIme

// The game's memory from 0x02000000.
#define TEST_GAME_BASE (0x02000000u)
extern uint8_t g_testGame[0x10000];
#define GAME_PTR(addr) ((addr) == 0 ? (const uint8_t*)0 : (const uint8_t*)&g_testGame[(addr) - TEST_GAME_BASE])
