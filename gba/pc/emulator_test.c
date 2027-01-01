// SPDX-License-Identifier: GPL-3.0-or-later
// Runs two patched games in mGBA. The code for the ARM11 connects them, with a simulated network in between.
// Usage: emulator_test <game 1> <game 2> [loss in %] [delay in ms] [screenshot prefix] [script] [save 1] [save 2]
//
// The script plays instead of the automatic test, for example for the Union Room. One line per action, sorted by time:
//   <frame> press <1, 2 or 12> <buttons, like in KEYINPUT but 1 = pressed> <number of frames>
//   <frame> shot
//   <frame> end
// The saves are not changed.
//
// In the emulator the other processor answers immediately. On a 3DS it doesn't, which these environment variables simulate:
//   LATENCY: Cycles of the GBA for each answer (16.78 per us).
//   PAUSE, PAUSE_EVERY: How long it doesn't answer at all and how often that happens, in us.
//   STALL, STALL_EVERY: The same for the network, in ms. All packets of this time arrive late.
// At the end it prints how long the sound interrupt had to wait.
//
// With real games it starts the link test screen that is still in all of them. That uses the same code as a trade: Both
// games exchange the data of the players and then a big block from each side. With fake_game.gba it compares all received commands.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mgba/core/core.h>
#include <mgba/core/config.h>
#include <mgba/core/log.h>
#include <mgba/internal/gba/gba.h>
#include <mgba/internal/gba/io.h>
#include <mgba-util/vfs.h>
#include "../include/gen3_tunnel.h"
#include "../include/gen3_patch.h"

#define ROM_SIZE   (0x2000000u)
#define BUTTON_A   (1u)
#define BUTTON_B   (2u)
#define BOOT_FRAMES (300u)
#define FRAME_CYCLES (280896u)

typedef struct
{
	const char *code;
	uint32_t main;         // gMain
	uint32_t testScreen[2];// LinkTestScreen() in revision 0 and 1.
	uint32_t players, playerSize; // gLinkPlayers
	uint32_t gotPlayers;   // gReceivedRemoteLinkPlayers
	uint32_t error;        // gLinkErrorOccurred
	uint32_t status;       // gLinkStatus
} Symbols;

static const Symbols g_symbols[] =
{
	{"AXV", 0x03001770, {0x080071A4, 0x080071A4}, 0x03002970, 0x1C, 0x03002FA4, 0x0300295C, 0x03002A60},
	{"AXP", 0x03001770, {0x080071A4, 0x080071A4}, 0x03002970, 0x1C, 0x03002FA4, 0x0300295C, 0x03002A60},
	{"BPR", 0x030030F0, {0x08009640, 0x08009654}, 0x0202273C, 0x1C, 0x03003F64, 0x03003EAC, 0x03003F20},
	{"BPG", 0x030030F0, {0x08009640, 0x08009654}, 0x0202273C, 0x1C, 0x03003F64, 0x03003EAC, 0x03003F20},
	{"BPE", 0x030022C0, {0x08009570, 0x08009570}, 0x020229E8, 0x1C, 0x03003124, 0x0300306C, 0x030030E0}
};

typedef struct
{
	struct mKeyCallback cb; // Must be first.
	struct mCore *core;
	struct GBA *gba;
	const Symbols *sym;
	uint32_t testScreen;
	G3Tunnel tunnel;
	uint16_t buttons, last;
	uint64_t stepTime;
	uint64_t soundTime;     // When the interrupt for the sound was requested or 0.
	uint32_t soundMax, soundLate;
	mColor video[240 * 160];
	uint8_t *rom;
	char title[13];
} Console;

typedef struct { uint32_t time, size; union { G3Packet cable; RfuPacket rfu; } p; } Flying;

static Console g_con[2];
static Flying g_net[2][256];
static uint32_t g_num[2], g_now, g_loss, g_delay;
static uint32_t g_latency, g_pause, g_pauseEvery, g_stall, g_stallEvery;

static uint32_t getNumber(const char *const name)
{
	const char *const val = getenv(name);
	return (val != NULL ? atoi(val) : 0);
}

// The answer arrives one read late, like from another processor.
static uint16_t readKeys(struct mKeyCallback *const cb)
{
	Console *const c = (Console*)cb;
	const uint16_t pressed = c->last;
	const uint64_t time = mTimingGlobalTime(&c->gba->timing);
	if(time - c->stepTime < g_latency) return pressed;
	if(g_pauseEvery != 0 && (time + (c - g_con) * 30000) % (g_pauseEvery * 16) < g_pause * 16) return pressed;
	c->stepTime = time;
	uint32_t out = 0;
	c->last = g3Step(&c->tunnel, c->gba->memory.io[GBA_REG_KEYCNT>>1], &out) ? out : c->buttons;
	return pressed;
}

static void noLog(struct mLogger *l, int c, enum mLogLevel level, const char *f, va_list a)
{
	(void)l; (void)c; (void)level; (void)f; (void)a;
}

static bool loadSave(Console *const c, const char *const path)
{
	static uint8_t save[2][0x20010];
	uint8_t *const data = save[c - g_con];
	FILE *const f = fopen(path, "rb");
	if(f == NULL) return false;
	const size_t size = fread(data, 1, sizeof(save[0]), f);
	fclose(f);
	return size != 0 && c->core->loadSave(c->core, VFileMemChunk(data, size));
}

static bool load(Console *const c, const char *const path, const char *const save)
{
	c->rom = malloc(ROM_SIZE);
	memset(c->rom, 0xFF, ROM_SIZE);
	FILE *const f = fopen(path, "rb");
	if(f == NULL || fread(c->rom, 1, ROM_SIZE, f) < 0x200) return false;
	fclose(f);
	memcpy(c->title, c->rom + 0xA0, 12);
	const uint32_t revision = c->rom[0xBC];

	for(unsigned i = 0; i < sizeof(g_symbols) / sizeof(g_symbols[0]); i++)
		if(memcmp(c->rom + 0xAC, g_symbols[i].code, 3) == 0) c->sym = &g_symbols[i];
	if(memcmp(c->title, "FAKE", 4) == 0) c->sym = NULL;
	else if(c->sym == NULL) return false;
	else c->testScreen = c->sym->testScreen[revision != 0];
	if(!g3Patch(c->rom, ROM_SIZE)) { printf("%s: Can't patch it.\n", path); return false; }

	struct VFile *const vf = VFileFromMemory(c->rom, ROM_SIZE);
	c->core = mCoreFindVF(vf);
	if(c->core == NULL || !c->core->init(c->core)) return false;
	mCoreInitConfig(c->core, NULL);
	c->core->setVideoBuffer(c->core, c->video, 240);
	if(!c->core->loadROM(c->core, vf)) return false;
	if(save != NULL && !loadSave(c, save)) { printf("%s: Can't load it.\n", save); return false; }
	c->core->reset(c->core);
	c->gba = c->core->board;
	c->cb.readKeys = readKeys;
	c->cb.requireOpposingDirections = true;
	c->gba->keyCallback = &c->cb;
	return true;
}

static void network(void)
{
	const uint32_t stall = (g_stallEvery != 0 && g_now % g_stallEvery < g_stall ? g_stall - g_now % g_stallEvery : 0);
	for(int i = 0; i < 2; i++)
	{
		Flying new = {.time = g_now + stall + g_delay + (g_delay ? rand() % g_delay : 0)};
		new.size = g3Send(&g_con[i].tunnel, g_now, &new.p.cable);
		if(new.size == 0) new.size = rfuSend(&g_con[i].tunnel.rfu, g_now, &new.p.rfu);
		if(new.size != 0 && (uint32_t)(rand() % 100) >= g_loss && g_num[i] < 256) g_net[i][g_num[i]++] = new;
		for(uint32_t j = 0; j < g_num[i];)
		{
			if(g_net[i][j].time > g_now) { j++; continue; }
			const Flying f = g_net[i][j];
			g_net[i][j] = g_net[i][--g_num[i]];
			g3Receive(&g_con[i ^ 1].tunnel, g_now, &f.p.cable, f.size);
			rfuReceive(&g_con[i ^ 1].tunnel.rfu, g_now, &f.p.rfu, f.size);
		}
	}
}

static uint32_t read8(const Console *const c, const uint32_t a) { return c->core->rawRead8(c->core, a, -1); }
static uint32_t read32(const Console *const c, const uint32_t a) { return c->core->rawRead32(c->core, a, -1); }

// The test screen sends this much from here if B is pressed.
#define BLOCK_ADDR  (0x02004000u)
#define BLOCK_SIZE  (0x2004u)

static uint32_t pattern(const int sender, const uint32_t i) { return (i + 1) * 0x9E3779B1u ^ (sender ? 0x5A5AC3C3u : 0); }

static void prepareBlock(const int sender)
{
	for(uint32_t i = 0; i < BLOCK_SIZE; i += 4) g_con[sender].core->rawWrite32(g_con[sender].core, BLOCK_ADDR + i, -1, pattern(sender, i));
}

// Returns where the whole block of the sender arrived or 0.
static uint32_t findBlock(const Console *const c, const int sender)
{
	for(uint32_t a = 0x02000000; a + BLOCK_SIZE <= 0x02040000; a += 4)
	{
		if(a == BLOCK_ADDR) continue;
		uint32_t i = 0;
		while(i < BLOCK_SIZE && read32(c, a + i) == pattern(sender, i)) i += 4;
		if(i == BLOCK_SIZE) return a;
	}
	return 0;
}

static void screenshots(const char *const prefix, const uint32_t frame)
{
	for(int i = 0; i < 2 && prefix != NULL; i++)
	{
		char path[256];
		if(frame == 0) snprintf(path, sizeof(path), "%s%d.ppm", prefix, i + 1);
		else           snprintf(path, sizeof(path), "%s%05u-%d.ppm", prefix, frame, i + 1);
		FILE *const f = fopen(path, "wb");
		if(f == NULL) continue;
		fprintf(f, "P6 240 160 255\n");
		for(int j = 0; j < 240 * 160; j++) fwrite(&g_con[i].video[j], 1, 3, f);
		fclose(f);
	}
}

// Both processors run 1 ms at a time, so they can wait for each other.
static void checkSound(Console *const c)
{
	const bool wait = (c->gba->memory.io[GBA_REG_IF >> 1] & 4) != 0 && c->gba->memory.io[GBA_REG_IE>>1] != 0;
	const uint64_t time = mTimingGlobalTime(&c->gba->timing);
	if(wait == (c->soundTime != 0)) return;
	if(!wait)
	{
		const uint32_t late = (time - c->soundTime) / 16;
		if(late > c->soundMax) c->soundMax = late;
		if(late > 200) c->soundLate++;
	}
	c->soundTime = (wait ? time : 0);
}

static void printSound(void)
{
	for(int i = 0; i < 2; i++)
	{
		const G3Rfu *const r = &g_con[i].tunnel.rfu;
		if(r->errorTime == 0) continue;
		printf("Console %d: communication error %04X %04X %04X, state %04X. Last commands:\n", i + 1, r->error[0] & 0xFFFF, r->error[1] & 0xFFFF,
		       r->error[1]>>16, r->error[0]>>16);
		for(uint32_t j = 0; j < RFU_LOG_SIZE; j++)
		{
			const RfuLog *const l = &r->log[(r->logCount + j) % RFU_LOG_SIZE];
			printf("%5u %02X %02X%s", l->time, l->command, l->info, j % 8 == 7 ? "\n" : "   ");
		}
	}
	for(int i = 0; i < 2; i++) printf("Console %d: sound interrupt up to %u us late, %u times more than 200 us\n", i + 1, g_con[i].soundMax, g_con[i].soundLate);
}

static void runFrame(const uint32_t frame)
{
	for(uint32_t ms = 0; ms < 17; ms++)
	{
		const uint64_t end = (uint64_t)frame * FRAME_CYCLES + (ms + 1) * FRAME_CYCLES / 17;
		for(int i = 0; i < 2; i++) while(mTimingGlobalTime(&g_con[i].gba->timing) < end)
		{
			g_con[i].core->step(g_con[i].core);
			checkSound(&g_con[i]);
		}
		g_now++;
		network();
	}
}

static int runScript(const char *const path, const char *const shots)
{
	FILE *const f = fopen(path, "r");
	if(f == NULL) { printf("%s: Can't open it.\n", path); return 2; }
	uint32_t release[2] = {0, 0}, frame = 0, next;
	char line[128], action[16];
	while(fgets(line, sizeof(line), f) != NULL)
	{
		if(sscanf(line, "%u %15s", &next, action) != 2) continue;
		for(; frame < next; frame++)
		{
			for(int i = 0; i < 2; i++) if(frame == release[i]) g_con[i].buttons = 0;
			runFrame(frame);
		}
		uint32_t consoles, buttons, frames;
		if(strcmp(action, "shot") == 0)
		{
			screenshots(shots, frame);
			for(int i = 0; i < 2; i++)
			{
				const G3Rfu *const r = &g_con[i].tunnel.rfu;
				printf("Frame %u, console %d: adapter state %u, data %u/%u, commands %u\n", frame, i + 1, r->state, r->seq, r->received, g_con[i].tunnel.state);
			}
		}
		else if(strcmp(action, "end") == 0) break;
		else if(strcmp(action, "press") == 0 && sscanf(line, "%*u %*s %u %x %u", &consoles, &buttons, &frames) == 3)
		{
			for(int i = 0; i < 2; i++) if(consoles == 12 || consoles == (uint32_t)i + 1)
			{
				g_con[i].buttons = (uint16_t)buttons;
				release[i] = frame + frames;
			}
		}
		else { printf("Unknown: %s", line); fclose(f); return 2; }
	}
	fclose(f);
	return 0;
}

// See fake_game/rfu.c. The first console is the parent.
static int runFakeRfu(void)
{
	uint32_t data[2][8] = {{0}};
	uint32_t frame = 0;
	for(; frame < 60 * 60 && !(data[0][1] == 100 && data[1][1] == 100); frame++)
	{
		if(frame == 10) for(int i = 0; i < 2; i++) g_con[i].core->rawWrite32(g_con[i].core, 0x2000000, -1, 1 + i);
		runFrame(frame);
		for(int i = 0; i < 2; i++) for(uint32_t j = 0; j < 8; j++) data[i][j] = read32(&g_con[i], 0x2000000 + j * 4);
	}
	const G3Rfu *const parent = &g_con[0].tunnel.rfu;
	bool good = parent->hasError && parent->error[0] == 0x00F0 && parent->error[1] == 0x07010026;
	for(int i = 0; i < 2; i++)
	{
		printf("Console %d: step %u, sent %u, received %u, errors %X\n", i + 1, data[i][1], data[i][2], data[i][3], data[i][4]);
		good = good && data[i][1] == 100 && data[i][2] == 600 && data[i][3] == 600 && data[i][4] == 0;
	}
	printf("Wireless Adapter, loss %u%%, delay %u ms: %u frames: %s\n", g_loss, g_delay, frame, good ? "OK" : "FAILED");
	return !good;
}

static bool checkFake(void)
{
	const uint32_t num = read32(&g_con[0], 0x2000008);
	bool good = num == read32(&g_con[1], 0x2000008) && num >= 600;
	uint32_t seen[2] = {0, 0};
	for(uint32_t i = 0; i < num * 32 && good; i += 4) good = read32(&g_con[0], 0x2000014 + i) == read32(&g_con[1], 0x2000014 + i);
	for(uint32_t i = 0; i < num && good; i++) for(int p = 0; p < 2; p++)
	{
		const uint32_t cmd = read32(&g_con[0], 0x2000014 + i * 32 + p * 16);
		if(cmd == 0) continue;
		if((cmd & 0xFFFF) != (0x1000u | p) || cmd>>16 != seen[p]++) good = false;
	}
	printf("%u pairs, commands %u and %u, player %u and %u, status %X %X\n", num, seen[0], seen[1],
	       read32(&g_con[0], 0x200000C), read32(&g_con[1], 0x200000C), read32(&g_con[0], 0x2000004), read32(&g_con[1], 0x2000004));
	return good && seen[0] == 600 && seen[1] == 600;
}

int main(int argc, char **argv)
{
	if(argc < 3) return 2;
	g_loss  = argc > 3 ? atoi(argv[3]) : 0;
	g_delay = argc > 4 ? atoi(argv[4]) : 2;
	const char *const shots = argc > 5 ? argv[5] : NULL;
	g_latency    = getNumber("LATENCY");
	g_pause      = getNumber("PAUSE");
	g_pauseEvery = getNumber("PAUSE_EVERY");
	g_stall      = getNumber("STALL");
	g_stallEvery = getNumber("STALL_EVERY");
	atexit(printSound);

	static struct mLogger logger = {.log = noLog};
	mLogSetDefaultLogger(&logger);
	for(int i = 0; i < 2; i++)
	{
		if(!load(&g_con[i], argv[1 + i], argc > 7 + i ? argv[7 + i] : NULL)) { printf("%s: Can't load it.\n", argv[1 + i]); return 2; }
		g3Init(&g_con[i].tunnel, 1000 - i, 5 + i); // The second one is the master.
		rfuInit(&g_con[i].tunnel.rfu, 1000 - i, 0x12340005u + i * 0x10001u);
		g_con[i].tunnel.cableOnly = g3IsCableOnly(g_con[i].rom);
	}
	if(memcmp(g_con[0].title, "FAKE RFU", 8) == 0) return runFakeRfu();
	if(argc > 6) return runScript(argv[6], shots);
	const bool fake = g_con[0].sym == NULL;

	enum { BOOT, WAIT, PLAYERS, BLOCK1, BLOCK2, END } step = BOOT;
	uint32_t stepFrame = 0;
	bool good = false;
	for(uint32_t frame = 0; frame < 60 * 60; frame++)
	{
		runFrame(frame);

		if(fake)
		{
			if(read32(&g_con[0], 0x2000000) > 240 && read32(&g_con[1], 0x2000000) > 240) { good = checkFake(); break; }
			continue;
		}

		uint32_t status[2], players = 0, errors = 0;
		for(int i = 0; i < 2; i++)
		{
			const Symbols *const s = g_con[i].sym;
			status[i] = read32(&g_con[i], s->status);
			players += read8(&g_con[i], s->gotPlayers) != 0;
			errors  += step != BOOT && read8(&g_con[i], s->error) != 0;
			g_con[i].buttons = 0;
		}

		const uint32_t frames = frame - stepFrame;
		int next = step;
		switch(step)
		{
			case BOOT:
				if(frames < BOOT_FRAMES) break;
				for(int i = 0; i < 2; i++) g_con[i].core->rawWrite32(g_con[i].core, g_con[i].sym->main + 4, -1, g_con[i].testScreen | 1);
				next = WAIT;
				break;
			case WAIT: // Press A on the master.
				if(frames > 60) for(int i = 0; i < 2; i++) if((status[i] & 0x20) && (status[i]>>2 & 7) == 2 && frames % 20 < 2) g_con[i].buttons = BUTTON_A;
				if((status[0] & 0x40) && (status[1] & 0x40)) next = PLAYERS;
				break;
			case PLAYERS:
				if(players == 2) next = BLOCK1;
				break;
			case BLOCK1: // Hold B to send it, one after the other. Takes about 600 frames.
			case BLOCK2:
			{
				const int sender = step - BLOCK1;
				if(frames == 29) prepareBlock(sender);
				if(frames > 30 && frames < 34) g_con[sender].buttons = BUTTON_B;
				if(frames < 600 || frames % 30 != 0) break;
				const uint32_t own = findBlock(&g_con[sender], sender), other = findBlock(&g_con[sender ^ 1], sender);
				if(own == 0 || other == 0) break;
				printf("Block of console %d arrived at %08X and %08X\n", sender + 1, own, other);
				next = step + 1;
				break;
			}
			default:
				break;
		}
		if(next != (int)step)
		{
			printf("Frame %u: step %d done, status %X %X\n", frame, step, status[0], status[1]);
			step = next;
			stepFrame = frame;
		}
		if(errors != 0) { printf("Frame %u: Link error, status %X %X\n", frame, status[0], status[1]); break; }
		if(step == END) { good = true; break; }
	}
	if(!fake)
	{
		for(uint32_t i = 0; i < 2 * g_con[0].sym->playerSize; i += 4)
		{
			const uint32_t a = read32(&g_con[0], g_con[0].sym->players + i), b = read32(&g_con[1], g_con[1].sym->players + i);
			printf("%08X %08X%s", a, b, i % 12 == 8 ? "\n" : "   ");
			if(a != b) printf("(different) ");
		}
		printf("\n");
	}
	screenshots(shots, 0);
	printf("%s + %s, loss %u%%, delay %u ms: %s\n", g_con[0].title, g_con[1].title, g_loss, g_delay, good ? "OK" : "FAILED");
	return !good;
}
