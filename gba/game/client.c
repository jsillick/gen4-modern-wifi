// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Jake Sillick

// Runs inside of the game and replaces the part of its link code that uses the cable.
//
// The games keep everything about the cable in gLink, which is the same in all of them. LinkMain1() is called once per
// frame by the main loop: It gets one command to send and returns one for each player and the state of the link. This
// does the same but exchanges them with the ARM11 instead of using queues that the interrupts empty and fill.

#include <stdint.h>
#include <stdbool.h>
#include "../include/gen3_proto.h"
#include "../include/gen3_patch.h"

#define REG_KEYINPUT  (*(volatile uint16_t*)0x4000130)
#define REG_KEYCNT    (*(volatile uint16_t*)0x4000132)
#define REG_VCOUNT    (*(volatile uint16_t*)0x4000006)

#define REG_TM_COUNT(t) (*(volatile uint16_t*)(0x4000100 + (t) * 4))
#define REG_TM_CNT(t) (*(volatile uint16_t*)(0x4000102 + (t) * 4))
#define REG_IE        (*(volatile uint16_t*)0x4000200)
#define REG_IF        (*(volatile uint16_t*)0x4000202)
#define REG_IME       (*(volatile uint16_t*)0x4000208)

#define TIMEOUT_LINES (228u * 6) // For one byte, in lines of the display. About 100 ms.
#define TRIES         (4u)
#define RELEASE_READS (12u)
#define RELEASE_LINES (120u)       // About 7.6 ms. The ARM11 can pause for 5 ms.

#define RFU_TRIES     (20u)        // About a second. One failed command is a communication error.
#define RFU_TIMEOUT   (228u * 2)   // Like TIMEOUT_LINES.
#define RFU_PAUSE     (250u)       // Lines between tries, except for the first.
#define MAX_CREDIT    (8u)         // Of the 40 packets in the queue of a child for the parent.
#define MAX_QUEUED    (8u)         // Of 20 (FireRed and LeafGreen) or 32 packets from the parent.
#define EVENT_TICKS   (16u)        // Of 61 us. Pause before the game asks for an event (again).
#define EVENT_LINES   (4u)         // How long to wait for the answer, about 250 us.
#define IRQ_VCOUNT    (4u)
#define TM_START      (0xC3u)      // Counts every 1024 cycles, with interrupt.

enum { START0 = 0, START1, HANDSHAKE, INIT_TIMER, ESTABLISHED }; // Of the game.

typedef struct
{
	uint8_t isMaster; // 0 or 8.
	uint8_t state;
	uint8_t localId;
	uint8_t playerCount;
	uint16_t handshakeBuffer[4];
	uint8_t receivedNothing;
	uint8_t serialIntrCounter;
	uint8_t handshakeAsMaster;
	uint8_t field_F;
	uint8_t hardwareError;
	uint8_t badChecksum;
	uint8_t queueFull;
	uint8_t lag;
	uint16_t checksum;
	uint8_t sendCmdIndex; // We use it for G3Request.seq.
	uint8_t recvCmdIndex;
	uint16_t sendData[8][50];
	uint8_t sendPos, sendCount;
	uint16_t padding1; // Their compiler aligns all structs to 4 bytes.
	uint16_t recvData[4][8][50];
	uint8_t recvPos, recvCount;
	uint16_t padding2;
} Link;
_Static_assert(sizeof(Link) == 0xFC0, "Wrong size.");

extern const G3ClientHeader g_header; // See start.s

static uint32_t readInput(void)
{
	while(1)
	{
		// The other side can write while we read. Only use values that are stable.
		const uint32_t in = REG_KEYINPUT;
		if(REG_KEYINPUT == in) return ~in & G3_MASK;
	}
}

// Returns the value or -1.
static int32_t waitFor(const uint32_t mask, const uint32_t wanted, const uint32_t timeout)
{
	uint32_t line = REG_VCOUNT, lines = 0;
	while(1)
	{
		const uint32_t in = readInput();
		if((in & mask) == wanted) return in;

		const uint32_t now = REG_VCOUNT;
		if(now != line && ++lines >= timeout) return -1;
		line = now;
	}
}

// Ends the exchange and waits until the ARM11 doesn't override the buttons anymore. Otherwise the game would read our data
// as buttons. The time only runs out if the player holds exactly the buttons that look like it.
static void release(const uint32_t last)
{
	REG_KEYCNT = 0;
	uint32_t line = REG_VCOUNT, lines = 0;
	// It has to be different several times: AgbBg writes these registers once per frame, and then our data is gone until
	// the ARM11 looks again.
	for(uint32_t changed = 0; (last & G3_LINK) && changed < RELEASE_READS && lines < RELEASE_LINES;)
	{
		changed = (readInput() != last ? changed + 1 : 0);
		const uint32_t now = REG_VCOUNT;
		if(now != line) lines++;
		line = now;
	}
}

static bool startExchange(const uint32_t enter, const uint32_t timeout)
{
	REG_KEYCNT = enter;
	return waitFor(G3_MASK, G3_ENTERED, timeout) >= 0;
}

// The first one flips the strobe to 1, G3_ENTERED doesn't have it. Returns the byte of the ARM11 or -1.
static int32_t swapByte(uint32_t *const strobe, const uint32_t out, const uint32_t timeout)
{
	*strobe ^= G3_STROBE;
	REG_KEYCNT = G3_LINK | *strobe | out;
	const int32_t in = waitFor(G3_LINK | G3_STROBE, G3_LINK | *strobe, timeout);
	return (in < 0 ? in : (in & 0xFF));
}

static bool tryExchange(const G3Request *const request, G3Reply *const reply)
{
	uint32_t strobe = 0;
	bool ok = startExchange(G3_ENTER, TIMEOUT_LINES);
	for(uint32_t i = 0; i < sizeof(*request) + sizeof(*reply) && ok; i++)
	{
		const int32_t in = swapByte(&strobe, (i < sizeof(*request) ? ((const uint8_t*)request)[i] : 0), TIMEOUT_LINES);
		if(in < 0) ok = false;
		else if(i >= sizeof(*request)) ((uint8_t*)reply)[i - sizeof(*request)] = (uint8_t)in;
	}
	release(readInput());
	return ok && g3Sum(reply, sizeof(*reply) - 1) == reply->sum;
}

static bool exchange(Link *const l, const uint32_t op, const uint16_t *const cmd, const uint32_t tries, G3Reply *const reply)
{
	G3Request request;
	for(uint32_t i = 0; i < G3_WORDS; i++) request.cmd[i] = (cmd != 0 ? cmd[i] : 0);
	request.op       = (uint8_t)op;
	request.seq      = ++l->sendCmdIndex;
	request.reserved = 0;
	request.sum      = g3Sum(&request, sizeof(request) - 1);

	for(uint32_t i = 0; i < tries; i++)
	{
		if(i != 0)
		{
			// Let the ARM11 see that the last try has ended.
			const uint32_t line = REG_VCOUNT;
			while(((REG_VCOUNT + 228 - line) % 228) < 4);
		}
		if(tryExchange(&request, reply)) return true;
	}
	return false;
}

static void clear(Link *const l)
{
	for(uint32_t i = 0; i < sizeof(*l) / 2; i++) ((volatile uint16_t*)l)[i] = 0;
}

uint32_t linkMain1(uint8_t *const advance, uint16_t *const sendCmd, uint16_t *const recvCmds)
{
	const G3Vars *const vars = &g_header.vars;
	Link *const l = (Link*)vars->link;
	G3Reply reply;

	switch(l->state)
	{
		case START0:
			clear(l);
			exchange(l, G3_OP_CLOSE, 0, 1, &reply); // Doesn't matter if this fails.
			l->state = START1;
			break;
		case START1:
			if(*advance == 1)
			{
				clear(l);
				*(volatile uint8_t*)vars->lastSend    = 0;
				*(volatile uint8_t*)vars->lastReceive = 0;
				*(volatile uint8_t*)vars->id          = 0;
				l->state = HANDSHAKE;
			}
			break;
		case HANDSHAKE:
			if(*advance == 2) l->state = START0;
			else
			{
				// If the ARM11 doesn't answer, this looks like a cable without another player.
				const bool ok = exchange(l, *advance == 1 && l->isMaster ? G3_OP_START : G3_OP_OPEN, 0, 1, &reply);
				l->playerCount = (ok ? reply.players : 1);
				l->localId     = (ok ? reply.id : 0);
				l->isMaster    = (l->localId == 0 ? 8 : 0);
				l->field_F     = (l->playerCount > 1);
				*(volatile uint8_t*)vars->id = l->localId;
				if(ok && (reply.flags & G3_CONNECTED)) l->state = ESTABLISHED;
			}
			break;
		case ESTABLISHED:
		{
			const bool ok = exchange(l, G3_OP_DATA, sendCmd, TRIES, &reply);
			for(uint32_t i = 0; i < G3_WORDS; i++) sendCmd[i] = 0;

			const bool data = ok && (reply.flags & G3_DATA);
			for(uint32_t player = 0; player < l->playerCount; player++)
			{
				for(uint32_t i = 0; i < G3_WORDS; i++)
				{
					const uint32_t pos = (vars->wordsFirst ? i * 4 + player : player * G3_WORDS + i);
					recvCmds[pos] = (data ? reply.cmd[player][i] : 0);
				}
			}
			l->receivedNothing = !data;
			l->recvCount       = (ok ? reply.waiting : 0);
			*(volatile uint8_t*)vars->lastReceive = l->recvCount;
			if(!ok || (reply.flags & G3_LOST)) l->hardwareError = 1;
			if(ok && (reply.flags & G3_FULL)) l->queueFull = 1;
			break;
		}
	}
	*advance = 0;

	uint32_t status = l->localId | (uint32_t)l->playerCount<<2 | (l->isMaster ? 0x20 : 0);
	if(l->state == ESTABLISHED) status |= 0x40;
	status |= (uint32_t)l->receivedNothing<<8 | (uint32_t)l->field_F<<9;
	status |= (uint32_t)l->hardwareError<<12 | (uint32_t)l->queueFull<<14;
	return status;
}

uint32_t getMultiplayerId(void)
{
	return *(volatile uint8_t*)g_header.vars.id;
}

// Wireless Adapter. The library of the games for it has several layers, and this replaces the lowest one: The library
// writes a command to txPacket and calls STWI_start_Command(). The answer goes to rxPacket and is passed to a callback.
// Interrupts for each word did that. After some commands the game waits for one from the adapter in the other direction.

enum { ST_SEND = 0, ST_COMPLETE = 4, ST_WAIT = 5 };
enum { ERR_NO_ANSWER = 1, ERR_REFUSED = 3 };
#define RFU_ID        (0x8001u)
#define RFU_HEADER    (0x99660000u)

typedef struct
{
	volatile int32_t state;
	uint8_t reqLength;
	uint8_t reqNext;
	uint8_t reqCommand;
	uint8_t ackLength;
	uint8_t ackNext;
	uint8_t ackCommand;
	uint8_t timer;             // Number of the timer that belongs to the library.
	int32_t timerState;
	volatile uint8_t timerActive;
	volatile uint16_t error;
	volatile uint8_t isMaster; // 0: The game waits for the adapter.
	uint8_t recoveryCount;
	void (*callbackM)(uint32_t command, uint32_t error);
	void (*callbackS)(uint32_t command);
	void (*callbackId)(void);
	uint32_t *txPacket;
	uint32_t *rxPacket;
	volatile uint8_t sending;
} RfuStatus;
_Static_assert(sizeof(RfuStatus) == 0x30, "Wrong size.");

static RfuStatus* rfuStatus(void)
{
	return *(RfuStatus**)g_header.vars.rfuStatus;
}

// About failed tries, the words of RFU_CMD_DEBUG:
//   0: number of failed ones, number of bytes in the first one, KEYINPUT (inverted) at its end (16 bits)
//   1: KEYCNT read back (16 bits), VCOUNT, command
typedef struct { uint32_t words[2]; } RfuDebug;

// Returns the result or -1. The number of words goes to *replyNum.
static int32_t rfuTry(const uint32_t command, const uint32_t number, const uint32_t *const words, const uint32_t num,
                      uint32_t *const reply, uint32_t *const replyNum, RfuDebug *const debug)
{
	uint32_t strobe = 0, sum = G3_SUM_START, replySum = G3_SUM_START, left = 2;
	int32_t result = -1, in = 0;
	bool ok = startExchange(G3_ENTER_RFU, RFU_TIMEOUT);
	uint32_t pos = 0;
	for(uint32_t i = 0; i < RFU_REQUEST_SIZE(num) && ok; i++)
	{
		uint32_t out;
		if(i == 0)                out = command;
		else if(i == 1)           out = number;
		else if(i == 2)           out = num;
		else if(i < 3 + num * 4)  out = ((const uint8_t*)words)[i - 3];
		else                      out = sum & 0xFF;
		sum += out;
		ok = swapByte(&strobe, out, RFU_TIMEOUT) >= 0;
		pos++;
	}
	for(uint32_t i = 0; i < left && ok; i++)
	{
		in = swapByte(&strobe, 0, RFU_TIMEOUT);
		pos++;
		if(in < 0) ok = false;
		else if(i == 0) result = in;
		else if(i == 1)
		{
			*replyNum = in;
			ok = in <= (int32_t)RFU_MAX_WORDS;
			left += in * 4;
		}
		else ((uint8_t*)reply)[i - 2] = (uint8_t)in;
		replySum += in;
	}
	if(ok) ok = swapByte(&strobe, 0, RFU_TIMEOUT) == (int32_t)(replySum & 0xFF);
	const uint32_t last = readInput();
	if(!ok)
	{
		if((debug->words[0] & 0xFF) == 0)
		{
			debug->words[0] = pos<<8 | last<<16;
			debug->words[1] = REG_KEYCNT | (REG_VCOUNT & 0xFFu)<<16 | command<<24;
		}
		debug->words[0]++;
	}
	release(last);
	return (ok ? result : -1);
}

// This code runs in the main program and in interrupts, and an exchange can't be interrupted by another one. Only the
// interrupt that restarts the sound is allowed, because it can't wait. The game allows it in all others, too.
static uint32_t blockInterrupts(void)
{
	const uint32_t ime = REG_IME;
	REG_IME = 0;
	const uint32_t ie = REG_IE;
	REG_IE  = ie & IRQ_VCOUNT;
	REG_IME = ime;
	return ie;
}

static void allowInterrupts(const uint32_t ie)
{
	const uint32_t ime = REG_IME;
	REG_IME = 0;
	REG_IE  = ie;
	REG_IME = ime;
}

// If the ARM11 is busy, this gives up to not stop the game.
static bool rfuHasEvent(void)
{
	const uint32_t ie = blockInterrupts();
	REG_KEYCNT = G3_ENTER_EVENT;
	uint32_t in, line = REG_VCOUNT, lines = 0;
	do
	{
		in = readInput();
		const uint32_t now = REG_VCOUNT;
		if(now != line) lines++;
		line = now;
	} while(in != G3_EVENT_NONE && in != G3_EVENT_READY && lines < EVENT_LINES);
	if(lines >= EVENT_LINES)
	{
		// The answer can come in this moment. Then the game must not read it as buttons.
		REG_KEYCNT = 0;
		line = REG_VCOUNT;
		while(((REG_VCOUNT + 228 - line) % 228) < 2);
		in = readInput();
		if(in != G3_EVENT_NONE && in != G3_EVENT_READY) in = 0;
	}
	release(in);
	allowInterrupts(ie);
	return in == G3_EVENT_READY;
}

static void waitLines(const uint32_t num)
{
	uint32_t line = REG_VCOUNT;
	for(uint32_t lines = 0; lines < num;)
	{
		const uint32_t now = REG_VCOUNT;
		if(now != line) lines++;
		line = now;
	}
}

static int32_t rfuExchange(const uint32_t command, const uint32_t *const words, const uint32_t num,
                           uint32_t *const reply, uint32_t *const replyNum)
{
	uint32_t ie = blockInterrupts();
	volatile uint8_t *const number = (volatile uint8_t*)g_header.vars.rfuNumber;
	const uint32_t cur = (*number + 1) & 0xFF;
	*number = (uint8_t)cur;
	int32_t result = -1;
	RfuDebug debug;
	debug.words[0] = 0;
	for(uint32_t i = 0; i < RFU_TRIES && result < 0; i++)
	{
		if(i != 0)
		{
			// On the consoles all tries fail sometimes, while the next command works. So give everything a chance to
			// continue. The library ignores its timer while it's sending.
			if(i > 1) allowInterrupts(ie);
			waitLines(i > 1 ? RFU_PAUSE : 4);
			if(i > 1) ie = blockInterrupts();
		}
		result = rfuTry(command, cur, words, num, reply, replyNum, &debug);
	}
	if(debug.words[0] != 0)
	{
		if(result < 0)
		{
			allowInterrupts(ie);
			waitLines(RFU_PAUSE);
			ie = blockInterrupts();
		}
		const uint32_t next = (cur + 1) & 0xFF;
		*number = (uint8_t)next;
		uint32_t unused[RFU_MAX_WORDS], unusedNum;
		RfuDebug other;
		other.words[0] = 0;
		rfuTry(RFU_CMD_DEBUG, next, debug.words, 2, unused, &unusedNum, &other);
	}
	allowInterrupts(ie);
	return result;
}

static void rfuStopTimer(const RfuStatus *const s)
{
	REG_TM_CNT(s->timer)   = 0;
	REG_TM_COUNT(s->timer) = 0;
}

static void rfuStartTimer(const RfuStatus *const s)
{
	const uint16_t ime = REG_IME;
	REG_IME = 0;
	rfuStopTimer(s);
	REG_IF = 8u<<s->timer; // An old one from a long exchange would come immediately.
	REG_TM_COUNT(s->timer) = 0x10000u - EVENT_TICKS;
	REG_TM_CNT(s->timer)   = TM_START;
	REG_IE |= 8u<<s->timer;
	REG_IME = ime;
}

// Instead of AgbRFU_checkID().
uint32_t rfuCheckId(void)
{
	if(REG_IME == 0) return ~0u;
	uint32_t reply[RFU_MAX_WORDS], num;
	RfuStatus *const s = rfuStatus();
	rfuStopTimer(s);
	s->state = ST_SEND;
	const int32_t result = rfuExchange(RFU_CMD_HELLO, 0, 0, reply, &num);
	return (result == RFU_OK ? RFU_ID : 0);
}

// Instead of STWI_start_Command(). Calls the callback before it returns.
uint32_t rfuStartCommand(void)
{
	RfuStatus *const s = rfuStatus();
	const uint32_t command = s->reqCommand;
	s->txPacket[0] = RFU_HEADER | (uint32_t)s->reqLength<<8 | command;

	uint32_t num = 0;
	const int32_t result = rfuExchange(command, &s->txPacket[1], s->reqLength, &s->rxPacket[1], &num);
	s->state = ST_COMPLETE;
	if(result < 0) s->error = ERR_NO_ANSWER;
	else
	{
		s->ackCommand  = (result == RFU_OK ? command | 0x80 : 0xEE);
		s->ackLength   = (uint8_t)num;
		s->rxPacket[0] = RFU_HEADER | num<<8 | s->ackCommand;
		if(result != RFU_OK) s->error = ERR_REFUSED;
		else if(rfuIsWait(command))
		{
			s->isMaster  = 0;
			s->state     = ST_WAIT;
			s->reqLength = 0;
		}
	}
	s->sending = 0;
	if(s->callbackM != 0) s->callbackM(command, s->error);
	// Only now, because the game sends the next commands when there is an event.
	if(s->isMaster == 0 && s->state == ST_WAIT) rfuStartTimer(s);
	return 0;
}

// Instead of STWI_intr_timer(), the interrupt handler.
void rfuTimer(void)
{
	RfuStatus *const s = rfuStatus();
	rfuStopTimer(s);
	if(s->isMaster || s->state != ST_WAIT || s->sending) return;

	// Each packet from the parent allows a child to send one, and it also counts them while it's loading something. Then it
	// doesn't stop when nothing arrives anymore, and gets a communication error because its queue is full. This happened
	// when Wi-Fi was gone for less than a second. The game keeps commands that it isn't allowed to send yet.
	volatile uint8_t *const credit = (volatile uint8_t*)g_header.vars.rfuSendCount;
	if(*credit > MAX_CREDIT) *credit = MAX_CREDIT;

	// The game reads one per frame from its queue, but the interrupt also fills it while the game is busy. It gets a
	// communication error when it's full.
	const bool full = *(const volatile uint8_t*)g_header.vars.rfuQueue >= MAX_QUEUED;
	uint32_t reply[RFU_MAX_WORDS], num = 0;
	const int32_t event = (!full && rfuHasEvent() ? rfuExchange(RFU_CMD_EVENT, 0, 0, reply, &num) : 0);
	if(event <= 0)
	{
		rfuStartTimer(s); // Asks again later. Starting from now, so the game always gets some time.
		return;
	}

	s->rxPacket[0] = RFU_HEADER | num<<8 | (uint32_t)event;
	if(num != 0) s->rxPacket[1] = reply[0];
	s->reqCommand = (uint8_t)event;
	s->reqLength  = (uint8_t)num;
	s->ackCommand = (uint8_t)(event | 0x80);
	s->isMaster   = 1;
	s->state      = ST_SEND;
	if(s->callbackS != 0) s->callbackS(num<<8 | (uint32_t)event);
}

// Instead of SetLinkErrorBuffer(), which the game calls once before it shows a communication error and forgets everything.
// The ARM11 can show the reason.
void rfuSetError(const uint32_t status, const uint32_t sendCount, const uint32_t receiveCount, const uint32_t disconnected)
{
	typedef struct { uint32_t status; uint8_t receiveCount, sendCount, disconnected; } ErrorBuffer;
	volatile ErrorBuffer *const buf = (volatile ErrorBuffer*)g_header.vars.rfuError;
	buf->status       = status;
	buf->sendCount    = (uint8_t)sendCount;
	buf->receiveCount = (uint8_t)receiveCount;
	buf->disconnected = (uint8_t)disconnected;

	const volatile uint16_t *const game = (const volatile uint16_t*)g_header.vars.rfuGame; // struct RfuManager.
	const uint32_t words[2] = {game[0xA / 2] | (uint32_t)game[4 / 2]<<16, game[0x10 / 2] | (uint32_t)game[0x12 / 2]<<16};
	uint32_t reply[RFU_MAX_WORDS], num;
	rfuExchange(RFU_CMD_ERROR, words, 2, reply, &num);
}
