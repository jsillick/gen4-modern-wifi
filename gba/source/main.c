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

/*
    Remote input for GBA games in AGB_FIRM.

    This runs inside of AgbBg, the only process on the Arm11 side of AGB_FIRM. Luma's Arm9 code adds it to AgbBg
    and hooks the function that sets the GBA button override registers once per frame.
    Everything about WiFi is in a separate program, see gba/wifi. It runs in our own low priority thread
    together with the link cable for some games (see game_link.h).
*/

#include "types.h"
#include "svc.h"
#include "agb_bg.h"
#include "mem_map.h"
#include "message.h"
#include "game_link.h"
#include "gba_host.h"
#include "gba_wifi.h"
#include "wifi_code.h"
#include "radio_link.h"

#define RUN_US           (10000u)
#define UPDATE_NS        (1000000ll)
#define CONNECT_NS       (1000000ll)

// Values for GbaState.error.
#define ERR_NOT_FOUND    (9u)
#define ERR_SECURITY     (10u)

static alignas(8) u8 threadStack[0x1000]; // The Wi-Fi code has its own.

// Written by our thread and read by the hook. The hook resets the last 2.
static vu16 remotePressed = 0;
static vu8 remoteHome = 0;
static vu8 remotePower = 0;

extern const vu32 g_remoteInput; // Filled in by Luma. See start.s
extern const GbwData __data__;   // Same.
extern const u8 g_wifiCode[];    // See wifi.s

#ifdef DS_RADIO_TEST
void radioTestMain(void *arg); // See gba/radio/test.c
vu32 g_testFrames = 0;
#endif

static u32 getTicks(void)
{
    linkPoll(); // The Wi-Fi code calls this all the time while it waits.
    return (u32)svcGetSystemTick();
}

const GbaApi *startWifiCode(bool dsRadio)
{
    GbaHost host = {.ioBase = IO_COMMON_BASE, .getTicks = getTicks, .ticksPerMs = TICKS_PER_MS,
                    .networks = __data__.networks, .firmware = __data__.firmware, .firmwareSize = __data__.firmwareSize,
                    .peerSend = linkSendPacket, .peerReceive = linkReceivePacket,
                    .dsRadio = dsRadio};
    for(u32 i = 0; i < 16; i++) host.random[i] = __data__.random[i];

    const GbaStartFunc start = (GbaStartFunc)(uintptr_t)g_wifiCode;
    return start(&host);
}

static void showConnected(const GbaState *s)
{
    char text[16];
    char *out = text;
    for(u32 i = 0; i < 4; i++)
    {
        const u32 num = s->ip[i];
        if(i != 0) *out++ = '.';
        if(num >= 100) *out++ = '0' + num / 100;
        if(num >= 10) *out++ = '0' + num / 10 % 10;
        *out++ = '0' + num % 10;
    }
    *out = '\0';

    messageShow(linkIsPatched() ? "Wi-Fi link ready" : "Wi-Fi connected", text);
}

static void showFailed(u32 error)
{
    const char *text;
    switch(error)
    {
        case GBA_ERR_NO_CONFIG:  text = "No WPA network saved"; break;
        case GBA_ERR_NO_FIRMWARE: text = "No Wi-Fi firmware"; break;
        case ERR_SECURITY:       text = "Needs WPA or WPA2"; break;
        case ERR_NOT_FOUND:      text = "Network not found"; break;
        default:                 text = "Trying again...";
    }

    messageShow("Wi-Fi failed", text);
}

static void threadMain(void *arg)
{
    linkThreadStart(arg);
    // Remote input needs a network. Without it the consoles talk directly to each other.
    if(g_remoteInput == 0) radioLinkMain();

    const GbaApi *api = startWifiCode(false);
    const GbaState *s = api->state;
    bool connected = false, failed = false;
    u32 failures = 0, home = 0, power = 0;
    while(true)
    {
        api->run(RUN_US);

        // It turns WiFi off, releases all buttons and tries again on errors.
        if(g_remoteInput != 0)
        {
            remotePressed = s->pressed & 0x3FFu;
            if(s->home != home) remoteHome = 1;
            if(s->power != power) remotePower = 1;
            home  = s->home;
            power = s->power;
        }

        const bool wasConnected = connected;
        connected = s->connected != 0;
        if(connected && !wasConnected)
        {
            failed = false;
            showConnected(s);
        }
        // Only once and not for each new try. Also not if the connection was just lost.
        else if((s->failures != failures || s->stopped) && !wasConnected && !failed)
        {
            failed = true;
            showFailed(s->error);
        }
        failures = s->failures;

        do linkWait(connected ? UPDATE_NS : CONNECT_NS); while(s->stopped); // Trying again doesn't help then.
    }
}

// Called once per frame by AgbBg just before it uses the pad state and events. Must return quickly.
// Returns the pressed buttons for the GBA.
u32 agbInputGetPressed(void)
{
#ifdef DS_RADIO_TEST
    g_testFrames++;
    linkFrame(radioTestMain, threadStack + sizeof(threadStack));
    return 0;
#endif

    // Other games don't need Wi-Fi without remote input.
    if(g_remoteInput != 0 || linkIsPatched()) linkFrame(threadMain, threadStack + sizeof(threadStack));

    static u32 lastPressed = 0, blocked = 0;
    if(remoteHome != 0)
    {
        remoteHome = 0;
        g_agbBg.events[0].signaled = 1;
    }
    if(remotePower != 0)
    {
        remotePower = 0;
        g_agbBg.events[1].signaled = 1;
    }

    // AgbBg calculates all of these from the hardware registers every frame.
    const u32 pressed = remotePressed;
    g_agbBg.pad->held |= pressed;
    g_agbBg.pad->down |= pressed & ~lastPressed;
    g_agbBg.pad->up   |= lastPressed & ~pressed;
    lastPressed = pressed;

    // Buttons pressed in the dialog must not do anything in the game, even if they are still held when it closes.
    if(*g_agbBg.state == STATE_HOME_DIALOG) blocked = pressed;
    else blocked &= pressed;

    return pressed & ~blocked;
}
