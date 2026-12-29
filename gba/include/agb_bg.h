// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Jake Sillick
#pragma once

#include "types.h"

// Variables of AgbBg. See GbwHeader in include/gba_wifi.h
typedef struct
{
    u32 held;
    u32 down;
    u32 up;
} PadState;

typedef struct
{
    u32 unk[4];
    vu8 signaled;
} Event;
static_assert(sizeof(Event) == 20, "Error: Event has the wrong size!");

#define STATE_HOME_DIALOG  (2u)

// The notice is open when a game starts. Closes after some time or by touching the screen, which also opens it again.
#define NOTICE_CLOSED      (12u)

typedef struct
{
    PadState *pad;   // Buttons of the console. Used for the dialog that the HOME button opens.
    const vu8 *state;
    Event *events;   // HOME button pressed, power button pressed. Set by a system notification.
    const vu8 *noticeState; // Information about sleep mode on the bottom screen.
} AgbBgVars;

extern const AgbBgVars g_agbBg;
