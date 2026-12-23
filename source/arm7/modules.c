// SPDX-License-Identifier: GPL-3.0-or-later
// The option files that a loader put into their slots below the core (see ds_wifi_module.h).
#include <string.h>
#include "modules.h"
#include "ds_wifi_module.h"

extern char __run_start__[];

static DswModule *g_modules[DSW_MODULE_COUNT];

void modulesInit(DswShared *shared)
{
	for(uint32_t i = 0; i < DSW_MODULE_COUNT; i++)
	{
		DswModule *const module = (DswModule*)DSW_MODULE_SLOT((uint32_t)__run_start__, i);
		g_modules[i] = NULL;
		if(!dswModuleReady(module, (uint32_t)__run_start__, i)) continue;
		memset((char*)module + module->fileSize, 0, module->endAddr - module->startAddr - module->fileSize);
		module->init(shared);
		g_modules[i] = module;
	}
}

void modulesRun(void)
{
	for(uint32_t i = 0; i < DSW_MODULE_COUNT; i++)
		if(g_modules[i] != NULL) g_modules[i]->run();
}
