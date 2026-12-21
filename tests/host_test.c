// SPDX-License-Identifier: GPL-3.0-or-later
// Native test of when host.c connects, gives up and waits for the game again. extract.py takes the functions out of host.c.
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "types.h"
#include "platform.h"
DswShared g_shared;
static u32 dswFrame = 1000, runs;
enum { WAITING, CONNECTING, RUNNING, OFF, IDLE };
static struct { u32 state, lastRun, connectFrames; } g_hostStatus;
static bool g_worked;
static u32 g_startFailures;
static u32 g_lostFailures;
static void run(u32 lines) { (void)lines; runs++; }
static volatile bool g_coreRuns;
#include "host.inc"
#include "host2.inc"
int main(void)
{
	// Connects while the game uses Nintendo WFC.
	g_hostStatus.state = CONNECTING; g_shared.netWanted = 1; g_startFailures = 0;
	connect(); assert(g_hostStatus.state == CONNECTING && runs == 1 && !g_coreRuns);
	g_shared.connected = 1; connect(); assert(g_hostStatus.state == RUNNING && g_worked && g_hostStatus.lastRun == dswFrame);

	// Lost and found again.
	g_shared.connected = 0; lostConnection(); assert(g_hostStatus.state == CONNECTING && g_lostFailures == 0);
	g_shared.failures = 3; connect(); assert(g_hostStatus.state == CONNECTING);
	g_shared.connected = 1; connect(); assert(g_hostStatus.state == RUNNING);

	// Gives up after some tries, and only waits for the next time the game asks.
	g_shared.connected = 0; lostConnection(); g_shared.failures += RECONNECT_TRIES; connect();
	assert(g_hostStatus.state == IDLE && g_shared.offline == 1 && g_shared.netWanted == 0);

	// A new session that never connects: Two failures of this session, not of all of them.
	g_hostStatus.state = CONNECTING; g_worked = false; g_shared.offline = 0; g_startFailures = g_shared.failures;
	g_hostStatus.connectFrames = 0; connect(); assert(g_hostStatus.state == CONNECTING);
	g_shared.failures += 2; connect(); assert(g_hostStatus.state == IDLE && g_shared.offline == 1);

	// The same if it takes too long.
	g_hostStatus.state = CONNECTING; g_shared.offline = 0; g_startFailures = g_shared.failures; g_hostStatus.connectFrames = 0;
	for(u32 i = 0; i < CONNECT_FRAMES - 1; i++) connect();
	assert(g_hostStatus.state == CONNECTING);
	connect(); assert(g_hostStatus.state == IDLE && g_shared.offline == 1);
	puts("Host test OK");
}
