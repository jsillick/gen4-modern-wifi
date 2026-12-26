// SPDX-License-Identifier: GPL-3.0-or-later
// Controls from another device (option "remote_input", see ds_wifi_options.h). For now only a placeholder that the
// launchers load and the core runs, without doing anything.
#include "ds_wifi_module.h"

extern char __run_start__[], __run_end__[];

static DswShared *g_shared;

static void init(DswShared *shared)
{
	g_shared = shared;
}

static void run(void)
{
}

__attribute__((section(".header"), used)) const DswModule g_module = {
	.magic = DSW_MODULE_MAGIC,
	.option = DSW_OPT_REMOTE_INPUT,
	.startAddr = (uint32_t)__run_start__,
	.endAddr = (uint32_t)__run_end__,
	.init = init,
	.run = run,
};
