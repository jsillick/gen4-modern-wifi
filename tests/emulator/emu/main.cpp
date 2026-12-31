// SPDX-License-Identifier: GPL-3.0-or-later
// Runs one or two emulated consoles without a window and does what a script says. See ../README.md.
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <sstream>
#include <thread>
#include <vector>
#include "NDS.h"
#include "DSi.h"
#include "DSi_SPI_TSC.h"
#include "Args.h"
#include "NDSCart.h"
#include "SPI_Firmware.h"
#include "Platform.h"
#include "chip.h"
#include "instance.h"
#include "zeroed.h"
#include "relay.h"
#include "../program/shared.h"
#include "ds_wifi.h"
using namespace melonDS;

using Bytes = std::vector<u8>;
struct Options
{
	std::string rom, save, firmware, core, shots = ".", refs = ".", pcap;
	bool dsi = false, jit = true, wrongKey = false, damage = false, start = false;
	int program = -1; // Mode of our own test program, see shared.h.
};

[[noreturn]] static void die(const std::string &s) { fprintf(stderr, "error: %s\n", s.c_str()); exit(2); }
static Bytes readFile(const std::string &p)
{
	std::ifstream f(p, std::ios::binary); if(!f) die("can't read " + p);
	return Bytes(std::istreambuf_iterator<char>(f), {});
}

// ---- Pictures: both screens, 3 bytes per pixel. As uncompressed PNG files. ----
static constexpr u32 WIDTH = 256, HEIGHT = 192, LINE = WIDTH * 3, SCREEN = WIDTH * HEIGHT;
static u32 crc32(u32 c, const u8 *d, size_t n)
{
	c = ~c; while(n--) { c ^= *d++; for(int k = 0; k < 8; k++) c = c >> 1 ^ (c & 1 ? 0xEDB88320 : 0); }
	return ~c;
}
static u32 be32(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void add32(Bytes &b, u32 v) { for(int i = 24; i >= 0; i -= 8) b.push_back(v >> i); }

static void writePicture(const std::string &path, const Bytes &pic)
{
	Bytes raw, z = {0x78, 1}, out = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
	for(u32 y = 0; y < 2 * HEIGHT; y++) { raw.push_back(0); raw.insert(raw.end(), &pic[y * LINE], &pic[y * LINE] + LINE); }
	u32 a = 1, b = 0; for(const u8 v : raw) { a = (a + v) % 65521; b = (b + a) % 65521; }
	for(size_t p = 0; p < raw.size(); p += 65535)
	{
		const u32 n = std::min<size_t>(65535, raw.size() - p);
		for(const u32 v : {(u32)(p + n == raw.size()), n, n >> 8, ~n, ~n >> 8}) z.push_back(v);
		z.insert(z.end(), &raw[p], &raw[p] + n);
	}
	add32(z, b << 16 | a);
	const auto chunk = [&](const char *type, const Bytes &d)
	{
		add32(out, d.size()); const size_t from = out.size();
		out.insert(out.end(), type, type + 4); out.insert(out.end(), d.begin(), d.end());
		add32(out, crc32(0, &out[from], out.size() - from));
	};
	Bytes head; add32(head, WIDTH); add32(head, 2 * HEIGHT); for(const u8 v : {8, 2, 0, 0, 0}) head.push_back(v);
	chunk("IHDR", head); chunk("IDAT", z); chunk("IEND", {});
	std::ofstream f(path, std::ios::binary); f.write((const char*)out.data(), out.size()); if(!f) die("can't write " + path);
}
static Bytes readPicture(const std::string &path) // Only what writePicture() makes.
{
	const Bytes d = readFile(path); Bytes raw, pic;
	for(size_t i = 8; i + 12 <= d.size(); i += 12 + be32(&d[i]))
	{
		if(memcmp(&d[i + 4], "IDAT", 4) != 0) continue;
		for(size_t p = i + 10, end = i + 8 + be32(&d[i]) - 4; p + 5 <= end;)
		{
			const u32 n = d[p + 1] | d[p + 2] << 8;
			if(p + 5 + n > end) die("damaged picture: " + path);
			raw.insert(raw.end(), &d[p + 5], &d[p + 5] + n); p += 5 + n;
		}
	}
	if(raw.size() != 2 * HEIGHT * (LINE + 1)) die("not one of our pictures: " + path);
	for(u32 y = 0; y < 2 * HEIGHT; y++) pic.insert(pic.end(), &raw[y * (LINE + 1) + 1], &raw[y * (LINE + 1) + 1] + LINE);
	return pic;
}

// ---- Variables of the core by name, from "nm" of its .elf. A second one with the same name is NAME#2. ----
static std::map<std::string, u32> g_symbols;
static void readSymbols(const std::string &path)
{
	std::ifstream f(path); if(!f) die("can't read " + path);
	for(std::string addr, type, name; f >> addr >> type >> name;)
	{
		std::string key = name; for(int i = 2; g_symbols.count(key); i++) key = name + "#" + std::to_string(i);
		g_symbols[key] = std::stoul(addr, nullptr, 16);
	}
}

// ---- A made up network in connection 4 of the DSi's settings, which host.c and game_nvram.c read. The router of sim.c. ----
static const u8 PMK[32] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
static const char SSID[] = "Home";
static u16 crc16(const u8 *d, u32 n)
{
	u32 c = 0; while(n--) { c ^= *d++; for(int i = 0; i < 8; i++) c = c >> 1 ^ (c & 1 ? 0xA001 : 0); }
	return c;
}
static void addNetwork(Firmware &fw, const bool wrong)
{
	u8 *const s = fw.Buffer() + fw.GetUserDataOffset() - 0x400 - 3 * 0x200; memset(s, 0, 0x200);
	memcpy(s + 0x40, SSID, 4); s[0xE7] = 0x10; s[0xE8] = 4; s[0xEF] = 1; s[0x181] = 7; memcpy(s + 0x100, PMK, 32); s[0x100] ^= wrong;
	for(u8 *page = s; page < s + 0x200; page += 0x100) { const u16 c = crc16(page, 0xFE); memcpy(page + 0xFE, &c, 2); }
}

// ---- One console ----
static const u32 STUB = 0x0CFD0000, RESULT = STUB + 0x100; // Behind the core, see addCore().
// A # in the name of a file stands for the number of the console.
static std::string forConsole(std::string s, const int id) { if(const size_t i = s.rfind('#'); i != std::string::npos) s[i] = '0' + id; return s; }
struct Console
{
	Options o; Instance inst; std::unique_ptr<NDS> nds; u32 keys = 0xFFF, frame = 0, coreAddr = 0, sharedAddr = 0;
	u8* ram(u32 a) { return nds->MainRAM + (a & 0xFFFFFF); }
	u32 word(u32 a) { u32 v; memcpy(&v, ram(a), 4); return v; }

	void setup(const int id)
	{
		inst.id = id;
		const Bytes rom = readFile(o.rom);
		const auto args = [&](NDSArgs &a)
		{
			if(!o.jit) a.JIT = std::nullopt;
			a.Firmware = Firmware(o.dsi ? 1 : 0); a.Firmware.GetHeader().MacAddr[5] += id; a.Firmware.UpdateChecksums();
			if(!o.firmware.empty()) { const Bytes f = readFile(forConsole(o.firmware, id)); a.Firmware = Firmware(f.data(), f.size()); return; }
			if(o.dsi) addNetwork(a.Firmware, o.wrongKey);
		};
		if(o.dsi) { DSiArgs a; args(a); nds.reset(makeZeroed<DSi>(std::move(a), &inst)); }
		else { NDSArgs a; args(a); nds.reset(makeZeroed<NDS>(std::move(a), &inst)); }
		nds->Reset();

		NDSCart::NDSCartArgs ca;
		if(!o.save.empty())
		{
			const Bytes s = readFile(forConsole(o.save, id)); ca.SRAMLength = s.size();
			ca.SRAM = std::make_unique<u8[]>(s.size()); memcpy(ca.SRAM.get(), s.data(), s.size());
		}
		auto cart = NDSCart::ParseROM(rom.data(), rom.size(), &inst, std::move(ca)); if(!cart) die("not a DS program: " + o.rom);
		nds->SetNDSCart(std::move(cart)); nds->Reset(); nds->SetupDirectBoot("game.nds");
		nds->RTC.SetDateTime(2026, 12, 31, 12, 0, id * 7); // Always the same. Not the same random numbers on both consoles.
		if(o.dsi && !(nds->GetNDSCart()->GetHeader().UnitCode & 2))
		{
			// A DS game finds the touch screen in DS mode, as the console's launcher leaves it.
			static_cast<DSi_TSC*>(nds->SPI.GetTSC())->SetMode(0); nds->ReleaseScreen();
		}
		const auto &h = nds->GetFirmware().GetHeader();
		chipIdentity(nds.get(), h.MacAddr.data(), id);
		if(!o.pcap.empty()) chipCapture(nds.get(), forConsole(o.pcap, id).c_str());
		if(!o.core.empty()) addCore();
		if(o.program >= 0)
		{
			TestProgram t = {}; t.magic = TP_MAGIC; t.mode = o.program; t.core = coreAddr;
			memcpy(t.ssid, SSID, 4); t.ssidSize = 4; memcpy(t.pmk, PMK, 32); t.pmk[0] ^= o.wrongKey; memcpy(t.mac, h.MacAddr.data(), 6);
			// Channel 1 as the wireless driver sets it: write command, register, value.
			const auto &c = h.Type3Config;
			t.rf[0] = 0x50000 | c.RFIndex1 << 8 | c.RFData1[0]; t.rf[1] = 0x50000 | c.RFIndex2 << 8 | c.RFData2[0];
			memcpy(ram(TP_ADDR), &t, sizeof(t));
		}
		nds->Start();
	}

	// What a loader does (ds_wifi.h): the core to its address, its size and sum set, the memory behind it cleared, 16 MB kept.
	void addCore()
	{
		if(!o.dsi) die("the core needs --dsi");
		Bytes c = readFile(o.core); while(c.size() & 3) c.push_back(0);
		u32 h[10]; if(c.size() < sizeof(h)) die("not a core: " + o.core); // DswHeader and DslInfo, with 32 bit pointers.
		memcpy(h, c.data(), sizeof(h));
		if(h[0] != DSW_MAGIC || h[5] != DSL_MAGIC) die("not a core with the interface of include/ds_wifi.h: " + o.core);
		const u32 end = h[2], start = h[9]; coreAddr = h[1]; sharedAddr = h[4];
		if(coreAddr >> 24 != 0x0C || end > STUB) die("only the core for the DSi works here");
		u32 sum = 0; h[7] = c.size();
		for(size_t i = 0; i < c.size(); i += 4) if(i < 20 || i >= 40) { u32 v; memcpy(&v, &c[i], 4); sum = (sum << 1 | sum >> 31) + v; }
		h[8] = sum; memcpy(c.data(), h, sizeof(h)); if(o.damage) c[c.size() / 2] ^= 1; // start() must notice this.

		DSi &d = static_cast<DSi&>(*nds);
		memcpy(d.MainRAM + 0x7F0000, d.MainRAM + 0x3F0000, 0x10000); // The game expects the end of its 4 MB there, too.
		d.MainRAMMask = 0xFFFFFF; d.SCFG_EXT[0] |= 0xC000; d.SCFG_EXT[1] |= 0xC000;
		memset(ram(coreAddr - 0x20000), 0, end - coreAddr + 0x20000); memcpy(ram(coreAddr), c.data(), c.size());
		if(!o.start) return;

		// The ARM7 calls start(newExt, ext, 0), sets the new value and tells the ARM9, which waits. Then both start the game.
		const NDSHeader &game = nds->GetNDSCart()->GetHeader();
		const u32 arm7[] = {
			0xE1A0A00D, 0xE59FD038, 0xE59F0038, 0xE59F1038, // mov r10, sp; ldr sp, =; ldr r0, =newExt; ldr r1, =ext
			0xE3A02000, 0xE59F3034, 0xE1A0E00F, 0xE12FFF13, // mov r2, #0; ldr r3, =start; mov lr, pc; bx r3
			0xE1A0D00A, 0xE59F2028, 0xE5921004, 0xE59F3024, // mov sp, r10; ldr r2, =RESULT; ldr r1, [r2, #4]; ldr r3, =SCFG_EXT
			0xE5831000, 0xE2800C01, 0xE5820000, 0xE59FC018, // str r1, [r3]; add r0, #0x100; str r0, [r2]; ldr r12, =entry
			0xE12FFF1C, // bx r12
			STUB + 0x4000, RESULT + 4, d.SCFG_EXT[1], start, RESULT, 0x04004008, game.ARM7EntryAddress};
		const u32 arm9[] = {
			0xE59F0010, 0xE5901000, 0xE3510000, 0x0AFFFFFC, 0xE59FF004, 0, // ldr r0, =RESULT; 1: ldr r1, [r0]; cmp r1, #0; beq 1b; ldr pc, =entry
			RESULT, game.ARM9EntryAddress};
		memcpy(ram(STUB), arm7, sizeof(arm7)); memcpy(ram(STUB + 0x200), arm9, sizeof(arm9)); memset(ram(RESULT), 0, 8);
		nds->ARM7.JumpTo(STUB); nds->ARM9.JumpTo(STUB + 0x200);
	}

	void step()
	{
		nds->RunFrame(); frame++;
		static thread_local s16 sound[4096]; nds->SPU.ReadOutput(sound, 1024); // Nobody listens, but it must not fill up.
	}
	// The game only talks to servers with a certificate from Nintendo's authority. Puts our public key in place of its one, in the
	// game's list of authorities: name, then the 1024 bits.
	void trust(const Bytes &key)
	{
		static const std::string name = "US, Washington, Nintendo of America Inc, NOA, Nintendo CA, ca@noa.nintendo.com"; u32 found = 0;
		if(key.size() != 128) die("not a key of 1024 bits");
		for(u8 *p = nds->MainRAM, *const end = p + 0x400000; (p = (u8*)memmem(p, end - p, name.c_str(), name.size() + 1)) != nullptr; p++)
		{
			const u32 at = (p - nds->MainRAM + name.size() + 4) & ~3u; // Where the list says it is?
			const u32 want[2] = {128, 0x02000000 + at}; if(memmem(nds->MainRAM, 0x400000, want, 8) == nullptr) continue;
			memcpy(nds->MainRAM + at, key.data(), 128); found++;
		}
		if(found == 0) die("the game's list of trusted servers is not in memory");
	}
	// The key that our server needs for the list of hosts: 6 letters or digits behind the game's name. So it isn't in this repository.
	std::string listKey()
	{
		static const std::string name = "pokemondpds";
		for(u8 *p = nds->MainRAM, *const end = p + 0x400000; (p = (u8*)memmem(p, end - p, name.c_str(), name.size() + 1)) != nullptr; p++)
		{
			const std::string k((char*)p + name.size() + 1, 6); if(p[name.size() + 7] == 0 && std::all_of(k.begin(), k.end(), [](const char c) { return isalnum((u8)c); })) return k;
		}
		die("the game's key for the list of hosts is not in memory");
	}
	void setKey(const std::string &k, const bool down)
	{
		static const char *const names[] = {"A", "B", "SELECT", "START", "RIGHT", "LEFT", "UP", "DOWN", "R", "L", "X", "Y"};
		for(u32 i = 0; i < 12; i++) if(k == names[i]) { keys = down ? keys & ~(1u << i) : keys | 1u << i; nds->SetKeyMask(keys); return; }
		die("unknown button " + k);
	}
	Bytes picture()
	{
		void *s[2]; Bytes pic(2 * SCREEN * 3); if(!nds->GPU.GetFramebuffers(&s[0], &s[1])) return pic;
		for(u32 i = 0; i < 2 * SCREEN; i++) { const u32 v = ((u32*)s[i / SCREEN])[i % SCREEN]; for(int k = 0; k < 3; k++) pic[i * 3 + k] = v >> (16 - 8 * k); }
		return pic;
	}

	long value(const std::string &n)
	{
		if(n == "frame") return frame;
		if(n == "start") return word(RESULT) == 0 ? 0 : word(RESULT) - 0x100; // What the core's start() returned.
		// DswShared. Its pointers have 32 bits.
		static const u32 A = offsetof(DswShared, stop), M = offsetof(DswShared, netMagic);
		static const std::map<std::string, u32> shared = {{"stopped", A + 4}, {"connected", A + 8}, {"ip", A + 12}, {"failures", A + 16},
			{"frames", A + 20}, {"offline", M + 8}, {"wanted", M + 12}};
		if(const auto i = shared.find(n); i != shared.end()) return sharedAddr ? word(sharedAddr + i->second) : 0;
		if(o.program >= 0)
		{
			const TestProgram *const t = (TestProgram*)ram(TP_ADDR);
			const std::map<std::string, u32> p = {{"p.frames7", t->frames7}, {"p.frames9", t->frames9}, {"p.halts", t->halts}, {"p.beacons", t->beacons}, {"p.maxlines", t->maxLines}};
			if(const auto i = p.find(n); i != p.end()) return i->second;
		}
		const ChipStats c = chipStats(nds.get());
		const std::map<std::string, u32> other = {
			{"chipcmds", c.commands}, {"chiperrors", c.errors}, {"boots", c.boots}, {"disconnects", c.disconnects},
			{"gamedhcp", c.gameDhcp}, {"dns", c.dns}, {"tcp", c.tcp}, {"http", c.http}, {"server", c.server}, {"profile", c.profile}, {"friends", c.friends}, {"resent", c.resent}, {"topeer", c.toPeer}, {"frompeer", c.fromPeer},
			{"mpsent", inst.mp[0]}, {"mprecv", inst.mp[1]}, {"beaconsent", inst.beacons[0]}, {"beaconrecv", inst.beacons[1]},
			{"mgmtsent", inst.mgmt[0]}, {"mgmtrecv", inst.mgmt[1]}, {"savewrites", inst.saveWrites}};
		if(const auto i = other.find(n); i != other.end()) return i->second;
		if(const auto i = g_symbols.find(n); i != g_symbols.end()) return word(i->second);
		if(n.rfind("0x", 0) == 0) return word(std::stoul(n, nullptr, 16));
		die("unknown value " + n);
	}
};

// ---- Runs the commands of a script one after another. They go to the consoles from "from" up to "to" - 1. ----
struct Control
{
	std::vector<std::unique_ptr<Console>> &consoles; std::string shots, refs; int from = 0, to = 1;
	std::string why; std::map<std::string, Bytes> kept;

	template<typename F> void each(F f) { for(int i = from; i < to; i++) f(*consoles[i]); }
	void frames(const u32 n)
	{
		if(consoles.size() == 1) { for(u32 i = 0; i < n; i++) consoles[0]->step(); return; }
		// Not in step frame by frame: A connected client waits for packets of the host, which so must be able to go on. And one
		// that waits here or is done doesn't send anything, so the other must not wait for its packets.
		std::atomic<u32> done[2] = {{0}, {0}}; Instance::parked[0] = Instance::parked[1] = false;
		const auto run = [&](const int i)
		{
			for(u32 f = 1; f <= n; f++)
			{
				consoles[i]->step(); done[i] = f;
				if(done[!i] + 8 >= f) continue;
				Instance::parked[i] = true;
				while(done[!i] + 4 < f) std::this_thread::yield();
				Instance::parked[i] = false;
			}
			Instance::parked[i] = true;
		};
		std::thread second(run, 1); run(0); second.join();
	}

	static bool compare(const long a, const std::string &op, const long b)
	{
		if(op == "==") return a == b;
		if(op == "!=") return a != b;
		if(op == ">=") return a >= b;
		if(op == "<=") return a <= b;
		die("unknown comparison " + op);
	}
	// Different pixels in percent. Areas: 1 top screen, 2 bottom screen, 4 left half of the top screen.
	static double difference(const Bytes &a, const Bytes &b, const int area)
	{
		u32 bad = 0, all = 0;
		for(u32 i = 0; i < 2 * SCREEN; i++)
		{
			const bool top = i < SCREEN;
			if(!(area & (top ? 1 : 2)) && !(area & 4 && top && i % WIDTH < WIDTH / 2)) continue;
			int d = 0; for(int k = 0; k < 3; k++) d += abs(a[i * 3 + k] - b[i * 3 + k]);
			bad += d > 48; all++;
		}
		return 100.0 * bad / all;
	}
	using Condition = std::function<bool()>;
	// "pic NAME [top|bottom|left] [PERCENT]", "notpic ..." (differs more) or "VALUE OP NUMBER". True on all chosen consoles.
	// A NAME with @ is a picture of this run, see "keep".
	Condition condition(std::istringstream &l)
	{
		std::string a; l >> a; std::vector<Condition> all;
		if(const bool no = a == "notpic"; no || a == "pic")
		{
			std::string n; l >> n; int area = 3; double max = 5;
			for(std::string w; l >> w;) if(w == "top") area = 1; else if(w == "bottom") area = 2; else if(w == "left") area = 4; else max = std::stod(w);
			if(n[0] == '@' && !kept.count(n)) die("no picture " + n);
			const Bytes ref = n[0] == '@' ? kept[n] : readPicture(refs + "/" + n + ".png");
			each([&](Console &c) { all.push_back([=, this, &c]
			{
				const double d = difference(c.picture(), ref, area); why = "picture " + n + " differs by " + std::to_string(d) + "%";
				return no ? d > max : d <= max;
			}); });
		}
		else
		{
			std::string op, v; l >> op >> v; const long b = std::stol(v, nullptr, 0);
			each([&](Console &c) { all.push_back([=, this, &c] { const long x = c.value(a); why = a + " is " + std::to_string(x); return compare(x, op, b); }); });
		}
		return [all] { for(const auto &x : all) if(!x()) return false; return true; };
	}

	void key(const std::string &k, const bool down) { each([&](Console &c) { c.setKey(k, down); }); }
	void tap(const std::string &k) { key(k, true); frames(5); key(k, false); frames(5); }
	bool wait(const Condition &ok, const u32 max)
	{
		const u32 n = consoles.size() > 1 ? 12 : 4;
		for(u32 f = 0; !ok(); f += n) { if(f >= max) return false; frames(n); }
		return true;
	}
	// Presses the button again and again until the condition is true.
	bool mash(const std::string &k, const u32 pause, const u32 max, const Condition &ok)
	{
		for(u32 f = 0; !ok(); f += 10 + pause) { if(f >= max) return false; tap(k); wait(ok, pause); }
		return true;
	}
	// Walks to the person with the hair colour "other" and talks to them, until the bottom screen changes. "own": Our own one.
	bool talkTo(const u32 own, const u32 other, const u32 max)
	{
		Console &c = *consoles[from]; const u32 end = c.frame + max; const Bytes before = c.picture(); int stuck = 0, lastX = 0, lastY = 0;
		while(c.frame < end)
		{
			const Bytes pic = c.picture(); int x[2], y[2]; bool found = true;
			for(int who = 0; who < 2; who++)
			{
				const u32 colour = who == 0 ? own : other; u32 n = 0, sx = 0, sy = 0;
				for(u32 i = 0; i < SCREEN; i++) if((be32(&pic[i * 3]) >> 8) == colour) { n++; sx += i % WIDTH; sy += i / WIDTH; }
				if(n < 8) found = false; else { x[who] = sx / n; y[who] = sy / n; }
			}
			if(!found) { why = "nobody with this hair colour"; frames(30); continue; }
			const auto tiles = [](const int v) { return (v + (v < 0 ? -8 : 8)) / 16; };
			const int dx = tiles(x[1] - x[0]), dy = tiles(y[1] - y[0]); const bool near = abs(dx) + abs(dy) == 1;
			why = "the other one is at " + std::to_string(dx) + "," + std::to_string(dy);
			stuck = dx == lastX && dy == lastY ? stuck + 1 : 0; lastX = dx; lastY = dy;
			bool alongX = abs(dx) >= abs(dy); if(!near && dx != 0 && dy != 0 && stuck % 6 > 2) alongX = !alongX;
			tap(alongX && dx != 0 ? (dx > 0 ? "RIGHT" : "LEFT") : (dy >= 0 ? "DOWN" : "UP")); frames(6);
			if(!near) continue;
			tap("A"); frames(20);
			if(difference(c.picture(), before, 2) > 10) return true;
		}
		return false;
	}

	bool exec(const std::string &line)
	{
		std::istringstream l(line); std::string c, n; if(!(l >> c) || c[0] == '#') return true;
		const auto name = [&](const Console &x) { return n + (to - from > 1 ? std::to_string(x.inst.id) : ""); };
		if(c == "on")
		{
			l >> n; if(n == "all") { from = 0; to = consoles.size(); return true; }
			from = std::stoi(n); to = from + 1; if(from < 0 || to > (int)consoles.size()) die("no console " + n);
		}
		else if(c == "run") { u32 f = 0; l >> f; frames(f); }
		else if(c == "tap") while(l >> n) { tap(n); frames(10); }
		else if(c == "press" || c == "release") while(l >> n) key(n, c == "press");
		else if(c == "touch")
		{
			int x = 0, y = 0; l >> x >> y; each([&](Console &k) { k.nds->TouchScreen(x, y); }); frames(6);
			each([](Console &k) { k.nds->ReleaseScreen(); }); frames(12);
		}
		else if(c == "shot") { l >> n; each([&](Console &x) { writePicture(shots + "/" + name(x) + ".png", x.picture()); }); }
		else if(c == "ref") { l >> n; writePicture(refs + "/" + n + ".png", consoles[from]->picture()); }
		else if(c == "keep") { l >> n; kept["@" + n] = consoles[from]->picture(); }
		else if(c == "savefile")
		{
			// The second name is for the console's settings, where the game leaves its Wi-Fi account.
			std::string settings; l >> n >> settings;
			each([&](Console &x)
			{
				const auto write = [&](const std::string &file, const u8 *d, const u32 size)
				{
					std::ofstream f(refs + "/" + forConsole(file, x.inst.id), std::ios::binary); f.write((const char*)d, size); if(!f) die("can't write " + file);
				};
				write(n, x.nds->GetNDSSave(), x.nds->GetNDSSaveLength());
				if(!settings.empty()) write(settings, x.nds->GetFirmware().Buffer(), x.nds->GetFirmware().Length());
			});
		}
		else if(c == "trust") { l >> n; const Bytes key = readFile(n); each([&](Console &x) { x.trust(key); }); std::ofstream(n + ".list") << consoles[from]->listKey(); }
		else if(c == "print") { while(l >> n) each([&](Console &x) { printf("%s=%ld ", n.c_str(), x.value(n)); }); printf("\n"); }
		else if(c == "expect") return condition(l)();
		else if(c == "wait") { u32 max = 0; l >> max; return wait(condition(l), max); }
		else if(c == "mash") { u32 pause = 0, max = 0; l >> n >> pause >> max; return mash(n, pause, max, condition(l)); }
		else if(c == "talkto") { std::string a, b; u32 max = 0; l >> a >> b >> max; return talkTo(std::stoul(a, nullptr, 16), std::stoul(b, nullptr, 16), max); }
		else die("unknown command " + c);
		return true;
	}
	int run(const std::string &file)
	{
		const bool live = file == "-"; std::ifstream f; if(!live) { f.open(file); if(!f) die("can't read " + file); }
		const u64 start = Platform::GetUSCount(); bool ok = true; int number = 0;
		for(std::string l; (ok || live) && std::getline(live ? std::cin : f, l);)
		{
			number++; ok = exec(l);
			for(const auto &c : consoles) if(c->inst.stopped) { ok = false; why = "the emulator stopped the console"; }
			if(!ok) printf("FAIL %d \"%s\": %s (frame %u)\n", number, l.c_str(), why.c_str(), consoles[from]->frame);
			else if(live) printf("ok %u\n", consoles[from]->frame);
			fflush(stdout);
		}
		from = 0; to = consoles.size(); each([&](Console &c) { writePicture(shots + "/end" + std::to_string(c.inst.id) + ".png", c.picture()); });
		const double s = (Platform::GetUSCount() - start) / 1e6; const u32 n = consoles[0]->frame;
		printf("%s %u frames in %.2f s = %.0f fps\n", ok ? "DONE" : "FAILED", n, s, n / s);
		return ok ? 0 : 1;
	}
};

int main(int argc, char **argv)
{
	Options o; std::string script; u32 count = 1;
	for(int i = 1; i < argc; i++)
	{
		const std::string a = argv[i]; const auto v = [&] { if(++i >= argc) die(a + " needs a value"); return std::string(argv[i]); };
		if(a == "--rom") o.rom = v();
		else if(a == "--save") o.save = v();
		else if(a == "--firmware") o.firmware = v();
		else if(a == "--script") script = v();
		else if(a == "--shots") o.shots = v();
		else if(a == "--refs") o.refs = v();
		else if(a == "--symbols") readSymbols(v());
		else if(a == "--pcap") o.pcap = v();
		else if(a == "--core") o.core = v();
		else if(a == "--server") Relay::port = std::stoi(v());
		else if(a == "--latency") Relay::latency = std::stoi(v()) * 1000;
		else if(a == "--lose") Relay::lose = std::stoi(v());
		else if(a == "--start") o.start = true;
		else if(a == "--program") o.program = std::stoi(v());
		else if(a == "--dsi") o.dsi = true;
		else if(a == "--two") count = 2;
		else if(a == "--no-jit") o.jit = false;
		else if(a == "--wrong-key") o.wrongKey = true;
		else if(a == "--damage-core") o.damage = true;
		else die("unknown option " + a);
	}
	if(o.rom.empty() || script.empty()) die("--rom FILE and --script FILE (or - for standard input) are needed, see README.md");
	std::vector<std::unique_ptr<Console>> consoles;
	for(u32 i = 0; i < count; i++) { consoles.push_back(std::make_unique<Console>()); consoles[i]->o = o; consoles[i]->setup(i); }
	return Control{consoles, o.shots, o.refs}.run(script);
}
