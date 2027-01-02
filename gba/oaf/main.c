// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Jake Sillick

/*
    Connects the Pokemon games with another console in open_agb_firm, see include/gba_wifi_oaf.h. This replaces
    ../source/main.c. We have core 1 for ourselves, so there are no threads and system calls.
*/

#include "types.h"
#include "svc.h"
#include "mem_map.h"
#include "message.h"
#include "game_link.h"
#include "gen3_patch.h"
#include "gba_host.h"
#include "gba_wifi.h"
#include "gba_wifi_oaf.h"
#include "wifi/ar6k_sdio.h"

#define REG_LGY_PAD_SEL  (*(vu16 *)(IO_COMMON_BASE + 0x41110))
#define REG_LGY_PAD_VAL  (*(vu16 *)(IO_COMMON_BASE + 0x41112))

#define RUN_US           (10000u)
#define CLIENT_OFFSET    (G3_CLIENT_ADDR - 0x08000000u)
#define CLIENT_ROOM      (0x2000000u - CLIENT_OFFSET)

static_assert(TICKS_PER_MS == GWO_TICKS_PER_MS && GBW_MAX_FIRMWARE_SIZE == GWO_MAX_FIRMWARE_SIZE, "Error: Keep these the same!");
static_assert(GBA_ERR_NO_CONFIG == GWO_ERR_NO_CONFIG && GBA_ERR_NO_FIRMWARE == GWO_ERR_NO_FIRMWARE, "Error: Keep these the same!");

const GbaApi *startC(const GbaHost *host); // ../wifi/main.c

GbwData __data__; // For game_link.c. Only the random numbers.
static GwoHost g_gwoHost;
static GwoState g_gwoState;
static const GbaApi *g_wifi;
static u32 g_lastPad;

u64 svcGetSystemTick(void)
{
    static u32 last = 0, high = 0;
    const u32 now = g_gwoHost.getTicks();
    if(now < last) high++;
    last = now;
    return (u64)high<<32 | now;
}

#if WIRELESS_LOG
// linkShowError() also starts the log again. The reason is in the packets of the log.
void messageShowLines(const char *title, const char *lines, u32 lineSize, u32 count)
{
    (void)title; (void)lines; (void)lineSize; (void)count;
}
#endif

static void writePad(u32 pad)
{
    REG_LGY_PAD_VAL = (u16)pad;
    REG_LGY_PAD_SEL = (u16)(pad>>16);
    g_lastPad = pad;
}

// The game gets the player's buttons again as soon as an exchange is over: game_link.c restores the ones before it.
static void pollAll(void)
{
    linkPoll();
    if(linkIsActive()) return;
    const u32 pad = *g_gwoHost.pad;
    if(pad != g_lastPad) writePad(pad);
}

static u32 getTicks(void)
{
    pollAll(); // The Wi-Fi code calls this all the time while it waits.
    return (u32)svcGetSystemTick();
}

// open_agb_firm fills the space behind the game with what an empty bus returns: the lower 16 bits of address / 2.
static u32 openBus(u32 offset)
{
    const u32 low = offset>>1 & 0xFFFFu;
    return low | (low + 1)<<16;
}

static uint32_t patch(void)
{
    vu32 *const area = (vu32 *)(GBA_ROM + CLIENT_OFFSET);
    u32 i = 0;
    while(i < CLIENT_ROOM && area[i / 4] == openBus(CLIENT_OFFSET + i)) i += 4;
    const bool isEmpty = i == CLIENT_ROOM;

    // g3Patch() only uses it if it's empty like in AGB_FIRM.
    if(isEmpty) for(i = 0; i < CLIENT_ROOM; i += 4) area[i / 4] = 0xFFFFFFFFu;
    linkPatchGame();
    if(isEmpty && !linkIsPatched()) for(i = 0; i < CLIENT_ROOM; i += 4) area[i / 4] = openBus(CLIENT_OFFSET + i);

    return linkIsPatched();
}

static void begin(const DswNetwork *networks, const uint8_t *firmware, uint32_t firmwareSize)
{
    GbaHost host = {.ioBase = IO_COMMON_BASE, .getTicks = getTicks, .ticksPerMs = TICKS_PER_MS,
                    .networks = networks, .firmware = firmware, .firmwareSize = firmwareSize,
                    .peerSend = linkSendPacket, .peerReceive = linkReceivePacket};
    for(u32 i = 0; i < 16; i++) host.random[i] = __data__.random[i];
    for(u32 i = 0; i < 4; i++) host.wantedIp[i] = g_gwoHost.wantedIp[i];

    writePad(*g_gwoHost.pad);
    g_wifi = startC(&host);
}

static void poll(void)
{
    g_wifi->run(RUN_US);

    const GbaState *const s = g_wifi->state;
    for(u32 i = 0; i < 4; i++) g_gwoState.ip[i] = s->ip[i];
    g_gwoState.error     = s->error;
    g_gwoState.errorStep = s->errorStep;
    g_gwoState.failures  = s->failures;
    g_gwoState.stopped   = s->stopped;
    g_gwoState.connected = s->connected;
    g_gwoState.pressed   = s->pressed;
    g_gwoState.power     = s->power;
    linkShowError();

    // Most of the time should be for the game.
    const u32 start = (u32)svcGetSystemTick();
    do
    {
        for(u32 i = 0; i < 64; i++) pollAll();
    } while((u32)svcGetSystemTick() - start < TICKS_PER_MS);
}

static void stop(void)
{
    AR6K_powerOff();
    writePad(*g_gwoHost.pad);
    g_gwoState.connected = 0;
    g_gwoState.pressed   = 0;
    g_gwoState.stopped   = 1;
}

// Called by start.s.
const GwoApi *gwoStart(const GwoHost *host)
{
    g_gwoHost = *host;
    for(u32 i = 0; i < 16; i++) __data__.random[i] = host->random[i];

    static const GwoApi api = {patch, begin, poll, stop, &g_gwoState};
    return &api;
}
