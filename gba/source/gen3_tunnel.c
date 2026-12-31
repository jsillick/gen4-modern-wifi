// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Jake Sillick

// See gen3_proto.h. This has no dependencies, so it also runs in the tests for the PC.
// The game and the network side must not run at the same time.

#include "gen3_tunnel.h"

#define SEND_MS       (16u)    // While something is not acknowledged.
#define IDLE_MS       (100u)   // Otherwise, if the link is open or was open recently.
#define SEEN_MS       (2000u)  // How long a waiting player stays visible.
#define LOST_MS       (10000u)
#define CABLE_MS      (1000u)  // Between two G3CablePackets.
#define GONE_MS       (3000u)  // Time for the game to close the link after the other one did.
#define FLUSH_MS      (2000u)  // Time to deliver the last commands before the link can be opened again.

static uint16_t *getCmd(G3Tunnel *t, uint32_t player, uint32_t num)
{
    return t->queue[player][num & (G3_QUEUE - 1)];
}

static void copyCmd(uint16_t *dst, const uint16_t *src)
{
    for(uint32_t i = 0; i < G3_WORDS; i++) dst[i] = (src != 0 ? src[i] : 0);
}

static bool isEmpty(const uint16_t *cmd)
{
    uint32_t all = 0;
    for(uint32_t i = 0; i < G3_WORDS; i++) all |= cmd[i];
    return all == 0;
}

static bool addOwn(G3Tunnel *t, const uint16_t *cmd)
{
    if(t->own - t->delivered >= G3_QUEUE || t->own - t->acked >= G3_QUEUE) return false;
    copyCmd(getCmd(t, 0, t->own++), cmd);
    t->send = true;
    return true;
}

// Answers commands of the other console if the game has sent less.
static void fill(G3Tunnel *t)
{
    while((int32_t)(t->theirs - t->own) > 0 && addOwn(t, 0));

    if(!t->gone) return;
    // Nobody will answer ours.
    t->acked = t->own;
    while((int32_t)(t->own - t->theirs) > 0 && t->theirs - t->delivered < G3_QUEUE) copyCmd(getCmd(t, 1, t->theirs++), 0);
}

static void skipEmpty(G3Tunnel *t)
{
    while(t->delivered != t->own && t->delivered != t->theirs &&
          isEmpty(getCmd(t, 0, t->delivered)) && isEmpty(getCmd(t, 1, t->delivered))) t->delivered++;
}

static void setGone(G3Tunnel *t)
{
    if(t->gone) return;
    t->gone = true;
    t->goneTime = t->now;
    fill(t);
}

static void connect(G3Tunnel *t)
{
    t->state  = G3_ST_CONNECTED;
    t->paired = t->otherSession;
    t->own = t->theirs = t->delivered = t->acked = 0;
    t->gone = t->full = false;
    t->send = true;
}

static bool isOtherWaiting(const G3Tunnel *t)
{
    return t->known && t->otherState == G3_ST_OPEN && t->now - t->otherTime < SEEN_MS;
}

void g3Init(G3Tunnel *t, uint32_t random1, uint32_t random2)
{
    for(uint32_t i = 0; i < sizeof(*t); i++) ((uint8_t *)t)[i] = 0;
    t->console = random1;
    t->session = random2 | 1;
}

void g3Game(G3Tunnel *t, const G3Request *request, G3Reply *reply)
{
    for(uint32_t i = 0; i < sizeof(*reply); i++) ((uint8_t *)reply)[i] = 0;
    reply->players = 1;

    if(request->op == G3_OP_CLOSE)
    {
        if(t->state != G3_ST_CLOSED)
        {
            t->state = G3_ST_CLOSED;
            t->closeTime = t->now;
            t->send = true;
        }
    }
    else if(request->op == G3_OP_OPEN || request->op == G3_OP_START)
    {
        if(t->state == G3_ST_CLOSED)
        {
            // The other game can still need our last commands.
            const bool flushed = t->paired == 0 || t->gone || t->acked == t->own || t->now - t->closeTime >= FLUSH_MS;
            if(flushed)
            {
                t->state   = G3_ST_OPEN;
                t->session += 2; // Never 0.
                t->paired  = 0;
                t->send    = true;
            }
        }
        if(t->state == G3_ST_OPEN && isOtherWaiting(t))
        {
            reply->players = 2;
            reply->id = t->otherConsole < t->console;
            if(request->op == G3_OP_START && reply->id == 0) connect(t);
        }
    }
    else if(request->op == G3_OP_DATA && t->state == G3_ST_CONNECTED)
    {
        // Empty ones are only needed as an answer. fill() does that.
        if(!isEmpty(request->cmd) && !addOwn(t, request->cmd)) t->full = true;
        fill(t);
        skipEmpty(t);
    }

    if(t->state != G3_ST_CONNECTED)
    {
        if(request->op == G3_OP_DATA) reply->flags = G3_LOST;
        return;
    }

    reply->flags   = G3_CONNECTED;
    reply->players = 2;
    reply->id      = t->otherConsole < t->console;
    if(request->op == G3_OP_DATA)
    {
        if(t->delivered != t->own && t->delivered != t->theirs)
        {
            reply->flags |= G3_DATA;
            copyCmd(reply->cmd[reply->id], getCmd(t, 0, t->delivered));
            copyCmd(reply->cmd[reply->id ^ 1], getCmd(t, 1, t->delivered));
            t->delivered++;
            skipEmpty(t);
        }
        uint32_t waiting = 0;
        for(uint32_t i = t->delivered; i != t->own && i != t->theirs; i++)
        {
            if(!isEmpty(getCmd(t, 0, i)) || !isEmpty(getCmd(t, 1, i))) waiting++;
        }
        reply->waiting = (waiting > 255 ? 255 : waiting);

        const bool lost = t->now - t->otherTime >= LOST_MS;
        const bool late = t->gone && waiting == 0 && t->now - t->goneTime >= GONE_MS;
        if(lost || late) reply->flags |= G3_LOST;
        if(t->full) reply->flags |= G3_FULL;
    }
}

#define STUCK_POLLS (500u)

// Between two exchanges KEYCNT is 0, but we can miss that: AgbBg writes the button registers once per frame, and then
// the game thinks that we have seen it. So this finds a new exchange without it.
static bool isNewStart(G3Tunnel *t, uint32_t in)
{
    t->same = (in == t->last ? t->same + 1 : 0);
    t->last = in;
    if(in != G3_ENTER && in != G3_ENTER_RFU && in != G3_ENTER_EVENT) return false;
    if(t->isEvent) return in != G3_ENTER_EVENT;
    if(t->isRfu ? rfuIsDone(&t->rfu, t->pos) : t->pos >= sizeof(G3Request) + sizeof(G3Reply)) return true;

    // These are also valid bytes. But a byte always flips the strobe, so it can't look like this for long.
    return t->pos != 0 && ((in ^ t->out) & G3_STROBE) == 0 && in != t->lastByte && t->same == STUCK_POLLS;
}

bool g3Step(G3Tunnel *t, uint32_t keycnt, uint32_t *pressed)
{
    const uint32_t in = keycnt & G3_MASK;
    if((in & G3_LINK) == 0)
    {
        if(t->linked && t->isRfu) rfuEnd(&t->rfu, t->pos);
        t->linked = false;
        return false;
    }

    if(t->linked && isNewStart(t, in))
    {
        rfuNote(&t->rfu, t->rfu.now, RFU_LOG_MISSED, t->pos);
        t->linked = false;
    }

    if(!t->linked)
    {
        if(in != G3_ENTER && in != G3_ENTER_RFU && in != G3_ENTER_EVENT) return false;
        t->linked = true;
        t->isRfu   = (in == G3_ENTER_RFU);
        t->isEvent = (in == G3_ENTER_EVENT);
        t->last = in;
        t->same = 0;
        t->pos = 0;
        t->out = G3_ENTERED;
    }
    else if(((in ^ t->out) & G3_STROBE) != 0)
    {
        uint32_t data = 0;
        const uint32_t pos = t->pos++;
        t->lastByte = in;
        if(t->isRfu) data = rfuByte(&t->rfu, pos, in & 0xFF);
        else if(pos < sizeof(G3Request))
        {
            // Compare instead of writing directly to know if this is the same request again.
            uint8_t *buf = t->incoming;
            buf[pos] = in;
            if(t->pos == sizeof(G3Request))
            {
                bool same = true;
                for(uint32_t i = 0; i < sizeof(G3Request); i++) if(((uint8_t *)&t->request)[i] != buf[i]) same = false;
                const bool valid = g3Sum(buf, sizeof(G3Request) - 1) == buf[sizeof(G3Request) - 1];
                if(valid && !same)
                {
                    for(uint32_t i = 0; i < sizeof(G3Request); i++) ((uint8_t *)&t->request)[i] = buf[i];
                    g3Game(t, &t->request, &t->reply);
                    t->reply.sum = g3Sum(&t->reply, sizeof(t->reply) - 1);
                }
                if(!valid) t->pos = sizeof(G3Request) + sizeof(G3Reply); // The game sees a wrong sum and tries again.
            }
        }
        else if(pos < sizeof(G3Request) + sizeof(G3Reply)) data = ((uint8_t *)&t->reply)[pos - sizeof(G3Request)];
        t->out = G3_LINK | (in & G3_STROBE) | data;
    }

    // Always the current answer, because we can miss that it's a new question.
    if(t->isEvent) t->out = (rfuHasEvent(&t->rfu) ? G3_EVENT_READY : G3_EVENT_NONE);

    *pressed = t->out;
    return true;
}

uint32_t g3Send(G3Tunnel *t, uint32_t now, G3Packet *p)
{
    t->now = now;
    if(t->cableOnly && now - t->cableTime >= CABLE_MS)
    {
        t->cableTime = now;
        *(G3CablePacket *)p = (G3CablePacket){G3_CABLE_MAGIC, t->console};
        return sizeof(G3CablePacket);
    }
    const bool active = t->state != G3_ST_CLOSED || now - t->closeTime < FLUSH_MS;
    if(!active && !t->send) return 0;

    const uint32_t waiting = (t->paired != 0 && !t->gone ? t->own - t->acked : 0);
    if(!t->send && now - t->sendTime < (waiting != 0 ? SEND_MS : IDLE_MS)) return 0;
    t->send = false;
    t->sendTime = now;

    p->magic    = G3_PACKET_MAGIC;
    p->console  = t->console;
    p->session  = t->session;
    p->other    = t->paired;
    p->ack      = t->theirs;
    p->first    = t->acked;
    p->state    = t->state;
    p->count    = (waiting > G3_MAX_SEND ? G3_MAX_SEND : waiting);
    p->reserved = 0;
    p->total    = t->own;
    for(uint32_t i = 0; i < p->count; i++) copyCmd(p->cmd[i], getCmd(t, 0, t->acked + i));
    return G3_PACKET_HEADER + p->count * sizeof(p->cmd[0]);
}

void g3Receive(G3Tunnel *t, uint32_t now, const G3Packet *p, uint32_t size)
{
    t->now = now;
    if(size == sizeof(G3CablePacket) && p->magic == G3_CABLE_MAGIC && p->console != t->console) rfuCableSeen(&t->rfu, now);
    if(size < G3_PACKET_HEADER || p->magic != G3_PACKET_MAGIC || p->console == t->console ||
       p->count > G3_MAX_SEND || size != G3_PACKET_HEADER + p->count * sizeof(p->cmd[0])) return;

    // Stay with the other player, if there are more consoles.
    if(t->known && p->console != t->otherConsole && (t->state == G3_ST_CONNECTED || now - t->otherTime < SEEN_MS)) return;
    if(t->known && p->console == t->otherConsole && (int32_t)(p->session - t->otherSession) < 0 &&
       now - t->otherTime < SEEN_MS) return; // Late. After a while it was a restart.

    t->known = true;
    t->otherConsole = p->console;
    t->otherSession = p->session;
    t->otherState   = p->state;
    t->otherTime    = now;

    if(t->state == G3_ST_OPEN && p->state == G3_ST_CONNECTED && p->other == t->session && p->console < t->console) connect(t);
    if(t->paired == 0) return;

    if(p->session != t->paired)
    {
        setGone(t);
        return;
    }
    if(p->other != t->session) return; // Has not seen that we are connected yet.
    if(t->gone) return;

    if((int32_t)(p->ack - t->acked) > 0 && (int32_t)(t->own - p->ack) >= 0) t->acked = p->ack;

    for(uint32_t i = 0; i < p->count; i++)
    {
        if(p->first + i != t->theirs) continue;
        if(t->theirs - t->delivered >= G3_QUEUE) break;
        copyCmd(getCmd(t, 1, t->theirs++), p->cmd[i]);
        t->send = true;
    }
    fill(t);
    // Nobody reads them anymore.
    if(t->state == G3_ST_CLOSED) t->delivered = t->theirs;

    // It keeps sending for a moment after it was closed. Wait for its last commands.
    if(p->state == G3_ST_CLOSED && t->state == G3_ST_CONNECTED && p->total == t->theirs) setGone(t);
}
