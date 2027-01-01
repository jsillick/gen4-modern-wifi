// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Jake Sillick

#include "types.h"
#include "svc.h"
#include "mem_map.h"
#include "game_link.h"
#include "gen3_patch.h"
#include "gen3_tunnel.h"
#include "gba_host.h"
#include "gba_wifi.h"
#include "message.h"

#define REG_LGY_PADCNT   (*(const vu16 *)(IO_COMMON_BASE + 0x4110A)) // Mirror of the GBA's KEYCNT.
#define REG_LGY_PAD_SEL  (*(vu16 *)(IO_COMMON_BASE + 0x41110))       // Which buttons to override.
#define REG_LGY_PAD_VAL  (*(vu16 *)(IO_COMMON_BASE + 0x41112))       // 0 = pressed.

#ifndef GBA_ROM
#define GBA_ROM          ((u8 *)0x08000000) // Only mapped until the GBA starts.
#endif
#define GBA_ROM_SIZE     (0x2000000u)

// The lowest. The default for threads in AgbBg is 0x30 and the kernel doesn't switch between threads with the same
// priority on its own, so we would block them.
#define THREAD_PRIORITY  (0x3F)
#define CORE_DEFAULT     (-2)
#define CORE1_FRAMES     (30u)     // Time for the thread on core 1 to show that it runs.
#define WIFI_FRAME       (300u)    // ~5 seconds.
#define SLICE_TICKS      (2 * TICKS_PER_MS)
#define YIELD_NS         (200000ll)

static_assert(sizeof(G3Packet) <= GBA_MAX_PEER_PACKET && sizeof(RfuPacket) <= GBA_MAX_PEER_PACKET && sizeof(RfuLogPacket) <= GBA_MAX_PEER_PACKET, "Error: The packets are too big!");

// AgbBg only uses core 0, so we never have to sleep on core 1. The other one is only for the case that this fails.
static alignas(8) u8 g_stack2[0x1000];
extern const GbwData __data__;
static vu32 g_frame = 0;
static vu32 g_alive = 0;
static vu32 g_giveUp = 0;
static bool g_core1;
static bool g_patched = false;
static G3Tunnel g_tunnel;
#if WIRELESS_LOG
static vu32 g_hookFrames = 0;
#endif

static u32 getMs(void)
{
    return (u32)(svcGetSystemTick() / TICKS_PER_MS);
}

static bool g_active = false;

// One look at the registers. Returns whether the game is exchanging something.
static bool step(void)
{
    static u16 sel, val, ourVal; // The first 2 are the values of AgbBg.

    // The other side can write while we read. Only use values that are stable.
    const u32 keycnt = REG_LGY_PADCNT;
    if(REG_LGY_PADCNT != keycnt) return g_active;

    u32 pressed;
    if(!g3Step(&g_tunnel, keycnt, &pressed))
    {
        if(g_active)
        {
            REG_LGY_PAD_VAL = val;
            REG_LGY_PAD_SEL = sel;
            g_active = false;
        }
        return false;
    }

    // AgbBg writes both registers once per frame. Remember the new values for later.
    const u16 curSel = REG_LGY_PAD_SEL, curVal = REG_LGY_PAD_VAL;
    if(!g_active || (curSel & G3_MASK) != G3_MASK || (curVal & G3_MASK) != ourVal)
    {
        sel = curSel;
        val = curVal;
        g_active = true;
    }
    ourVal = ~pressed & G3_MASK;
    if((curVal & G3_MASK) != ourVal) REG_LGY_PAD_VAL = ourVal;
    if((curSel & G3_MASK) != G3_MASK) REG_LGY_PAD_SEL = G3_MASK;
    return true;
}

#if WIRELESS_LOG
// The game gets an error if we don't answer for too long, so the log shows when this happens.
#define PAUSE_MS         (20u)
#define LOOP_PAUSE_MS    (80u)
#define STATE_MS         (60u)
static u32 g_lastSend = 0; // Ticks of the last linkSendPacket().
extern u8 g_wifiCode[];
extern u8 g_wifiCodeEnd[];

static u32 inUnits(u32 ms)
{
    ms /= 4;
    return (ms > 0xFF ? 0xFF : ms);
}

static void noteCallers(u32 now, const vu32 *sp)
{
    // Return addresses on the stack.
    u32 found = 0;
    for(u32 i = 0; i < 40 && found < 6; i++)
    {
        const u32 offset = sp[i] - (u32)g_wifiCode;
        if(offset >= (u32)(g_wifiCodeEnd - g_wifiCode)) continue;
        rfuNote(&g_tunnel.rfu, now, RFU_LOG_CALLERS + found++, offset>>8);
        rfuNote(&g_tunnel.rfu, now, RFU_LOG_CALLERS + found++, offset);
    }
}

// Everything about the connection to the game.
static __attribute__((noinline)) void noteState(void)
{
    const u32 now = getMs();
    const u16 vals[5] = {REG_LGY_PADCNT, REG_LGY_PAD_VAL, REG_LGY_PAD_SEL, g_tunnel.out,
                         (g_active ? 0x8000 : 0) | (g_tunnel.linked ? 0x4000 : 0) | (g_tunnel.isRfu ? 0x2000 : 0) | (g_tunnel.pos & 0xFFF)};
    for(u32 i = 0; i < 10; i++) rfuNote(&g_tunnel.rfu, now, RFU_LOG_STATE + i, vals[i / 2]>>(i % 2 != 0 ? 0 : 8));
    noteCallers(now, __builtin_frame_address(0));
}

static __attribute__((noinline)) void notePause(u32 ticks, u32 frames)
{
    G3Rfu *r = &g_tunnel.rfu;
    const u32 now = getMs();
    rfuNote(r, now, RFU_LOG_POLL, inUnits(ticks / TICKS_PER_MS));
    rfuNote(r, now, RFU_LOG_FRAMES, frames);
    noteCallers(now, __builtin_frame_address(0));
}

static void checkPause(void)
{
    static u32 last = 0, lastFrames = 0;
    const u32 now = (u32)svcGetSystemTick(), frames = g_hookFrames;
    if(last != 0 && now - last > PAUSE_MS * TICKS_PER_MS) notePause(now - last, frames - lastFrames);
    last = now;
    lastFrames = frames;

    if(g_lastSend != 0 && now - g_lastSend > STATE_MS * TICKS_PER_MS)
    {
        g_lastSend = 0; // Only once.
        noteState();
    }
}
#endif

void linkPoll(void)
{
    if(!g_patched) return;
#if WIRELESS_LOG
    checkPause();
#endif
    if(!step()) return;

    // Usually this is over after less than 1 ms.
    const u32 start = (u32)svcGetSystemTick();
    do
    {
        for(u32 i = 0; i < 64; i++) if(!step()) return;
    } while((u32)svcGetSystemTick() - start < SLICE_TICKS);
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
#if WIRELESS_LOG
    g_hookFrames++;
#endif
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
    if(!g_patched) return 0;

    const u32 now = getMs();
#if WIRELESS_LOG
    static u32 last = 0;
    if(last != 0 && now - last > LOOP_PAUSE_MS) rfuNote(&g_tunnel.rfu, now, RFU_LOG_LOOP, inUnits(now - last));
    last = now;
    g_lastSend = (u32)svcGetSystemTick() | 1;
#endif
    const u32 size = g3Send(&g_tunnel, now, packet);
    if(size != 0) return size;
    const u32 rfuSize = rfuSend(&g_tunnel.rfu, now, packet);
#if WIRELESS_LOG
    if(rfuSize == 0) return rfuSendLog(&g_tunnel.rfu, now, packet);
#endif
    return rfuSize;
}

void linkReceivePacket(const void *packet, u32 size)
{
    if(!g_patched) return;

    // Each ignores the packets of the other one.
    g3Receive(&g_tunnel, getMs(), packet, size);
    rfuReceive(&g_tunnel.rfu, getMs(), packet, size);
}

void linkPatchGame(void)
{
    // Other consoles see these numbers. The Wi-Fi code also uses the random ones for its keys, so don't show them directly.
    u32 hash[2] = {0, 0};
    for(u32 i = 0; i < 16; i++) hash[i % 2] = (hash[i % 2] ^ __data__.random[i]) * 0x9E3779B1u;
    g3Init(&g_tunnel, hash[0], hash[1]);
    rfuInit(&g_tunnel.rfu, hash[0], hash[1] * 0x85EBCA6Bu);

    g_patched = g3Patch(GBA_ROM, GBA_ROM_SIZE);
    if(g_patched) g_tunnel.cableOnly = g3IsCableOnly(GBA_ROM);
}

bool linkIsPatched(void)
{
    return g_patched;
}

bool linkIsActive(void)
{
    return g_active;
}

#if WIRELESS_LOG
static char *addHex(char *out, u32 val, u32 digits)
{
    while(digits-- != 0) *out++ = "0123456789ABCDEF"[val>>(digits * 4) & 0xF];
    return out;
}

void linkShowError(void)
{
    G3Rfu *r = &g_tunnel.rfu;
    if(!r->hasError) return;

    // The first line is the reason, its 2 parameters and the state of the game. Then the last commands with their
    // information and the time since the one before, oldest first. See RfuLog.
    enum { COLUMNS = 4, ROWS = RFU_LOG_SIZE / COLUMNS, WIDTH = COLUMNS * 10 };
    static char lines[1 + ROWS][WIDTH];
    for(u32 i = 0; i < sizeof(lines); i++) ((char *)lines)[i] = ' ';
    addHex(&lines[0][0], r->error[0] & 0xFFFF, 4);
    addHex(&lines[0][5], r->error[1] & 0xFFFF, 4);
    addHex(&lines[0][10], r->error[1]>>16, 4);
    addHex(&lines[0][15], r->error[0]>>16, 4);
    addHex(&lines[0][20], r->state, 1);
    addHex(&lines[0][22], r->errorTime - r->log[(r->logCount - 1) % RFU_LOG_SIZE].time, 4);
    for(u32 i = 0; i < RFU_LOG_SIZE; i++)
    {
        const RfuLog *l = &r->log[(r->logCount + i) % RFU_LOG_SIZE];
        const u32 time = (i == 0 ? 0 : (u16)(l->time - r->log[(r->logCount + i - 1) % RFU_LOG_SIZE].time));
        char *out = &lines[1 + i / COLUMNS][i % COLUMNS * 10];
        out = addHex(out, l->command, 2);
        out = addHex(out, l->info, 2);
        *out++ = '+';
        addHex(out, (time > 0xFFF ? 0xFFF : time), 3);
    }
    messageShowLines("Wireless error", lines[0], WIDTH, 1 + ROWS);
    r->hasError = false;
}
#else
void linkShowError(void)
{
}
#endif
