// SPDX-License-Identifier: GPL-3.0-or-later
// See ds_radio.h. Each packet is a data frame like in an ad-hoc network, with our own fixed network ID (BSSID). So the
// consoles don't have to join anything. The radio repeats a packet until the other one confirms it.
//
// All registers and the RAM of the radio only work with 16 bit accesses.

#include "ds_radio.h"

#ifndef RADIO_READ // The test replaces these.
#define RADIO_READ(offset)       (*(vu16*)(g_host.ioBase + 0x70000u + (offset)))
#define RADIO_WRITE(offset, val) (*(vu16*)(g_host.ioBase + 0x70000u + (offset)) = (val))
#define REG_WIFI_POWER           (*(vu8*)(g_host.ioBase + 0x40180u))
#define REG_WIFI_IFACE           (*(vu16*)(g_host.ioBase + 0x47014u)) // 0: Atheros chip, 1: DS radio.
#define REG_WIFI_NRST            (*(vu16*)(g_host.ioBase + 0x47028u)) // 0: The Atheros chip is held in reset.
#endif

#define RAM_SIZE        (0x2000u)
#define RAM(offset)     (0x4000u + (offset))
#define TX_START        (0u)      // One packet.
#define RX_START        (0x0C00u) // Ring buffer.
#define RX_END          (0x1F60u) // The rest is for the hardware.

// Names from GBATEK.
#define W_ID            (0x8000u)
#define W_MODE_RST      (0x8004u)
#define W_MODE_WEP      (0x8006u)
#define W_TXSTATCNT     (0x8008u)
#define W_X_00A         (0x800Au)
#define W_IF            (0x8010u)
#define W_IE            (0x8012u)
#define W_MACADDR       (0x8018u)
#define W_BSSID         (0x8020u)
#define W_AID_LOW       (0x8028u)
#define W_AID_FULL      (0x802Au)
#define W_TX_RETRYLIMIT (0x802Cu)
#define W_RXCNT         (0x8030u)
#define W_WEP_CNT       (0x8032u)
#define W_POWER_US      (0x8036u)
#define W_POWER_TX      (0x8038u)
#define W_POWERSTATE    (0x803Cu)
#define W_POWER_048     (0x8048u)
#define W_RXBUF_BEGIN   (0x8050u)
#define W_RXBUF_END     (0x8052u)
#define W_RXBUF_WRCSR   (0x8054u)
#define W_RXBUF_WR_ADDR (0x8056u)
#define W_RXBUF_READCSR (0x805Au)
#define W_RXBUF_GAP     (0x8062u)
#define W_RXBUF_GAPDISP (0x8064u)
#define W_TXBUF_GAPDISP (0x8076u)
#define W_TXBUF_BEACON  (0x8080u)
#define W_TXBUF_LOC3    (0x80A8u)
#define W_TXREQ_RESET   (0x80ACu)
#define W_TXREQ_SET     (0x80AEu)
#define W_TXBUF_RESET   (0x80B4u)
#define W_TXBUSY        (0x80B6u)
#define W_PREAMBLE      (0x80BCu)
#define W_RXFILTER      (0x80D0u)
#define W_CONFIG_0D4    (0x80D4u)
#define W_CONFIG_0D8    (0x80D8u)
#define W_RX_LEN_CROP   (0x80DAu)
#define W_RXFILTER2     (0x80E0u)
#define W_US_COUNTCNT   (0x80E8u)
#define W_US_COMPARECNT (0x80EAu)
#define W_CONFIG_0EC    (0x80ECu)
#define W_CMD_COUNTCNT  (0x80EEu)
#define W_US_COUNT0     (0x80F8u)
#define W_PRE_BEACON    (0x8110u)
#define W_POST_BEACON   (0x8134u)
#define W_CONFIG_140    (0x8140u)
#define W_BB_CNT        (0x8158u)
#define W_BB_WRITE      (0x815Au)
#define W_BB_READ       (0x815Cu)
#define W_BB_BUSY       (0x815Eu)
#define W_BB_MODE       (0x8160u)
#define W_BB_POWER      (0x8168u)
#define W_RF_DATA2      (0x817Cu)
#define W_RF_DATA1      (0x817Eu)
#define W_RF_BUSY       (0x8180u)
#define W_RF_CNT        (0x8184u)
#define W_RF_PINS       (0x819Cu)
#define W_X_1A0         (0x81A0u)
#define W_X_1A2         (0x81A2u)
#define W_RF_STATUS     (0x8214u)
#define W_CONFIG_254    (0x8254u)

#define RXCNT_LATCH     (1u)       // Moves the write cursor to W_RXBUF_WR_ADDR.
#define RXCNT_ENABLE    (0x8000u)
#define TX_ENABLE       (0x8000u)
#define TXBIT_LOC3      (8u)
#define RF_READY        (0x80u)

// Calibration data.
#define CAL_CRC         (0x2Au)
#define CAL_SIZE        (0x2Cu)
#define CAL_MAC         (0x36u)
#define CAL_RF_TYPE     (0x40u)
#define CAL_RF_BITS     (0x41u)
#define CAL_RF_ENTRIES  (0x42u)
#define CAL_RF_CHANNEL  (0x43u)    // Type 3: Number of RF registers for the channel.
#define CAL_REGS        (0x44u)
#define CAL_BASEBAND    (0x64u)
#define CAL_RF          (0xCEu)
#define CAL_T2_CHANNEL  (0xF2u)
#define CAL_T2_GAIN     (0x146u)
#define CAL_T2_CHANNEL2 (0x154u)

#define BB_REGS         (0x69u)
#define BB_CCA          (0x13u)
#define BB_ID2          (0x5Du)
#define BB_GAIN         (0x1Eu)
#define BB_ENERGY       (0x35u)

// Header in the RAM in front of each packet.
#define HEADER_SIZE     (12u)
#define TX_STATUS       (0u)       // 1: Successful.
#define TX_RATE         (8u)
#define TX_SIZE         (10u)
#define RX_SIZE         (8u)
#define RATE_2MBIT      (0x14u)

#define IEEE_SIZE       (24u)
#define FCS_SIZE        (4u)
#define FC_DATA         (0x0008u)  // From station to station.
#define FC_MASK         (0x03FCu)  // Type, subtype and direction.
#define MAGIC           (0x4733u)  // "3G", in front of our data. The other half is the size.
#define MAX_FRAME       (2346u)
#define BUSY_US         (5u)       // The busy flags are not set immediately after starting something.
#define SEND_MS         (100u)

static const u8 g_bssid[6]     = {0x02, 'G', '3', 'L', 'N', 'K'};
static const u8 g_broadcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

static DsRadioHost g_host;
static DsRadioInfo g_info;
static u8 g_cal[DS_RADIO_CALIBRATION_SIZE];
static bool g_on = false, g_sending = false;
static u16 g_oldIface, g_oldNrst;
static u8 g_oldPower;
static u32 g_sendTime;

static u32 rd(const u32 reg)
{
	return RADIO_READ(reg);
}

static void wr(const u32 reg, const u32 val)
{
	RADIO_WRITE(reg, (u16)val);
}

static u32 cal16(const u32 offset)
{
	return g_cal[offset] | (u32)g_cal[offset + 1]<<8;
}

// Registers like the MAC address.
static void wrMac(const u32 reg, const u8 mac[6])
{
	for(u32 i = 0; i < 6; i += 2) wr(reg + i, mac[i] | (u32)mac[i + 1]<<8);
}

static bool waitNotBusy(const u32 reg)
{
	for(u32 i = 0; i < 1000; i++)
	{
		if((rd(reg) & 1u) == 0) return true;
		g_host.sleepUs(1);
	}
	return false;
}

static bool bbRead(const u32 reg, u32 *const val)
{
	if(!waitNotBusy(W_BB_BUSY)) return false;
	wr(W_BB_CNT, reg | 0x6000u);
	g_host.sleepUs(BUSY_US);
	if(!waitNotBusy(W_BB_BUSY)) return false;
	*val = rd(W_BB_READ) & 0xFFu;
	return true;
}

static bool bbWrite(const u32 reg, const u32 val)
{
	if(!waitNotBusy(W_BB_BUSY)) return false;
	wr(W_BB_WRITE, val);
	wr(W_BB_CNT, reg | 0x5000u);
	g_host.sleepUs(BUSY_US);
	return waitNotBusy(W_BB_BUSY);
}

static bool rfWrite(const u32 val)
{
	if(!waitNotBusy(W_RF_BUSY)) return false;
	wr(W_RF_DATA1, val);
	wr(W_RF_DATA2, val>>16);
	g_host.sleepUs(BUSY_US);
	return waitNotBusy(W_RF_BUSY);
}

static bool rfWriteType3(const u32 reg, const u32 val)
{
	return rfWrite(5u<<16 | reg<<8 | val);
}

static u32 calBytes(const u32 offset, const u32 size)
{
	u32 val = 0;
	for(u32 i = 0; i < size; i++) val |= (u32)g_cal[offset + i]<<(i * 8);
	return val;
}

// The checksum is only over the real data. Also checks everything that is used as a size later.
static bool checkCalibration(void)
{
	const u32 size = cal16(CAL_SIZE);
	if(size < 0x60 || size > DS_RADIO_CALIBRATION_SIZE - CAL_SIZE) return false;
	u32 crc = 0;
	for(u32 i = 0; i < size; i++)
	{
		crc ^= g_cal[CAL_SIZE + i];
		for(u32 j = 0; j < 8; j++) crc = crc>>1 ^ (crc & 1u ? 0xA001u : 0);
	}
	if(crc != cal16(CAL_CRC)) return false;

	const u32 entries = g_cal[CAL_RF_ENTRIES], entrySize = ((g_cal[CAL_RF_BITS] & 0x3Fu) + 7) / 8;
	switch(g_cal[CAL_RF_TYPE])
	{
		case 2:
			return entrySize <= 4 && CAL_RF + entries * entrySize <= DS_RADIO_CALIBRATION_SIZE;
		case 3:
		{
			const u32 bbRegs = CAL_RF + entries;
			return bbRegs < DS_RADIO_CALIBRATION_SIZE &&
			       bbRegs + 1 + (g_cal[bbRegs] + g_cal[CAL_RF_CHANNEL]) * 15u <= DS_RADIO_CALIBRATION_SIZE;
		}
		default: return false;
	}
}

static u32 g_rfReg9 = 0; // Type 2: Without the channel.

static bool startRf(void)
{
	static const u8 regs[16] = {0x46, 0x48, 0x4A, 0x4C, 0x20, 0x22, 0x54, 0x44, 0x30, 0x32, 0x40, 0x42, 0x38, 0x24, 0x28, 0x50};
	for(u32 i = 0; i < 16; i++) wr((regs[i] == 0x38 ? W_POWER_TX : 0x8100u + regs[i]), cal16(CAL_REGS + i * 2));

	const u32 bits = g_cal[CAL_RF_BITS], entries = g_cal[CAL_RF_ENTRIES], size = ((bits & 0x3Fu) + 7) / 8;
	wr(W_RF_CNT, (bits>>7)<<8 | (bits & 0x7Fu));
	for(u32 i = 0; i < entries; i++)
	{
		if(g_info.rfType == 3)
		{
			if(!rfWriteType3(i, g_cal[CAL_RF + i])) return false;
		}
		else
		{
			const u32 val = calBytes(CAL_RF + i * size, size);
			if(!rfWrite(val)) return false;
			if(val>>18 == 9) g_rfReg9 = val & ~0x7C00u;
		}
	}
	return true;
}

static bool setChannel(const u32 channel)
{
	bool ok = true;
	if(g_info.rfType == 3)
	{
		u32 pos = CAL_RF + g_cal[CAL_RF_ENTRIES];
		const u32 bbRegs = g_cal[pos++];
		for(u32 i = 0; i < bbRegs; i++, pos += 15) ok = ok && bbWrite(g_cal[pos], g_cal[pos + channel]);
		for(u32 i = 0; i < g_cal[CAL_RF_CHANNEL]; i++, pos += 15) ok = ok && rfWriteType3(g_cal[pos], g_cal[pos + channel]);
		g_host.sleepUs(1500);
	}
	else
	{
		ok = rfWrite(calBytes(CAL_T2_CHANNEL + (channel - 1) * 6, 3)) && rfWrite(calBytes(CAL_T2_CHANNEL + 3 + (channel - 1) * 6, 3));
		g_host.sleepUs(1500);
		if((g_rfReg9 & 1u<<16) == 0) ok = ok && bbWrite(BB_GAIN, g_cal[CAL_T2_GAIN + channel - 1]);
		else if((g_rfReg9 & 1u<<15) == 0) ok = ok && rfWrite(g_rfReg9 | (g_cal[CAL_T2_CHANNEL2 + channel - 1] & 0x1Fu)<<10);
	}
	return ok;
}

static bool testRam(void)
{
	for(u32 i = 0; i < RAM_SIZE; i += 2) wr(RAM(i), i * 0x9E37u ^ i>>3);
	bool ok = true;
	for(u32 i = 0; i < RAM_SIZE; i += 2) ok = ok && rd(RAM(i)) == (u16)(i * 0x9E37u ^ i>>3);
	for(u32 i = 0; i < RAM_SIZE; i += 2) wr(RAM(i), 0);
	return ok;
}

static void resetMac(void)
{
	wr(W_IE, 0);
	wr(W_MODE_RST, 0);
	wr(W_US_COMPARECNT, 0);
	wr(W_US_COUNTCNT, 0);
	wr(W_TXSTATCNT, 0);
	wr(W_X_00A, 0);
	wr(W_TXBUF_BEACON, 0);
	wr(W_TXREQ_RESET, 0xFFFF);
	wr(W_TXBUF_RESET, 0xFFFF);
}

static void initMac(void)
{
	wr(W_MODE_RST, 0);
	wr(W_TXSTATCNT, 0);
	wr(W_X_00A, 0);
	wr(W_IE, 0);
	wr(W_IF, 0xFFFF);
	wr(W_CONFIG_254, 0);
	wr(W_TXBUF_RESET, 0xFFFF);
	wr(W_TXBUF_BEACON, 0);
	wr(W_AID_FULL, 0);
	wr(W_AID_LOW, 0);
	wr(W_US_COUNTCNT, 0);
	wr(W_US_COMPARECNT, 0);
	wr(W_CMD_COUNTCNT, 1);
	wr(W_CONFIG_0EC, 0x3F03);
	wr(W_X_1A2, 1);
	wr(W_X_1A0, 0);
	wr(W_PRE_BEACON, 0x0800);
	wr(W_PREAMBLE, 1); // Long.
	wr(W_CONFIG_140, cal16(0x58) + 0x202u - 0x6161u); // For 2 Mbit/s.
	wr(W_CONFIG_0D4, 3);
	wr(W_CONFIG_0D8, 4);
	wr(W_RX_LEN_CROP, 0x0602);
	wr(W_TXBUF_GAPDISP, 0);
}

static void startReceiver(void)
{
	wr(W_RXCNT, RXCNT_ENABLE);
	wr(W_RXBUF_BEGIN, RAM(RX_START));
	wr(W_RXBUF_WR_ADDR, RX_START / 2);
	wr(W_RXBUF_END, RAM(RX_END));
	wr(W_RXBUF_READCSR, RX_START / 2);
	wr(W_RXBUF_GAP, 0);
	wr(W_RXBUF_GAPDISP, 0);
	wr(W_RXCNT, RXCNT_ENABLE | RXCNT_LATCH);
}

static bool startMac(void)
{
	resetMac();
	wr(W_WEP_CNT, 0x8000);
	wr(W_POST_BEACON, 0xFFFF);
	wr(W_US_COUNTCNT, 1);
	wr(W_POWER_TX, 0);
	wrMac(W_BSSID, g_bssid);
	wr(W_TXREQ_SET, 0xD);
	startReceiver();

	wr(W_IF, 0xFFFF);
	// Repeated packets and beacons of all networks, but data only from ours and directly from another console.
	wr(W_RXFILTER, 1);
	wr(W_RXFILTER2, 0xE);
	wr(W_MODE_RST, 1);
	wr(W_US_COMPARECNT, 1);
	wr(W_POWER_048, 0);
	wr(W_POWER_TX, rd(W_POWER_TX) & ~2u);
	wr(W_POWERSTATE, rd(W_POWERSTATE) | 2u);
	wr(W_TXREQ_RESET, 0xFFFF);
	wr(W_TXREQ_SET, 0xD);

	for(u32 i = 0; i < 100; i++)
	{
		if(rd(W_RF_PINS) & RF_READY) return true;
		g_host.sleepUs(100);
	}
	return false;
}

// The Atheros chip might look at the switch only when it leaves the reset, so most ways also reset it.
static void connectBaseband(const u32 way)
{
	switch(way)
	{
		case 0: // Only the switch.
			REG_WIFI_NRST  = g_oldNrst | 1u;
			REG_WIFI_POWER = 1;
			REG_WIFI_IFACE = 1;
			g_host.sleepUs(10000);
			break;
		case 1: // Reset after the switch.
			REG_WIFI_IFACE = 1;
			g_host.sleepUs(1000);
			REG_WIFI_NRST = g_oldNrst & ~1u;
			g_host.sleepUs(10000);
			REG_WIFI_NRST = g_oldNrst | 1u;
			g_host.sleepUs(50000);
			break;
		case 2: // In reset the whole time.
			REG_WIFI_NRST = g_oldNrst & ~1u;
			g_host.sleepUs(50000);
			break;
		default: // Also turns the power off. 4: With more time.
		{
			const u32 us = (way == 3 ? 20000 : 300000);
			REG_WIFI_NRST  = g_oldNrst & ~1u;
			REG_WIFI_IFACE = 0;
			REG_WIFI_POWER = 0;
			g_host.sleepUs(us);
			REG_WIFI_IFACE = 1;
			REG_WIFI_POWER = 1;
			g_host.sleepUs(us);
			REG_WIFI_NRST = g_oldNrst | 1u;
			g_host.sleepUs(us);
		}
	}
}

// Leaves the Atheros chip the way it was. It has to start again if it was reset.
static void disconnectBaseband(void)
{
	REG_WIFI_NRST = g_oldNrst & ~1u;
	g_host.sleepUs(10000);
	REG_WIFI_IFACE = g_oldIface;
	REG_WIFI_POWER = g_oldPower;
	g_host.sleepUs(1000);
	REG_WIFI_NRST = g_oldNrst;
}

static bool hasRadio(void)
{
	return g_info.id != 0 && g_info.id != 0xFFFF;
}

static void readState(void)
{
	g_info.rfPins     = rd(W_RF_PINS);
	g_info.rfStatus   = rd(W_RF_STATUS);
	g_info.powerState = rd(W_POWERSTATE);
	g_info.txBusy     = rd(W_TXBUSY);
}

static u32 fail(const DsRadioStep step)
{
	readState();
	dsRadioStop();
	return step;
}

static void nextStep(const DsRadioStep step)
{
	if(g_host.step != NULL) g_host.step(step);
}

static bool hasBaseband(const u32 id)
{
	return id != 0 && id != 0xFF;
}

static bool tryBaseband(DsRadioWay *const way)
{
	wr(W_MODE_RST, 0xFFFF);
	resetMac();
	wr(W_POWER_US, 0);
	g_host.sleepUs(8000);
	wr(W_BB_POWER, 0);

	wr(W_US_COUNTCNT, 1);
	const u32 start = rd(W_US_COUNT0);
	g_host.sleepUs(1000);
	way->clock = rd(W_US_COUNT0) - start;
	wr(W_US_COUNTCNT, 0);

	u32 id = 0, id2 = 0;
	const bool ok = bbRead(0, &id) && bbRead(BB_ID2, &id2);
	way->tried       = true;
	way->iface       = REG_WIFI_IFACE;
	way->nrst        = REG_WIFI_NRST;
	way->rfPins      = rd(W_RF_PINS);
	way->baseband[0] = id;
	way->baseband[1] = id2;
	return ok;
}

u32 dsRadioStart(const DsRadioHost *const host, const u8 *const calibration, const u32 channel)
{
	if(g_on) dsRadioStop();
	g_host = *host;
	g_info = (DsRadioInfo){0};
	g_sending = false;
	g_rfReg9 = 0;
	for(u32 i = 0; i < DS_RADIO_CALIBRATION_SIZE; i++) g_cal[i] = calibration[i];
	for(u32 i = 0; i < 6; i++) g_info.mac[i] = g_cal[CAL_MAC + i];
	g_info.rfType = g_cal[CAL_RF_TYPE];

	nextStep(DS_RADIO_CALIBRATION);
	if(channel < 1 || channel > 13 || !checkCalibration()) return DS_RADIO_CALIBRATION;

	nextStep(DS_RADIO_SWITCH);
	g_oldPower = REG_WIFI_POWER;
	g_oldIface = REG_WIFI_IFACE;
	g_oldNrst  = REG_WIFI_NRST;
	g_on = true;
	connectBaseband(0);

	nextStep(DS_RADIO_ID);
	g_info.id = rd(W_ID);
	if(!hasRadio()) return fail(DS_RADIO_ID);

	nextStep(DS_RADIO_RAM);
	wr(W_MODE_RST, 0xFFFF);
	resetMac();
	wr(W_POWER_US, 0);
	g_host.sleepUs(8000);
	if(!testRam()) return fail(DS_RADIO_RAM);

	nextStep(DS_RADIO_BASEBAND);
	u32 reg = 0xFF, reg1;
	for(u32 i = 0; i < DS_RADIO_NUM_WAYS && !hasBaseband(reg); i++)
	{
		if(i != 0) connectBaseband(i);
		if(!tryBaseband(&g_info.ways[i])) return fail(DS_RADIO_BASEBAND);
		reg = g_info.ways[i].baseband[0];
	}
	g_info.baseband = reg;
	if(!hasBaseband(reg)) return fail(DS_RADIO_BASEBAND);
	if(!bbRead(1, &reg1) || !bbWrite(1, reg1 & 0x7Fu) || !bbWrite(1, reg1)) return fail(DS_RADIO_BASEBAND);
	g_host.sleepUs(40000);

	nextStep(DS_RADIO_RF);
	if(!startRf()) return fail(DS_RADIO_RF);

	nextStep(DS_RADIO_SETTINGS);
	initMac();
	wr(W_BB_MODE, 0x0100);
	for(u32 i = 0; i < BB_REGS; i++) if(!bbWrite(i, g_cal[CAL_BASEBAND + i])) return fail(DS_RADIO_SETTINGS);
	for(u32 i = 0; i < BB_REGS; i++)
	{
		if(!bbRead(i, &reg)) return fail(DS_RADIO_SETTINGS);
		if(reg != g_cal[CAL_BASEBAND + i]) g_info.bbDifferent++;
	}
	if(g_info.bbDifferent > BB_REGS / 2) return fail(DS_RADIO_SETTINGS);
	wrMac(W_MACADDR, g_info.mac);
	wr(W_TX_RETRYLIMIT, 7);
	wr(W_MODE_WEP, 1u<<3 | 2u); // Never sleep.
	if(!setChannel(channel) || !bbWrite(BB_CCA, 0) || !bbWrite(BB_ENERGY, 0x1F)) return fail(DS_RADIO_SETTINGS);

	nextStep(DS_RADIO_RECEIVER);
	return (startMac() ? DS_RADIO_OK : fail(DS_RADIO_RECEIVER));
}

void dsRadioStop(void)
{
	if(!g_on) return;
	g_on = false;
	if(hasRadio())
	{
		wr(W_RXCNT, 0);
		resetMac();
		if(g_info.rfType == 2) rfWrite(0xC008);
		u32 gain;
		if(bbRead(BB_GAIN, &gain)) bbWrite(BB_GAIN, gain | 0x3Fu);
		wr(W_BB_POWER, 0x800D);
		wr(W_POWER_US, 1);
	}
	disconnectBaseband();
}

bool dsRadioCanSend(void)
{
	if(!g_on) return false;
	if(!g_sending) return true;
	if(rd(W_TXBUSY) & TXBIT_LOC3)
	{
		if(g_host.getMs() - g_sendTime < SEND_MS) return false;
		wr(W_TXREQ_RESET, 0xFFFF);
		wr(W_TXBUF_RESET, 0xFFFF);
		g_info.stuck++;
		g_sending = false;
		return true;
	}

	g_sending = false;
	g_info.lastStatus = rd(RAM(TX_START + TX_STATUS));
	if(g_info.lastStatus == 1) g_info.sent++;
	else                       g_info.failed++;
	return true;
}

bool dsRadioSend(const u8 to[6], const void *const data, const u32 size)
{
	if(size == 0 || size > DS_RADIO_MAX_DATA || !dsRadioCanSend()) return false;

	const u32 frame = RAM(TX_START + HEADER_SIZE);
	for(u32 i = 0; i < HEADER_SIZE; i += 2) wr(RAM(TX_START + i), 0);
	wr(RAM(TX_START + TX_RATE), RATE_2MBIT);
	wr(RAM(TX_START + TX_SIZE), IEEE_SIZE + 4 + size + FCS_SIZE);
	wr(frame, FC_DATA);
	wr(frame + 2, 0); // Duration and later the number come from the hardware.
	wrMac(frame + 4, (to != NULL ? to : g_broadcast));
	wrMac(frame + 10, g_info.mac);
	wrMac(frame + 16, g_bssid);
	wr(frame + 22, 0);
	wr(frame + 24, MAGIC);
	wr(frame + 26, size);
	const u8 *const bytes = data;
	for(u32 i = 0; i < size; i += 2) wr(frame + 28 + i, bytes[i] | (i + 1 < size ? (u32)bytes[i + 1]<<8 : 0));

	wr(W_TX_RETRYLIMIT, 0x0707);
	wr(W_TXBUF_LOC3, TX_ENABLE | TX_START / 2);
	wr(W_TXREQ_SET, 0xD);
	g_sendTime = g_host.getMs();
	g_sending  = true;
	return true;
}

static u32 rxWrap(const u32 pos)
{
	return (pos >= RX_END ? pos - (RX_END - RX_START) : pos);
}

static u32 rxRead(const u32 packet, const u32 offset)
{
	return rd(RAM(rxWrap(packet + offset)));
}

static void rxCopy(const u32 packet, const u32 offset, u8 *const out, const u32 size)
{
	for(u32 i = 0; i < size; i += 2)
	{
		const u32 val = rxRead(packet, offset + i);
		out[i] = val;
		if(i + 1 < size) out[i + 1] = val>>8;
	}
}

u32 dsRadioReceive(u8 from[6], void *const data)
{
	if(!g_on) return 0;
	// Not too many at once, the caller has other work.
	for(u32 i = 0; i < 8; i++)
	{
		const u32 pos = rd(W_RXBUF_READCSR) * 2;
		if(rd(W_RXBUF_WRCSR) * 2 == pos) return 0;

		const u32 size = (pos >= RX_START && pos < RX_END ? rxRead(pos, RX_SIZE) : 0);
		if(size == 0 || size > MAX_FRAME)
		{
			// We have lost track, or it did.
			g_info.damaged++;
			startReceiver();
			return 0;
		}

		const u32 frame = HEADER_SIZE;
		u8 bssid[6];
		rxCopy(pos, frame + 16, bssid, 6);
		const u32 dataSize = (size >= IEEE_SIZE + 4 ? rxRead(pos, frame + 26) : 0);
		bool ours = dataSize != 0 && dataSize <= DS_RADIO_MAX_DATA && dataSize + IEEE_SIZE + 4 <= size &&
		            (rxRead(pos, frame) & FC_MASK) == FC_DATA && rxRead(pos, frame + 24) == MAGIC;
		for(u32 j = 0; j < 6; j++) ours = ours && bssid[j] == g_bssid[j];
		if(ours)
		{
			rxCopy(pos, frame + 10, from, 6);
			rxCopy(pos, frame + 28, data, dataSize);
			g_info.received++;
		}
		else g_info.foreign++;

		wr(W_RXBUF_READCSR, rxWrap(pos + ((HEADER_SIZE + size + 3) & ~3u)) / 2);
		if(ours) return dataSize;
	}
	return 0;
}

const DsRadioInfo* dsRadioGetInfo(void)
{
	if(g_on) readState();
	return &g_info;
}
