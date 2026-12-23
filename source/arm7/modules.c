// SPDX-License-Identifier: GPL-3.0-or-later
// The option files that a loader put into their slots below the core (see ds_wifi_module.h).
#include <string.h>
#include "modules.h"
#include "ds_wifi_module.h"
#include "platform.h"
#include "wifi/ar6k_htc.h"
#include "wifi/ar6k_wmi.h"
#include "wifi/net.h"

extern char __run_start__[];

static DswModule *g_modules[DSW_MODULE_COUNT];
static struct
{
	u16 port;
	DswUdpFunc func;
} g_listeners[DSW_MODULE_COUNT];

static const u8* getIp(void)
{
	return netGetIp();
}

static const u8* getMac(void)
{
	return netGetIp() != NULL ? AR6K_wmiGetMac() : NULL;
}

// Never waits: for the credits the driver would have to receive in the middle of a receive (modulesUdp()).
static u32 udpSend(const u8 dst[4], const u16 port, const void *const data, const u32 size)
{
	if(!AR6K_htcCanSend()) return 0;
	return netSendUdp(dst, port, data, size) ? 1 : 0;
}

static u32 g_initializing; // The module that init() is called for.

static void udpListen(const u16 port, const DswUdpFunc func)
{
	g_listeners[g_initializing].port = port;
	g_listeners[g_initializing].func = func;
}

static const DswServices g_services = {getIp, getMac, udpSend, udpListen, getMs, NET_MAX_UDP};

void modulesInit(DswShared *shared)
{
	for(uint32_t i = 0; i < DSW_MODULE_COUNT; i++)
	{
		DswModule *const module = (DswModule*)DSW_MODULE_SLOT((uint32_t)__run_start__, i);
		g_modules[i] = NULL;
		g_listeners[i].func = NULL;
		if(!dswModuleReady(module, (uint32_t)__run_start__, i)) continue;
		memset((char*)module + module->fileSize, 0, module->endAddr - module->startAddr - module->fileSize);
		g_initializing = i;
		module->init(shared, &g_services);
		g_modules[i] = module;
	}
}

void modulesRun(void)
{
	for(uint32_t i = 0; i < DSW_MODULE_COUNT; i++)
		if(g_modules[i] != NULL) g_modules[i]->run();
}

void modulesUdp(const u16 port, const u8 srcIp[4], const u16 srcPort, const u8 *const data, const u32 size)
{
	if(srcPort != port) return; // Ours always send from the same port.
	for(uint32_t i = 0; i < DSW_MODULE_COUNT; i++)
		if(g_listeners[i].func != NULL && g_listeners[i].port == port) g_listeners[i].func(srcIp, data, size);
}
