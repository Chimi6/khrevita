/* The wireless manager (PXI tag 10), as the ARM7 of a DS answers it (docs/port/avatar_sector.md "Tag Mode"). The Avatar
 * Menu's Tag Mode is its one user (ov015's WH_* helpers): it looks for other DS systems by turns as a parent and by
 * scanning, and rolls for an avatar of its own meanwhile; leaving it waits for the wireless to end, so without answers the
 * screen stays black.
 *
 * A request is a pointer to a buffer: the command in its first halfword, then the arguments; the ARM7 marks the buffer
 * taken (bit 15). The answer goes into the buffer INITIALIZE names, as command, error code and the command's own fields,
 * and a pointer to it over the same tag. Answers wait for the next VBlank, one each (a scan takes that long at least; an
 * answer at once would have the scan's callback scan for ever inside the interrupt).
 *
 * With the setting tag_wifi (on, but in headless runs) other copies of the port on the local network are there to be found
 * (khr_air.c): what the game asks of the wireless is done with them, and what comes from them is told as the ARM7 tells it,
 * in buffers of our own, which the game marks taken in its turn. A card from a server on the internet (khr_online.c, setting
 * tag_online) comes the same way: as a parent the scan finds, which gives its card and says no more. Without either nobody is
 * near: every request succeeds, a scan finds no parent, a parent gets no child. Our own code; the numbers are the SDK's (nitro/wm.h). */
#include "khr_runtime.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "khr_air.h"
#include "khr_hw.h"
#include "khr_online.h"

#define TAG_WM 10
#define TAKEN 0x8000

enum { /* commands */
    INITIALIZE, RESET, END, ENABLE, DISABLE, POWER_ON, POWER_OFF, SET_PARENT_PARAM, START_PARENT, END_PARENT,
    START_SCAN, END_SCAN, START_CONNECT, DISCONNECT, START_MP, SET_MP_DATA, END_MP,
    MEASURE_CHANNEL = 30, START_SCAN_EX = 38
};
enum { READY = 0, STOP = 1, IDLE = 2, SCAN = 5, PARENT = 7, CHILD = 8, MP_PARENT = 9, MP_CHILD = 10 }; /* WMStatus.state */
enum { PARENT_STARTED = 0, PARENT_NOT_FOUND = 4, PARENT_FOUND = 5, CONNECTED = 7, DISCONNECTED = 9, MP_STARTED = 10, SENT = 20,
       RECEIVED = 21 }; /* an answer's state */
enum { FAILED = 1, NOT_SENT = 15 };
enum { PORT_SEND = 129, PORT_RECV = 130 }; /* what comes without a request */

/* WMStatus, in halfwords: what the game's side of the library reads of it */
enum { ST_STATE = 0, ST_MP_FLAG = 0x0c / 2, ST_POWER_SAVE = 0xc6 / 2, ST_CHILDREN = 0x182 / 2, ST_NUMBER = 0x188 / 2 };

#define PENDING 16
static struct {
    uint16_t command, channel;
    uint32_t children;  /* DISCONNECT's */
    uint8_t *found;     /* START_SCAN_EX's buffer and its size */
    uint16_t found_size;
    KhrStation parent;  /* START_CONNECT's */
} pending[PENDING];
static unsigned int head, tail;
static uint16_t *status, *answer; /* WMStatus, the 256-byte answer buffer */

/* --- others on the local network (khr_air.c) --------------------------------------------------------------------------- */

#define TAG_MODE 15 /* its overlay */
#define DATA_PORT 14
#define GAME 0x401259u /* its id among wireless games (func_ov015_02072f4c): another edition's avatars are not for this one */
static KhrAir air;
static KhrStation station;

/* What the ARM7 tells by itself: the message, and behind it the data it points to. Free when the game has marked it taken. */
static struct {
    _Alignas(32) uint16_t message[0x80 / 2];
    uint8_t data[KHR_AIR_CARD];
} told[8];

int khr_tag_wifi(void)
{
    return khr_setting_int("tag_wifi", !khr_headless()) != 0;
}

/* --- somebody whose card a server handed over (khr_online.c) ------------------------------------------------------------ */

enum { NOBODY, JOINING, LINKED };
static struct {
    int link, linked; /* linked: the game counts itself as linked with a caller, until it resets */
    unsigned int ticks, told; /* since the link; times the card was told */
    KhrAirEvent e;
} caller;
static int wireless_up; /* between the game's INITIALIZE and END: its own data stands */

/* Tag Mode's data (ov015): what AddReceivedPlayerCard_020721ec goes by, and the buffer it sends its card from
 * (InitShareBuffers_02072948). */
extern uint8_t *data_ov015_0207e960, *data_ov015_0207e964;

static int tag_mode_there(void)
{
    return wireless_up && khr_overlay_there(TAG_MODE) && data_ov015_0207e960 && data_ov015_0207e964;
}

static const uint8_t *my_card(void)
{
    return tag_mode_there() ? *(uint8_t **)(void *)(data_ov015_0207e964 + 0x94) : NULL;
}

static int balloons_free(void) /* not three of them yet, and none being opened */
{
    return data_ov015_0207e960[4] < 3 && !(data_ov015_0207e960[0xe0] & 4);
}

static int met_already(const KhrStation *s) /* one of the last 30 since Tag Mode began */
{
    int i;
    for (i = 0; i < 30; i++)
        if (memcmp(data_ov015_0207e960 + 6 + i * 6, s->id, 6) == 0)
            return 1;
    return 0;
}

/* The avatars of this visit to Tag Mode, by what the game knows them by (parts and name): a friend in the same room is met on
 * the local network and through the server under two station numbers, and should hang on one balloon. */
#define LOOK 0x26
enum { NEAR = 1, FAR };
static struct {
    uint8_t look[LOOK], way;
} seen[30];
static unsigned int seen_next;

static int seen_before(const uint8_t *card, int way)
{
    unsigned int i;
    for (i = 0; i < sizeof seen / sizeof seen[0]; i++)
        if (seen[i].way == way && memcmp(seen[i].look, card, LOOK) == 0)
            return 1;
    return 0;
}

static void see(const uint8_t *card, int way)
{
    if (seen_before(card, way))
        return;
    memcpy(seen[seen_next].look, card, LOOK);
    seen[seen_next].way = (uint8_t)way;
    seen_next = (seen_next + 1) % (sizeof seen / sizeof seen[0]);
}

int khr_wm_from_server(const unsigned char id[6])
{
    return memcmp(caller.e.station.id, id, sizeof caller.e.station.id) == 0;
}

/* A scan: is there a card to be met now? */
static int caller_found(KhrStation *s)
{
    static uint8_t card[KHR_AIR_CARD];
    if (!khr_online_waiting(s, card) || !tag_mode_there())
        return 0;
    if (met_already(s) || seen_before(card, NEAR)) {
        khr_online_taken();
        return 0;
    }
    return balloons_free();
}

/* Tag Mode comes and goes (khr_overlay.c). Its card carries the DS's MAC address, by which others know whom they have met:
 * here it stands for this run of the program and no longer, and nothing outside Tag Mode sees it (a new game's first avatar
 * parts depend on it). */
void khr_wm_overlay(int id, int loaded)
{
    if (id == TAG_MODE)
        khr_note_reset();
    if (id == TAG_MODE && loaded)
        memset(seen, 0, sizeof seen);
    if (id != TAG_MODE || (loaded && !khr_tag_wifi() && khr_headless()))
        return;
    if (loaded && !(station.id[0] | station.id[1] | station.id[2] | station.id[3] | station.id[4] | station.id[5])) {
        if (!khr_net_random(station.id, sizeof station.id)) {
            memset(station.id, 0, sizeof station.id); /* (then it stays off the network: air_open) */
            return;
        }
        station.id[0] = (uint8_t)((station.id[0] & 0xfc) | 2); /* one machine's, given by nobody */
    }
    if (loaded)
        memcpy(khr_hw_shared + 0xcf4, station.id, sizeof station.id);
    else
        memset(khr_hw_shared + 0xcf4, 0, sizeof station.id);
}

static uint16_t *tell(uint16_t what, uint16_t error)
{
    unsigned int i;
    for (i = 0; i < sizeof told / sizeof told[0]; i++)
        if (!told[i].message[0] || (told[i].message[0] & TAKEN)) {
            memset(&told[i], 0, sizeof told[i]);
            told[i].message[0] = what;
            told[i].message[1] = error;
            return told[i].message;
        }
    return NULL;
}

static void told_it(uint16_t *message)
{
    khr_pxi_reply(TAG_WM, (uint32_t)(uintptr_t)message, 0);
}

static void set32(uint16_t *p, const void *pointer)
{
    const uint32_t v = (uint32_t)(uintptr_t)pointer;
    p[0] = (uint16_t)v;
    p[1] = (uint16_t)(v >> 16);
}

/* A link's news under the request that began it: a child came or left (START_PARENT), our parent took us or is gone, or did
 * not take us (START_CONNECT). The game's library remembers from it who is there. */
static void tell_link(int parent, uint16_t error, uint16_t state, int number, const KhrStation *who)
{
    uint16_t *m = tell(parent ? START_PARENT : START_CONNECT, error);
    if (!m)
        return;
    m[4] = state;
    memcpy(&m[parent ? 5 : 8], who->id, sizeof who->id);
    m[parent ? 8 : 5] = (uint16_t)number;
    m[parent ? 22 : 11] = 0x84; /* the sizes the game asks for (WH_ParentConnect_02074d98) */
    m[parent ? 23 : 12] = 0x80;
    told_it(m);
}

static void tell_card(const KhrAirEvent *e)
{
    uint16_t *m = tell(PORT_RECV, 0);
    uint8_t *data;
    if (!m)
        return; /* (it comes again) */
    data = (uint8_t *)m + 0x80;
    memcpy(data, e->card, KHR_AIR_CARD);
    m[2] = RECEIVED;
    m[3] = DATA_PORT;
    set32(&m[4], data);
    set32(&m[6], data);
    m[8] = KHR_AIR_CARD;
    m[9] = (uint16_t)e->number;
    memcpy(&m[10], e->station.id, sizeof e->station.id);
    told_it(m);
}

static void unlinked(uint16_t state)
{
    status[ST_STATE] = state;
    status[ST_MP_FLAG] = 0;
    status[ST_CHILDREN] = 0;
    status[ST_NUMBER] = 0;
}

/* The game's random numbers (func_0202a9d0): their state. They choose who is a parent and who looks next. */
extern unsigned int data_020604d8;

static void air_open(void)
{
    static int missing;
    /* a test's (tools/tagtest.py): so many in a hundred packets are lost; a port of its own beside other tests */
    const char *loss = getenv("KHR_TAG_LOSS"), *port = getenv("KHR_TAG_PORT");
    air.loss = loss ? (unsigned int)atoi(loss) : 0;
    if (air.net || !khr_tag_wifi() || !station.id[0])
        return;
    if (khr_air_open(&air, &station, GAME, port ? (uint16_t)atoi(port) : KHR_AIR_PORT)) {
        uint32_t stir;
        missing = 0;
        /* Two copies started alike would draw the same numbers, be parents at the same time and never meet. */
        if (khr_net_random(&stir, sizeof stir))
            data_020604d8 ^= stir;
        fprintf(stderr, "khrevita: Tag Mode: on the local network\n");
    } else if (!missing) {
        missing = 1;
        fprintf(stderr, "khrevita: Tag Mode: no local network\n");
    }
}

static void air_close(void)
{
    if (air.net) {
        khr_air_close(&air);
        fprintf(stderr, "khrevita: Tag Mode: off the local network\n");
    }
}

/* The caller's side of the link: it takes us, then says its card a few times, as anybody on air does. Whether the game had it
 * is seen by its list of those it met; when not, it holds that letter already with the same note, or the balloons were taken meanwhile. */
static void caller_vblank(void)
{
    const uint8_t *s = caller.e.station.id;
    int met;
    if (caller.link == JOINING) {
        caller.link = LINKED;
        caller.ticks = caller.told = 0;
        status[ST_STATE] = CHILD;
        status[ST_NUMBER] = 1;
        status[ST_POWER_SAVE] = 1;
        tell_link(0, 0, CONNECTED, 1, &caller.e.station);
        return;
    }
    if (caller.link != LINKED || status[ST_STATE] != MP_CHILD || !tag_mode_there())
        return;
    if (caller.ticks++ % 4 == 0 && caller.told < 15) {
        caller.told++;
        tell_card(&caller.e);
    }
    met = met_already(&caller.e.station);
    if (!met && caller.ticks < 90)
        return;
    if (met || balloons_free()) {
        khr_online_taken();
        see(caller.e.card, FAR);
        fprintf(stderr, "khrevita: Tag Mode: %02x%02x%02x %s through the server (frame %lu)\n", s[3], s[4], s[5],
                met ? "met" : "known already", khr_frame_number());
    }
    caller.link = NOBODY; /* (the game stays in the link until its time is up, as with anybody who has gone quiet) */
}

static void air_vblank(void)
{
    static KhrAirEvent e;
    if (!air.net)
        return;
    if (khr_air_step(&air) < 0) {
        /* the network went: every link with it */
        static const KhrStation nobody;
        const uint16_t was = status[ST_STATE];
        int i;
        fprintf(stderr, "khrevita: Tag Mode: the local network is gone\n");
        caller.link = NOBODY;
        if (was == CHILD || was == MP_CHILD) {
            unlinked(IDLE);
            tell_link(0, 0, DISCONNECTED, 0, &nobody);
        }
        for (i = 1; i <= KHR_AIR_CHILDREN; i++)
            if (status[ST_CHILDREN] >> i & 1)
                tell_link(1, 0, DISCONNECTED, i, &nobody);
        status[ST_CHILDREN] = 0;
        return;
    }
    while (khr_air_event(&air, &e)) {
        const uint8_t *s = e.station.id;
        switch (e.what) {
        case KHR_AIR_JOINED:
            status[ST_STATE] = CHILD;
            status[ST_NUMBER] = (uint16_t)e.number;
            status[ST_POWER_SAVE] = 1; /* (the game asked for it; the library wants to see it) */
            tell_link(0, 0, CONNECTED, e.number, &e.station);
            break;
        case KHR_AIR_REFUSED:
            unlinked(IDLE);
            tell_link(0, FAILED, 0, 0, &e.station);
            break;
        case KHR_AIR_LOST:
            unlinked(IDLE);
            tell_link(0, 0, DISCONNECTED, 0, &e.station);
            break;
        case KHR_AIR_CAME:
            status[ST_CHILDREN] |= (uint16_t)(1u << e.number);
            tell_link(1, 0, CONNECTED, e.number, &e.station);
            break;
        case KHR_AIR_LEFT:
            status[ST_CHILDREN] &= (uint16_t)~(1u << e.number);
            tell_link(1, 0, DISCONNECTED, e.number, &e.station);
            break;
        case KHR_AIR_GOT:
            if ((status[ST_STATE] == MP_PARENT || status[ST_STATE] == MP_CHILD) && !seen_before(e.card, FAR)) {
                see(e.card, NEAR);
                tell_card(&e);
            }
            continue;
        default:
            continue;
        }
        fprintf(stderr, "khrevita: Tag Mode: %02x%02x%02x %s (frame %lu)\n", s[3], s[4], s[5],
                e.what == KHR_AIR_JOINED ? "found, joined" : e.what == KHR_AIR_REFUSED ? "found, did not answer" : e.what == KHR_AIR_CAME ? "came" : "left",
                khr_frame_number());
    }
}

/* The game sends its card to all it is linked with: done with at once, as it sends the same again at every step. */
static void send_data(const uint16_t *r)
{
    const uint32_t *arg = (const uint32_t *)(const void *)r;
    static uint8_t card[KHR_AIR_CARD];
    uint16_t *m;
    if (arg[2] == KHR_AIR_CARD && arg[4] == DATA_PORT) {
        memcpy(card, (const void *)(uintptr_t)arg[1], sizeof card);
        khr_air_send(&air, card);
    }
    if (!(m = tell(PORT_SEND, air.net || caller.linked ? 0 : NOT_SENT)))
        return;
    m[2] = SENT;
    m[3] = (uint16_t)arg[4];
    m[4] = (uint16_t)arg[3];
    set32(&m[8], (const void *)(uintptr_t)arg[1]);
    m[10] = (uint16_t)arg[2];
    set32(&m[14], (const void *)(uintptr_t)arg[6]); /* the callback and its argument */
    set32(&m[16], (const void *)(uintptr_t)arg[7]);
    told_it(m);
}

/* A parent found, as a scan describes it (WMBssDesc): the game looks at the lengths, the game's id and whether it takes
 * children, and hands the whole back to join it. */
static int describe(uint8_t *out, unsigned int size, const KhrStation *parent)
{
    uint16_t *d = (uint16_t *)(void *)out;
    if (!out || size < 0xc0)
        return 0;
    memset(out, 0, 0xc0);
    d[0] = 0xc0 / 2;
    d[1] = 0xff; /* near */
    memcpy(out + 4, parent->id, sizeof parent->id);
    d[0x36 / 2] = 1;    /* channel */
    d[0x3c / 2] = 0x10; /* the game info's length, then the info */
    d[0x40 / 2] = 1;
    d[0x44 / 2] = (uint16_t)GAME;
    d[0x46 / 2] = (uint16_t)(GAME >> 16);
    out[0x4b] = 1; /* takes children */
    d[0x4c / 2] = 0x84;
    d[0x4e / 2] = 0x80;
    return 1;
}

/* --- the requests ------------------------------------------------------------------------------------------------------ */

void khr_wm_request(void *request)
{
    uint16_t *r = request;
    const uint32_t *arg = request;
    const uint16_t command = r[0];
    if (command == INITIALIZE) {
        status = (uint16_t *)(uintptr_t)arg[2];
        answer = (uint16_t *)(uintptr_t)arg[3];
        head = tail = 0;
        memset(told, 0, sizeof told);
    }
    if (command == SET_MP_DATA && (air.net || caller.linked)) {
        send_data(r);
        r[0] |= TAKEN;
        return;
    }
    pending[tail].command = command;
    pending[tail].channel = r[3]; /* MEASURE_CHANNEL's */
    pending[tail].children = command == DISCONNECT ? arg[1] : 0;
    pending[tail].found = command == START_SCAN_EX ? (uint8_t *)(uintptr_t)arg[1] : NULL;
    pending[tail].found_size = r[4];
    if (command == START_CONNECT)
        memcpy(&pending[tail].parent, (const uint8_t *)(uintptr_t)arg[1] + 4, sizeof pending[tail].parent);
    tail = (tail + 1) % PENDING;
    r[0] |= TAKEN;
}

void khr_wm_vblank(void)
{
    uint16_t command;
    khr_online_step(my_card());
    if (!answer)
        return;
    caller_vblank();
    air_vblank();
    if (head == tail)
        return;
    command = pending[head].command;
    memset(answer, 0, 256);
    answer[0] = command;
    switch (command) {
    case INITIALIZE:
    case RESET:
    case ENABLE:
    case POWER_ON:
    case END_SCAN:
    case END_PARENT:
        if (command == RESET && !khr_tag_wifi())
            air_close(); /* (turned off in the settings menu) */
        if (command == RESET && !khr_online_on())
            khr_online_close();
        if (command == INITIALIZE || command == RESET) {
            wireless_up = 1;
            air_open();
            khr_online_open();
        }
        if (command != END_SCAN)
            khr_air_idle(&air);
        caller.link = NOBODY;
        caller.linked = 0;
        unlinked(IDLE);
        break;
    case END:
    case DISABLE:
        air_close();
        khr_online_close();
        wireless_up = 0;
        caller.link = NOBODY;
        caller.linked = 0;
        status[ST_STATE] = READY;
        break;
    case POWER_OFF:
        status[ST_STATE] = STOP;
        break;
    case START_PARENT:
        status[ST_STATE] = PARENT;
        answer[4] = PARENT_STARTED;
        khr_air_parent(&air);
        break;
    case START_MP:
        status[ST_STATE] = status[ST_STATE] == CHILD ? MP_CHILD : MP_PARENT;
        status[ST_MP_FLAG] = air.net != NULL || caller.linked; /* (alone it stays 0, as before the port knew of others: ending takes a reset) */
        answer[2] = MP_STARTED;
        break;
    case END_MP:
        status[ST_STATE] = status[ST_STATE] == MP_CHILD || status[ST_STATE] == CHILD ? CHILD : PARENT;
        status[ST_MP_FLAG] = 0;
        break;
    case START_SCAN:
    case START_SCAN_EX: {
        KhrStation parent;
        status[ST_STATE] = SCAN;
        answer[4] = PARENT_NOT_FOUND;
        khr_air_look(&air);
        if ((khr_air_found(&air, &parent) || caller_found(&parent)) && describe(pending[head].found, pending[head].found_size, &parent)) {
            answer[4] = PARENT_FOUND;
            answer[7] = 1;
            set32(&answer[8], pending[head].found);
        }
        break;
    }
    case MEASURE_CHANNEL:
        answer[4] = pending[head].channel; /* and [5], how busy it is: 0 */
        break;
    case START_CONNECT:
        if (khr_online_waiting(&caller.e.station, caller.e.card) && memcmp(&caller.e.station, &pending[head].parent, sizeof(KhrStation)) == 0) {
            khr_air_idle(&air);
            caller.e.number = 0;
            caller.link = JOINING; /* (the answer comes at the next VBlank) */
            caller.linked = 1;
            head = (head + 1) % PENDING;
            return;
        }
        if (air.net) {
            khr_air_join(&air, &pending[head].parent); /* the answer comes when the parent's does: air_vblank */
            head = (head + 1) % PENDING;
            return;
        }
        answer[1] = FAILED; /* there is nobody */
        break;
    case DISCONNECT:
        khr_air_drop(&air, pending[head].children);
        caller.link = NOBODY;
        if (status[ST_STATE] == CHILD || status[ST_STATE] == MP_CHILD)
            unlinked(IDLE);
        else
            status[ST_CHILDREN] &= (uint16_t)~pending[head].children;
        break;
    case SET_MP_DATA:
        answer[1] = FAILED;
        break;
    default:
        break; /* parameters, beacon notices, lifetimes: taken */
    }
    head = (head + 1) % PENDING;
    khr_pxi_reply(TAG_WM, (uint32_t)(uintptr_t)answer, 0);
}
