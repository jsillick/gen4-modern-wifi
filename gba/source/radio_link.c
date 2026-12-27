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
#include "message.h"
#include "game_link.h"
#include "gba_host.h"
#include "gba_wifi.h"
#include "wifi_code.h"
#include "radio_link.h"

#define CHANNEL       (7u)
#define RUN_US        (1000u)
#define PREPARE_MS    (15000u)
#define RETRY_NS      (5000000000ll)
#define UPDATE_NS     (100000ll)
#define CHECK_MS      (1000u)
#define RESEND_MS     (6u)     // An answer usually takes 2-3 ms.

static_assert(DS_RADIO_MAX_DATA >= GBA_MAX_PEER_PACKET, "Error: The packets are too big!");

extern const GbwData __data__; // Filled in by Luma.

static u32 getMs(void)
{
    return (u32)(svcGetSystemTick() / TICKS_PER_MS);
}

static void sleepUs(u32 us)
{
    const u32 start = (u32)svcGetSystemTick(), ticks = us * (TICKS_PER_MS / 1000 + 1);
    do linkPoll(); while((u32)svcGetSystemTick() - start < ticks);
}

// Our Wi-Fi code starts the Atheros chip.
static bool prepare(void)
{
    static const GbaApi *api = NULL;
    if(api == NULL) api = startWifiCode(true);

    const GbaState *s = api->state;
    const u32 start = getMs(), ready = s->dsRadioReady, failures = s->failures;
    while(s->dsRadioReady == ready && s->failures == failures && !s->stopped && getMs() - start < PREPARE_MS) api->run(RUN_US);
    return s->dsRadioReady != ready;
}

u32 radioStart(void (*step)(DsRadioStep step))
{
    const DsRadioHost host = {IO_COMMON_BASE, sleepUs, getMs, step, prepare, linkWaitWindow};
    return dsRadioStart(&host, __data__.calibration, CHANNEL);
}

void radioLinkMain(void)
{
    static u32 packet[DS_RADIO_MAX_DATA / 4];
    bool failed = false, first = true;
    linkSetResendMs(RESEND_MS);
    while(true)
    {
        if(radioStart(NULL) != DS_RADIO_OK)
        {
            if(!failed) messageShow("DS wireless failed", "Trying again...");
            failed = true;
            linkWait(RETRY_NS);
            continue;
        }
        if(first || failed) messageShow("Link ready", "DS wireless");
        first = failed = false;

        u32 lastCheck = getMs();
        while(true)
        {
            u8 from[6];
            for(u32 size; (size = dsRadioReceive(from, packet)) != 0;)
            {
                linkReceivePacket(packet, size);
                linkPoll();
            }
            if(dsRadioCanSend())
            {
                const u32 size = linkSendPacket(packet);
                if(size != 0) dsRadioSend(packet, size);
            }
            linkWait(UPDATE_NS);

            if(getMs() - lastCheck < CHECK_MS) continue;
            lastCheck = getMs();
            if(!dsRadioIsOk()) break; // For example after sleep mode.
        }
        dsRadioStop();
    }
}
