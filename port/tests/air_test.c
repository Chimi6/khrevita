/* Tag Mode over the local network (runtime/khr_air.c) on a made-up one: packets there and back, cards good and bad, two
 * copies that find each other and swap, with losses and with one that leaves; and whatever bytes one likes. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../runtime/khr_air.h"

static int failed;
#define CHECK(x) ((x) ? (void)0 : (void)(failed = 1, printf("air_test: line %d: %s\n", __LINE__, #x)))

/* --- the network ---------------------------------------------------------------------------------------------------------- */

#define MACHINES 6
#define QUEUE 256
struct KhrNet {
    int open, dead;
    unsigned int in, out;
    struct {
        uint8_t data[KHR_AIR_PACKET_MAX + 1];
        int size;
        KhrNetAddress from;
    } queue[QUEUE];
};
static struct KhrNet nets[MACHINES];
static int opening; /* the machine that opens next */
static unsigned long carried;

static unsigned int dice = 1;
static unsigned int roll(unsigned int n)
{
    dice = dice * 1103515245u + 12345u;
    return (dice >> 16 & 0x7fff) % n;
}

KhrNet *khr_net_open(uint16_t port)
{
    CHECK(port == KHR_AIR_PORT);
    memset(&nets[opening], 0, sizeof nets[opening]);
    nets[opening].open = 1;
    return &nets[opening];
}

void khr_net_close(KhrNet *n)
{
    if (n)
        n->open = 0;
}

static void put(KhrNet *n, KhrNetAddress from, const void *data, unsigned int size)
{
    if (!n->open || n->in - n->out == QUEUE)
        return;
    if (size > sizeof n->queue[0].data)
        size = sizeof n->queue[0].data;
    memcpy(n->queue[n->in % QUEUE].data, data, size);
    n->queue[n->in % QUEUE].size = (int)size;
    n->queue[n->in++ % QUEUE].from = from;
    carried++;
}

static KhrNetAddress address(const KhrNet *n)
{
    const KhrNetAddress a = {(uint32_t)(n - nets) + 1, 9};
    return a;
}

void khr_net_send(KhrNet *n, KhrNetAddress to, const void *data, unsigned int size)
{
    if (to.ip >= 1 && to.ip <= MACHINES && to.port == 9)
        put(&nets[to.ip - 1], address(n), data, size);
}

void khr_net_broadcast(KhrNet *n, const void *data, unsigned int size)
{
    int i;
    for (i = 0; i < MACHINES; i++)
        put(&nets[i], address(n), data, size); /* (its own too, as on a real one) */
}

int khr_net_receive(KhrNet *n, void *data, unsigned int size, KhrNetAddress *from)
{
    int got;
    if (n->dead)
        return -1;
    if (n->in == n->out)
        return 0;
    got = n->queue[n->out % QUEUE].size;
    if (got > (int)size)
        got = (int)size;
    memcpy(data, n->queue[n->out % QUEUE].data, (size_t)got);
    *from = n->queue[n->out++ % QUEUE].from;
    return got ? got : KHR_NET_FOREIGN;
}

int khr_net_random(void *out, unsigned int size)
{
    uint8_t *p = out;
    while (size--)
        *p++ = (uint8_t)roll(256);
    return 1;
}

/* --- cards ---------------------------------------------------------------------------------------------------------------- */

static KhrStation station(int i)
{
    const KhrStation s = {{2, 0, 0, 0, 7, (uint8_t)i}};
    return s;
}

static void make_card(uint8_t *c, int i)
{
    const KhrStation s = station(i);
    memset(c, 0, KHR_AIR_CARD);
    c[0] = 0x21;
    c[0x10] = (uint8_t)('A' + i);
    c[0x12] = 'x';
    c[0x26] = '!';
    memcpy(c + 0x5e, s.id, 6);
    c[0x65] = 10, c[0x67] = 31, c[0x68] = 5, c[0x6b] = 9;
}

static void packets(void)
{
    uint8_t bytes[KHR_AIR_PACKET_MAX + 1] = {0}, card[KHR_AIR_CARD];
    int type;
    unsigned int n;
    make_card(card, 1);
    for (type = KHR_AIR_ASK; type < KHR_AIR_TYPES; type++) {
        KhrAirPacket p = {(uint8_t)type, station(1), station(2), 0x12345678, 0x9abcdef0, card}, q;
        const unsigned int size = khr_air_write(bytes, &p);
        CHECK(size == (type == KHR_AIR_DATA ? 156u : 28u));
        CHECK(khr_air_read(&q, bytes, size) && q.type == type && q.session == p.session && q.value == p.value &&
              !memcmp(&q.from, &p.from, 6) && !memcmp(&q.to, &p.to, 6));
        CHECK(type != KHR_AIR_DATA || !memcmp(q.card, card, sizeof card));
        for (n = 0; n <= KHR_AIR_PACKET_MAX + 1; n++)
            CHECK(n == size || !khr_air_read(&q, bytes, n));
        for (n = 0; n < 8; n++) { /* no byte of the head can be another, but the kind */
            bytes[n] ^= 0x40;
            CHECK(!khr_air_read(&q, bytes, size));
            bytes[n] ^= 0x40;
        }
    }
}

static void cards(void)
{
    static const struct {
        int at, value;
    } bad[] = {{0x64, 2}, {0x65, 11}, {0x66, 32}, {0x67, 32}, {0x68, 6}, {0x6b, 16}, {0x5e, 9}, {0x10, 1}, {0x26, 10}, {2, 0x7f}, {3, 0x3f}};
    const KhrStation s = station(1), nobody = {{0}};
    uint8_t c[KHR_AIR_CARD], out[KHR_AIR_CARD];
    unsigned int i;
    make_card(c, 1);
    CHECK(khr_air_card(out, c, &s) && !memcmp(out, c, sizeof c));
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        make_card(c, 1);
        c[bad[i].at] = (uint8_t)bad[i].value;
        CHECK(!khr_air_card(out, c, &s));
    }
    make_card(c, 1);
    memset(c + 0x5e, 0, 6);
    CHECK(!khr_air_card(out, c, &nobody));
    make_card(c, 1);
    for (i = 0; i < 10; i++)
        c[0x10 + i * 2] = 'n';
    for (i = 0; i < 26; i++)
        c[0x26 + i * 2] = 'm';
    CHECK(khr_air_card(out, c, &s) && !memcmp(out, c, sizeof c)); /* as long as they may be */
    c[0x24] = 'n';
    CHECK(!khr_air_card(out, c, &s)); /* the name runs into the message */
    c[0x24] = 0, c[0x5a] = 'm';
    CHECK(!khr_air_card(out, c, &s)); /* the message into the address */
    make_card(c, 1);
    c[0x16] = 'h', c[0x5c] = 1, c[0x69] = 1, c[0x6c] = 1, c[0x7f] = 1; /* behind the name's end, and in what is not used */
    CHECK(khr_air_card(out, c, &s) && !out[0x16] && !out[0x5c] && !out[0x69] && !out[0x6c] && !out[0x7f]);
}

/* --- machines that do as the game does: by turns a parent and looking, 200 steps each, and sending while linked ------------- */

typedef struct {
    KhrAir air;
    int on, turn, linked, got[MACHINES], cards, came, left;
} Machine;
static Machine machine[MACHINES];
static int strangers; /* somebody else is about, whose cards are not make_card's */

static void begin(int i, unsigned int loss)
{
    const KhrStation s = station(i);
    memset(&machine[i], 0, sizeof machine[i]);
    opening = i;
    machine[i].air.loss = loss;
    CHECK(khr_air_open(&machine[i].air, &s, 5, KHR_AIR_PORT));
    machine[i].on = 1;
}

static void move(int i)
{
    Machine *m = &machine[i];
    KhrAirEvent e;
    uint8_t card[KHR_AIR_CARD];
    if (!m->on)
        return;
    if (m->turn-- == 0) {
        khr_air_idle(&m->air);
        m->linked = 0;
        m->turn = 400;
        if (roll(2))
            khr_air_parent(&m->air);
        else
            khr_air_look(&m->air);
    }
    if (m->air.role == KHR_AIR_LOOKING) {
        KhrStation s;
        khr_air_look(&m->air);
        if (khr_air_found(&m->air, &s))
            khr_air_join(&m->air, &s);
    }
    if (khr_air_step(&m->air) < 0)
        m->on = 0;
    while (khr_air_event(&m->air, &e)) {
        CHECK(e.what != KHR_AIR_NOTHING && e.number >= 0 && e.number <= KHR_AIR_CHILDREN);
        if (e.what == KHR_AIR_GOT) {
            make_card(card, e.station.id[5] % MACHINES);
            uint8_t again[KHR_AIR_CARD];
            CHECK(khr_air_card(again, e.card, &e.station) && !memcmp(again, e.card, sizeof again));
            if (memcmp(card, e.card, sizeof card) == 0 && e.station.id[5] != i)
                m->got[e.station.id[5]]++;
            else
                CHECK(strangers);
            m->cards++;
        }
        m->came += e.what == KHR_AIR_JOINED || e.what == KHR_AIR_CAME;
        m->left += e.what == KHR_AIR_LEFT || e.what == KHR_AIR_LOST;
    }
    make_card(card, i);
    khr_air_send(&m->air, card);
}

/* the steps until every one of `n` has every other's card */
static int swap(int n, unsigned int loss, unsigned int seed)
{
    int i, j, step;
    dice = seed;
    memset(machine, 0, sizeof machine);
    memset(nets, 0, sizeof nets);
    for (i = 0; i < n; i++)
        begin(i, loss);
    for (step = 0; step < 200000; step++) {
        int all = 1;
        for (i = 0; i < n; i++)
            move(i);
        for (i = 0; i < n; i++)
            for (j = 0; j < n; j++)
                all &= i == j || machine[i].got[j] > 0;
        if (all)
            break;
    }
    return step;
}

static void swaps(void)
{
    static const struct {
        int machines;
        unsigned int loss;
    } with[] = {{2, 0}, {2, 20}, {2, 60}, {6, 20}};
    unsigned int k, seed;
    for (k = 0; k < sizeof with / sizeof with[0]; k++) {
        long sum = 0;
        int most = 0;
        for (seed = 1; seed <= 40; seed++) {
            const int steps = swap(with[k].machines, with[k].loss, seed);
            CHECK(steps < 200000);
            sum += steps;
            most = steps > most ? steps : most;
        }
        printf("air_test: %d machines, %u %% lost: all cards after %.1f s on average, %.1f s at most\n", with[k].machines, with[k].loss,
               sum / 40.0 / 60, most / 60.0);
    }
}

/* one goes without a word, or its network does: the other hears of it once, and is not linked any more */
static void leaving(void)
{
    int seed, i;
    for (seed = 1; seed <= 20; seed++) {
        const int gone = seed & 1, other = !gone;
        int came;
        swap(2, 0, (unsigned int)seed);
        CHECK(machine[0].came > 0);
        machine[gone].on = 0;
        if (seed & 2)
            nets[gone].open = 0;
        else
            khr_air_close(&machine[gone].air);
        came = machine[other].came;
        for (i = 0; i < 2000; i++)
            move(other);
        CHECK(machine[other].came == came && machine[other].left <= came);
        CHECK(!machine[other].air.peer[0].used && !machine[other].air.peer[1].used);
        nets[other].dead = 1;
        move(other);
        CHECK(!machine[other].on && !machine[other].air.net);
        khr_air_look(&machine[other].air); /* (nothing without a network) */
        khr_air_parent(&machine[other].air);
        CHECK(khr_air_step(&machine[other].air) == 0);
    }
}

/* Bytes at random, and good packets with some bytes changed, to two that play: only good cards arrive (move checks each), and
 * they still swap. */
static void hostile(void)
{
    const KhrNetAddress evil = {77, 9};
    long n;
    dice = 99;
    memset(machine, 0, sizeof machine);
    memset(nets, 0, sizeof nets);
    strangers = 1;
    begin(0, 0);
    begin(1, 0);
    for (n = 0; n < 2000000; n++) {
        uint8_t b[KHR_AIR_PACKET_MAX + 1], card[KHR_AIR_CARD];
        const int to = (int)roll(2);
        unsigned int size, k;
        KhrAirPacket p;
        make_card(card, 1 + (int)roll(3));
        p.type = (uint8_t)(1 + roll(KHR_AIR_TYPES));
        p.from = roll(2) ? station(!to) : station(3);
        p.to = p.type == KHR_AIR_ASK ? (KhrStation){{255, 255, 255, 255, 255, 255}} : station(to);
        p.session = roll(3) ? machine[roll(2)].air.session : roll(5);
        p.value = roll(3) ? 5 : roll(9);
        p.card = card;
        size = khr_air_write(b, &p);
        if (roll(4) == 0)
            for (k = 0, size = roll(sizeof b + 1); k < size; k++)
                b[k] = (uint8_t)roll(256);
        else
            for (k = roll(4); k; k--)
                b[roll(size)] = (uint8_t)roll(256);
        if (roll(8) == 0)
            size = roll(sizeof b + 1);
        /* from an address of its own; the sender's own address cannot be had without its network */
        put(&nets[to], evil, b, size);
        if (n % 20 == 0) {
            move(0);
            move(1);
        }
    }
    CHECK(machine[0].got[1] > 0 && machine[1].got[0] > 0);
    printf("air_test: 2,000,000 hostile packets: %d and %d cards taken\n", machine[0].cards, machine[1].cards);

    strangers = 0;

    /* and a linked neighbour gone mad: from the link's own address, station and session */
    swap(2, 0, 3);
    for (n = 0; n < 500000; n++) {
        uint8_t raw[KHR_AIR_CARD], out[KHR_AIR_CARD];
        const KhrStation s = station(1);
        unsigned int k;
        make_card(raw, 1);
        for (k = 1 + roll(12); k; k--)
            raw[roll(sizeof raw)] = (uint8_t)roll(256);
        if (khr_air_card(out, raw, &s)) {
            int end = 0;
            while (end < 11 && (out[0x10 + end * 2] | out[0x11 + end * 2]))
                end++;
            CHECK(end <= 10);
            for (end = 0; end < 27 && (out[0x26 + end * 2] | out[0x27 + end * 2]);)
                end++;
            CHECK(end <= 26 && out[0x67] < 32 && out[0x68] < 6 && out[0x65] < 11 && !out[0x6c] && !out[0x70]);
        }
    }
}

int main(void)
{
    packets();
    cards();
    swaps();
    leaving();
    hostile();
    printf("air_test: %s (%lu packets)\n", failed ? "FAILED" : "ok", carried);
    return failed;
}
