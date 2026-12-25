/* Tag Mode between two copies on the local network (khr_air.h; docs/port/avatar_sector.md "Over Wi-Fi").
 *
 * A packet is 28 bytes, and 128 more in DATA: "KhTM", version, kind, size (2), the sender's and the receiver's station (6
 * each), the session (4) and a value (4), little end first. Whoever looks for a parent asks everybody (ASK) and each parent
 * with room answers it alone (HERE); JOIN is said again until YES comes; then both send their cards (DATA) over and over, as
 * the game asks for it at every step, so that a lost one is made good by the next. ALIVE keeps a silent link up, BYE ends
 * it, and so does silence.
 *
 * Nothing from the network is believed: a packet has its kind's exact size; one that belongs to a link comes from the
 * address, station and session of that link; a card is looked over before the game sees it (khr_air_card). All tables have
 * a fixed size, a step takes a limited number of packets, and no answer is longer than what it answers. */
#include "khr_air.h"

#include <string.h>

#define VERSION 1
#define HEADER 28
/* in VBlanks */
#define ASK_EVERY 12
#define FOUND_LASTS 30
#define JOIN_EVERY 6
#define JOIN_FOR 90
#define SEND_EVERY 4
#define ALIVE_EVERY 30
#define SILENCE 180
#define PACKETS_A_STEP 64

static const KhrStation everybody = {{0xff, 0xff, 0xff, 0xff, 0xff, 0xff}};

static int same(const KhrStation *a, const KhrStation *b)
{
    return memcmp(a, b, sizeof *a) == 0;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static unsigned int get16(const uint8_t *p)
{
    return p[0] | (unsigned int)p[1] << 8;
}

unsigned int khr_air_write(uint8_t out[KHR_AIR_PACKET_MAX], const KhrAirPacket *p)
{
    const unsigned int size = HEADER + (p->type == KHR_AIR_DATA ? KHR_AIR_CARD : 0);
    memcpy(out, "KhTM", 4);
    out[4] = VERSION;
    out[5] = p->type;
    out[6] = (uint8_t)size;
    out[7] = (uint8_t)(size >> 8);
    memcpy(out + 8, p->from.id, 6);
    memcpy(out + 14, p->to.id, 6);
    put32(out + 20, p->session);
    put32(out + 24, p->value);
    if (p->type == KHR_AIR_DATA)
        memcpy(out + HEADER, p->card, KHR_AIR_CARD);
    return size;
}

int khr_air_read(KhrAirPacket *p, const uint8_t *data, unsigned int size)
{
    if (size < HEADER || memcmp(data, "KhTM", 4) != 0 || data[4] != VERSION || data[5] < KHR_AIR_ASK || data[5] >= KHR_AIR_TYPES ||
        get16(data + 6) != size || size != HEADER + (data[5] == KHR_AIR_DATA ? KHR_AIR_CARD : 0u))
        return 0;
    p->type = data[5];
    memcpy(p->from.id, data + 8, 6);
    memcpy(p->to.id, data + 14, 6);
    p->session = get32(data + 20);
    p->value = get32(data + 24);
    p->card = p->type == KHR_AIR_DATA ? data + HEADER : NULL;
    return 1;
}

/* A text of at most `max` characters in a field of `max` + 1 that ends in it, with nothing in it that is no character; what
 * is behind its end is cleared. */
static int text(uint8_t *p, int max)
{
    int i;
    for (i = 0; i <= max; i++) {
        const unsigned int c = get16(p + i * 2);
        if (c == 0) {
            memset(p + i * 2, 0, (size_t)(max + 1 - i) * 2);
            return 1;
        }
        if (c < 0x20 || (c >= 0x7f && c < 0xa0) || (c >= 0xd800 && c < 0xe000) || c >= 0xfffe)
            return 0;
    }
    return 0;
}

/* The card (InitPlayerCard_0206f524): the avatar's parts (16 bytes of packed fields), name and message in UTF-16, the MAC
 * address, then a byte each. The game checks most of it itself (IsPlayerCardValid_020736e0), but it looks for the texts'
 * ends without a limit and leaves two of the parts' fields and the unused bytes alone. */
int khr_air_card(uint8_t out[KHR_AIR_CARD], const uint8_t in[KHR_AIR_CARD], const KhrStation *from)
{
    static const KhrStation nobody;
    uint32_t parts;
    memcpy(out, in, KHR_AIR_CARD);
    parts = get32(out);
    if (!text(out + 0x10, 10) || !text(out + 0x26, 26) || memcmp(out + 0x5e, from->id, 6) != 0 || same(from, &nobody))
        return 0;
    if (out[0x64] > 1 || out[0x65] >= 11 || out[0x66] >= 32 || out[0x67] >= 32 || out[0x68] >= 6 || out[0x6b] >= 16)
        return 0;
    if ((parts >> 16 & 0x7f) > 0x60 || (parts >> 23 & 0x7f) > 0x60) /* the second and third accessory */
        return 0;
    out[0x5c] = out[0x5d] = 0; /* the day they met: the receiver's */
    out[0x69] = out[0x6a] = 0;
    memset(out + 0x6c, 0, KHR_AIR_CARD - 0x6c); /* (0x6c: a made-up avatar) */
    return 1;
}

static void say(KhrAir *a, const KhrNetAddress *at, uint8_t type, const KhrStation *to, uint32_t session, uint32_t value,
                const uint8_t *card)
{
    uint8_t bytes[KHR_AIR_PACKET_MAX];
    KhrAirPacket p;
    unsigned int size;
    p.type = type;
    p.from = a->me;
    p.to = *to;
    p.session = session;
    p.value = value;
    p.card = card;
    size = khr_air_write(bytes, &p);
    if (at)
        khr_net_send(a->net, *at, bytes, size);
    else
        khr_net_broadcast(a->net, bytes, size);
}

static void happened(KhrAir *a, int what, int number, const KhrStation *station, const uint8_t *card)
{
    KhrAirEvent *e = &a->event[a->event_in % KHR_AIR_EVENTS];
    const unsigned int waiting = a->event_in - a->event_out;
    /* (a card that finds no room comes again; what happened to a link must be told) */
    if (waiting >= (what == KHR_AIR_GOT ? KHR_AIR_EVENTS / 2 : KHR_AIR_EVENTS))
        return;
    e->what = what;
    e->number = number;
    e->station = *station;
    if (card)
        memcpy(e->card, card, KHR_AIR_CARD);
    a->event_in++;
}

int khr_air_event(KhrAir *a, KhrAirEvent *e)
{
    if (a->event_in == a->event_out)
        return 0;
    *e = a->event[a->event_out++ % KHR_AIR_EVENTS];
    return 1;
}

int khr_air_open(KhrAir *a, const KhrStation *me, uint32_t game, uint16_t port)
{
    const unsigned int loss = a->loss;
    memset(a, 0, sizeof *a);
    a->loss = loss;
    a->me = *me;
    a->game = game;
    a->net = khr_net_open(port);
    if (a->net)
        khr_net_random(&a->dice, sizeof a->dice);
    return a->net != NULL;
}

void khr_air_idle(KhrAir *a)
{
    int i;
    if (!a->net)
        return;
    for (i = 0; i <= KHR_AIR_CHILDREN; i++)
        if (a->peer[i].used) {
            say(a, &a->peer[i].at, KHR_AIR_BYE, &a->peer[i].station, a->session, 0, NULL);
            say(a, &a->peer[i].at, KHR_AIR_BYE, &a->peer[i].station, a->session, 0, NULL); /* (one may be lost) */
        }
    memset(a->peer, 0, sizeof a->peer);
    a->role = KHR_AIR_IDLE;
    a->event_in = a->event_out = 0;
}

void khr_air_close(KhrAir *a)
{
    khr_air_idle(a);
    khr_net_close(a->net);
    a->net = NULL;
}

void khr_air_look(KhrAir *a)
{
    if (!a->net)
        return;
    if (a->role != KHR_AIR_LOOKING) {
        khr_air_idle(a);
        memset(a->found, 0, sizeof a->found);
        a->role = KHR_AIR_LOOKING;
        a->asked = a->tick - ASK_EVERY;
    }
    if (a->tick - a->asked >= ASK_EVERY) {
        a->asked = a->tick;
        say(a, NULL, KHR_AIR_ASK, &everybody, 0, a->game, NULL);
    }
}

int khr_air_found(KhrAir *a, KhrStation *station)
{
    int i, n = 0, pick;
    if (!a->net || a->role != KHR_AIR_LOOKING)
        return 0;
    for (i = 0; i < KHR_AIR_FOUND; i++) {
        if (a->found[i].peer.used && a->tick - a->found[i].peer.heard > FOUND_LASTS)
            a->found[i].peer.used = 0;
        n += a->found[i].peer.used;
    }
    if (!n)
        return 0;
    /* any of them: the game does not ask whether it knows one before it joins, and must not always get the same */
    pick = (int)((a->dice = a->dice * 1103515245u + 12345u) >> 16) % n;
    for (i = 0; i < KHR_AIR_FOUND; i++)
        if (a->found[i].peer.used && pick-- == 0)
            *station = a->found[i].peer.station;
    return 1;
}

void khr_air_parent(KhrAir *a)
{
    if (!a->net)
        return;
    khr_air_idle(a);
    khr_net_random(&a->session, sizeof a->session);
    a->role = KHR_AIR_PARENT;
}

void khr_air_join(KhrAir *a, const KhrStation *parent)
{
    int i;
    if (!a->net)
        return;
    khr_air_idle(a);
    a->role = KHR_AIR_JOINING;
    a->since = a->tick;
    a->sent = a->tick - JOIN_EVERY;
    for (i = 0; i < KHR_AIR_FOUND; i++)
        if (a->found[i].peer.used && same(&a->found[i].peer.station, parent)) {
            a->peer[0] = a->found[i].peer;
            a->session = a->found[i].session;
            return;
        }
    a->since = a->tick - JOIN_FOR; /* (nobody we know: refused at the next step) */
}

void khr_air_send(KhrAir *a, const uint8_t card[KHR_AIR_CARD])
{
    int i;
    if (!a->net || (a->role != KHR_AIR_PARENT && a->role != KHR_AIR_CHILD) || a->tick - a->sent < SEND_EVERY)
        return;
    a->sent = a->tick;
    for (i = 0; i <= KHR_AIR_CHILDREN; i++)
        if (a->peer[i].used)
            say(a, &a->peer[i].at, KHR_AIR_DATA, &a->peer[i].station, a->session, 0, card);
}

void khr_air_drop(KhrAir *a, unsigned int numbers)
{
    int i;
    if (!a->net)
        return;
    for (i = 0; i <= KHR_AIR_CHILDREN; i++)
        if ((numbers >> i & 1) && a->peer[i].used) {
            say(a, &a->peer[i].at, KHR_AIR_BYE, &a->peer[i].station, a->session, 0, NULL);
            a->peer[i].used = 0;
        }
    if ((numbers & 1) && a->role == KHR_AIR_CHILD)
        a->role = KHR_AIR_IDLE;
}

static void lose(KhrAir *a, int number)
{
    const KhrStation station = a->peer[number].station;
    a->peer[number].used = 0;
    if (a->role == KHR_AIR_CHILD)
        a->role = KHR_AIR_IDLE;
    happened(a, number ? KHR_AIR_LEFT : KHR_AIR_LOST, number, &station, NULL);
}

/* the link a packet belongs to: its address, station and session are the link's; -1 when there is none */
static int link_of(const KhrAir *a, const KhrAirPacket *p, const KhrNetAddress *at)
{
    int i;
    for (i = 0; i <= KHR_AIR_CHILDREN; i++)
        if (a->peer[i].used && a->peer[i].at.ip == at->ip && a->peer[i].at.port == at->port && same(&a->peer[i].station, &p->from) &&
            p->session == a->session)
            return i;
    return -1;
}

static void answered(KhrAir *a, const KhrAirPacket *p, const KhrNetAddress *at)
{
    int i, slot = -1;
    for (i = 0; i < KHR_AIR_FOUND; i++) {
        if (a->found[i].peer.used && same(&a->found[i].peer.station, &p->from)) {
            slot = i;
            break;
        }
        if (slot < 0 && (!a->found[i].peer.used || a->tick - a->found[i].peer.heard > FOUND_LASTS))
            slot = i;
    }
    if (slot < 0)
        return;
    a->found[slot].peer.used = 1;
    a->found[slot].peer.station = p->from;
    a->found[slot].peer.at = *at;
    a->found[slot].peer.heard = a->tick;
    a->found[slot].session = p->session;
}

/* a child asks to come in: a place for it, or the one it has */
static void joining(KhrAir *a, const KhrAirPacket *p, const KhrNetAddress *at)
{
    int i = link_of(a, p, at);
    if (i < 0) {
        for (i = 1; i <= KHR_AIR_CHILDREN; i++)
            if (a->peer[i].used && same(&a->peer[i].station, &p->from))
                return; /* that station is here, from another address */
        for (i = 1; i <= KHR_AIR_CHILDREN && a->peer[i].used; i++)
            ;
        if (i > KHR_AIR_CHILDREN)
            return;
        a->peer[i].used = 1;
        a->peer[i].station = p->from;
        a->peer[i].at = *at;
        happened(a, KHR_AIR_CAME, i, &p->from, NULL);
    }
    a->peer[i].heard = a->tick;
    say(a, at, KHR_AIR_YES, &p->from, a->session, (uint32_t)i, NULL);
}

static void hear(KhrAir *a, const KhrAirPacket *p, const KhrNetAddress *at)
{
    static const KhrStation nobody;
    uint8_t card[KHR_AIR_CARD];
    int i, room;
    if (same(&p->from, &a->me) || same(&p->from, &nobody) || same(&p->from, &everybody) ||
        !same(&p->to, p->type == KHR_AIR_ASK ? &everybody : &a->me))
        return;
    switch (p->type) {
    case KHR_AIR_ASK:
        for (i = 1, room = 0; i <= KHR_AIR_CHILDREN; i++)
            room |= !a->peer[i].used;
        if (a->role == KHR_AIR_PARENT && room && p->value == a->game)
            say(a, at, KHR_AIR_HERE, &p->from, a->session, a->game, NULL);
        return;
    case KHR_AIR_HERE:
        if (a->role == KHR_AIR_LOOKING && p->value == a->game)
            answered(a, p, at);
        return;
    case KHR_AIR_JOIN:
        if (a->role == KHR_AIR_PARENT && p->session == a->session && p->value == a->game)
            joining(a, p, at);
        return;
    default:
        break;
    }
    if ((i = link_of(a, p, at)) < 0)
        return;
    a->peer[i].heard = a->tick;
    switch (p->type) {
    case KHR_AIR_YES:
        if (a->role == KHR_AIR_JOINING && p->value >= 1 && p->value <= KHR_AIR_CHILDREN) {
            a->role = KHR_AIR_CHILD;
            a->number = (int)p->value;
            happened(a, KHR_AIR_JOINED, a->number, &p->from, NULL);
        }
        break;
    case KHR_AIR_DATA:
        if (a->role != KHR_AIR_JOINING && khr_air_card(card, p->card, &p->from))
            happened(a, KHR_AIR_GOT, i, &p->from, card);
        break;
    case KHR_AIR_BYE:
        if (a->role == KHR_AIR_JOINING)
            a->since = a->tick - JOIN_FOR;
        else
            lose(a, i);
        break;
    }
}

int khr_air_step(KhrAir *a)
{
    int i, n;
    if (!a->net)
        return 0;
    a->tick++;
    for (n = 0; n < PACKETS_A_STEP; n++) {
        uint8_t bytes[KHR_AIR_PACKET_MAX + 1]; /* (one more: a longer packet is seen to be longer) */
        KhrNetAddress at;
        KhrAirPacket p;
        const int size = khr_net_receive(a->net, bytes, sizeof bytes, &at);
        if (size == 0)
            break;
        if (size < 0) {
            memset(a->peer, 0, sizeof a->peer); /* (nobody to tell) */
            khr_air_close(a);
            return -1;
        }
        if (a->loss && ((a->dice = a->dice * 1103515245u + 12345u) >> 16) % 100 < a->loss)
            continue;
        if (size <= KHR_AIR_PACKET_MAX && khr_air_read(&p, bytes, (unsigned int)size))
            hear(a, &p, &at);
    }
    if (a->role == KHR_AIR_JOINING) {
        if (a->tick - a->since >= JOIN_FOR) {
            const KhrStation parent = a->peer[0].station;
            khr_air_idle(a);
            happened(a, KHR_AIR_REFUSED, 0, &parent, NULL);
        } else if (a->tick - a->sent >= JOIN_EVERY) {
            a->sent = a->tick;
            say(a, &a->peer[0].at, KHR_AIR_JOIN, &a->peer[0].station, a->session, a->game, NULL);
        }
    } else {
        const int silent = a->tick - a->sent >= ALIVE_EVERY;
        for (i = 0; i <= KHR_AIR_CHILDREN; i++) {
            if (!a->peer[i].used)
                continue;
            if (a->tick - a->peer[i].heard > SILENCE)
                lose(a, i);
            else if (silent)
                say(a, &a->peer[i].at, KHR_AIR_ALIVE, &a->peer[i].station, a->session, 0, NULL);
        }
        if (silent)
            a->sent = a->tick;
    }
    return 0;
}
