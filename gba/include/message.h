// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Jake Sillick
#pragma once

#include "types.h"

// Shows 2 lines of text on the bottom screen for a few seconds as soon as it is empty.
// Must only be called by our own thread.
void messageShow(const char *title, const char *text);
