/*
*   This file is part of Luma3DS
*   Copyright (C) 2016-2021 Aurora Wright, TuxSH
*
*   This program is free software: you can redistribute it and/or modify
*   it under the terms of the GNU General Public License as published by
*   the Free Software Foundation, either version 3 of the License, or
*   (at your option) any later version.
*
*   This program is distributed in the hope that it will be useful,
*   but WITHOUT ANY WARRANTY; without even the implied warranty of
*   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
*   GNU General Public License for more details.
*
*   You should have received a copy of the GNU General Public License
*   along with this program.  If not, see <http://www.gnu.org/licenses/>.
*
*   Additional Terms 7.b and 7.c of GPLv3 apply to this file:
*       * Requiring preservation of specified reasonable legal notices or
*         author attributions in that material or in the Appropriate Legal
*         Notices displayed by works containing it.
*       * Prohibiting misrepresentation of the origin of that material,
*         or requiring that modified versions of such material be marked in
*         reasonable ways as different from the original version.
*/

#include "types.h"
#include "svc.h"
#include "mem_map.h"
#include "game_link.h"
#include "gen3_patch.h"
#include "gen3_tunnel.h"
#include "gba_host.h"
#include "gba_wifi.h"

#define REG_LGY_PADCNT   (*(const vu16 *)(IO_COMMON_BASE + 0x4110A)) // Mirror of the GBA's KEYCNT.
#define REG_LGY_PAD_SEL  (*(vu16 *)(IO_COMMON_BASE + 0x41110))       // Which buttons to override.
#define REG_LGY_PAD_VAL  (*(vu16 *)(IO_COMMON_BASE + 0x41112))       // 0 = pressed.

#define GBA_ROM          ((u8 *)0x08000000) // Only mapped until the GBA starts.
#define GBA_ROM_SIZE     (0x2000000u)

// The lowest. The default for threads in AgbBg is 0x30 and the kernel doesn't switch between threads with the same
// priority on its own, so we would block them.
#define THREAD_PRIORITY  (0x3F)
#define CORE_DEFAULT     (-2)
#define CORE1_FRAMES     (30u)     // Time for the thread on core 1 to show that it runs.
#define WIFI_FRAME       (300u)    // ~5 seconds.
#define SLICE_TICKS      (2 * TICKS_PER_MS)
#define YIELD_NS         (200000ll)

// The first part is for the game to really stop, the last one in case our thread has to wait between looking at the clock
// and using the radio.
#define WINDOW_BEGIN     (30 * TICKS_PER_MS / 1000)
#define WINDOW_END       ((G3_WINDOW_US - 150) * TICKS_PER_MS / 1000)

static_assert(sizeof(G3Packet) <= GBA_MAX_PEER_PACKET, "Error: G3Packet is too big!");

// AgbBg only uses core 0, so we never have to sleep on core 1. The other one is only for the case that this fails.
static alignas(8) u8 g_stack2[0x1000];
extern const GbwData __data__;
extern const vu32 g_remoteInput; // Both filled in by Luma.
static vu32 g_frame = 0;
static vu32 g_alive = 0;
static vu32 g_giveUp = 0;
static bool g_core1;
static bool g_patched = false;
static G3Tunnel g_tunnel;
static bool g_window = false;
static u32 g_windowSeen, g_windowNotSeen; // When it was seen first and the last time that it was not open.

#ifdef DS_RADIO_TEST
void testWaiting(void); // See gba/radio/test.c

u32 linkLastWindow(void)
{
    return g_windowSeen;
}
#endif

static u32 getMs(void)
{
    return (u32)(svcGetSystemTick() / TICKS_PER_MS);
}

// One look at the registers. Returns whether the game is exchanging something.
static bool step(void)
{
    static bool active = false;
    static u16 sel, val, ourVal; // The first 2 are the values of AgbBg.

    // The other side can write while we read. Only use values that are stable.
    const u32 now = (u32)svcGetSystemTick(), keycnt = REG_LGY_PADCNT;
    if(REG_LGY_PADCNT != keycnt) return active;

    const bool window = (keycnt & G3_MASK) == G3_WINDOW;
    if(!window) g_windowNotSeen = now;
    else if(!g_window) g_windowSeen = now;
    g_window = window;
    if(window) return false; // An exchange continues later.

    u32 pressed;
    if(!g3Step(&g_tunnel, keycnt, &pressed))
    {
        if(active)
        {
            REG_LGY_PAD_VAL = val;
            REG_LGY_PAD_SEL = sel;
            active = false;
        }
        return false;
    }

    // AgbBg writes both registers once per frame. Remember the new values for later.
    const u16 curSel = REG_LGY_PAD_SEL, curVal = REG_LGY_PAD_VAL;
    if(!active || (curSel & G3_MASK) != G3_MASK || (curVal & G3_MASK) != ourVal)
    {
        sel = curSel;
        val = curVal;
        active = true;
    }
    ourVal = ~pressed & G3_MASK;
    if((curVal & G3_MASK) != ourVal) REG_LGY_PAD_VAL = ourVal;
    if((curSel & G3_MASK) != G3_MASK) REG_LGY_PAD_SEL = G3_MASK;
    return true;
}

void linkPoll(void)
{
    if(!g_patched || !step()) return;

    // Usually this is over after less than 1 ms.
    const u32 start = (u32)svcGetSystemTick();
    do
    {
        for(u32 i = 0; i < 64; i++) if(!step()) return;
    } while((u32)svcGetSystemTick() - start < SLICE_TICKS);
}

// We could have seen it late, so only the time when it was not open yet counts for the end.
static bool isWindowOpen(void)
{
    const u32 now = (u32)svcGetSystemTick();
    return g_window && now - g_windowSeen >= WINDOW_BEGIN && now - g_windowNotSeen < WINDOW_END;
}

void linkWaitWindow(void)
{
    while(!isWindowOpen())
    {
#ifdef DS_RADIO_TEST
        testWaiting();
#endif
        if(!g_core1) svcSleepThread(YIELD_NS / 4);
        for(u32 i = 0; i < 16; i++) linkPoll();
    }
}

void linkWait(s64 ns)
{
    const u32 ticks = (u32)ns / 1000 * TICKS_PER_MS / 1000;
    const u32 start = (u32)svcGetSystemTick();
    do
    {
        if(!g_core1) svcSleepThread(YIELD_NS);
        for(u32 i = 0; i < 64; i++) linkPoll();
    } while((u32)svcGetSystemTick() - start < ticks);
}

void linkThreadStart(void *arg)
{
    if(g_giveUp != 0 && arg != NULL) svcExitThread(); // Too late, the other one has replaced us.
    g_alive = 1;
    while(g_frame < WIFI_FRAME) linkWait(1000000ll);
}

void linkFrame(void (*thread)(void *), void *stackTop)
{
    if(g_frame > WIFI_FRAME) return;

    u32 handle = 0;
    if(g_frame == 0)
    {
        g_core1 = true;
        if(svcCreateThread(&handle, thread, (void *)1, stackTop, THREAD_PRIORITY, 1) < 0) g_giveUp = 1;
    }
    else if(g_alive == 0 && (g_giveUp != 0 || g_frame == CORE1_FRAMES))
    {
        // On errors the game continues without us.
        g_giveUp = 1;
        g_core1 = false;
        g_alive = 1; // Only once.
        svcCreateThread(&handle, thread, NULL, g_stack2 + sizeof(g_stack2), THREAD_PRIORITY, CORE_DEFAULT);
    }
    g_frame++;
}

u32 linkSendPacket(void *packet)
{
    return (g_patched ? g3Send(&g_tunnel, getMs(), packet) : 0);
}

void linkReceivePacket(const void *packet, u32 size)
{
    if(g_patched) g3Receive(&g_tunnel, getMs(), packet, size);
}

void linkSetResendMs(u32 ms)
{
    g_tunnel.resendMs = ms;
}

void linkPatchGame(void)
{
    // Other consoles see these numbers. The Wi-Fi code also uses the random ones for its keys, so don't show them directly.
    u32 hash[2] = {0, 0};
    for(u32 i = 0; i < 16; i++) hash[i % 2] = (hash[i % 2] ^ __data__.random[i]) * 0x9E3779B1u;
    g3Init(&g_tunnel, hash[0], hash[1]);

    g_patched = g3Patch(GBA_ROM, GBA_ROM_SIZE, g_remoteInput == 0);
}

bool linkIsPatched(void)
{
    return g_patched;
}
