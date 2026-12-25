/* What two copies say to each other in Tag Mode over the local network (docs/port/avatar_sector.md "Over Wi-Fi"): the
 * part of the DS's wireless that Tag Mode uses, a parent that children find, join and leave, and one kind of data, the
 * avatar card. The wireless manager (khr_wm.c) hands the game what comes of it. Our own code. */
#ifndef KHR_AIR_H
#define KHR_AIR_H

#include <stdint.h>

#include "../host/net.h"

#define KHR_AIR_PORT 27259 /* UDP */
#define KHR_AIR_CARD 0x80  /* what the game sends at once: the card, 0x70 bytes, and zeros */
#define KHR_AIR_CHILDREN 3 /* as many as the game's parent takes */
#define KHR_AIR_PACKET_MAX (28 + KHR_AIR_CARD)

/* A station is a machine in Tag Mode: six bytes that stand for a DS's MAC address, made up anew at each start of the program. */
typedef struct {
    uint8_t id[6];
} KhrStation;

enum { KHR_AIR_ASK = 1, KHR_AIR_HERE, KHR_AIR_JOIN, KHR_AIR_YES, KHR_AIR_DATA, KHR_AIR_ALIVE, KHR_AIR_BYE, KHR_AIR_TYPES };
typedef struct {
    uint8_t type;
    KhrStation from, to; /* to: all 0xff in ASK, which goes to everybody */
    uint32_t session;    /* the parent's, made up when it starts; 0 in ASK */
    uint32_t value;      /* ASK, HERE, JOIN: the game's id (ggid); YES: the child's number, 1 to 3 */
    const uint8_t *card; /* DATA */
} KhrAirPacket;
/* The packet's bytes, their number; and back: 0 unless the bytes are one of ours, whole, of the length its kind has. */
unsigned int khr_air_write(uint8_t out[KHR_AIR_PACKET_MAX], const KhrAirPacket *p);
int khr_air_read(KhrAirPacket *p, const uint8_t *data, unsigned int size);
/* A card from the network: 0 when it is not one the game could have sent from that station. What the game does not use of a
 * good one is cleared. */
int khr_air_card(uint8_t out[KHR_AIR_CARD], const uint8_t in[KHR_AIR_CARD], const KhrStation *from);

typedef struct {
    enum { KHR_AIR_NOTHING, KHR_AIR_JOINED, KHR_AIR_REFUSED, KHR_AIR_LOST, KHR_AIR_CAME, KHR_AIR_LEFT, KHR_AIR_GOT } what;
    int number; /* the other's: 0 the parent, 1 to 3 a child; JOINED: our own */
    KhrStation station;
    uint8_t card[KHR_AIR_CARD];
} KhrAirEvent;

typedef struct {
    KhrStation station;
    KhrNetAddress at;
    int used;
    unsigned int heard; /* the tick */
} KhrAirPeer;

#define KHR_AIR_FOUND 8
#define KHR_AIR_EVENTS 16
typedef struct {
    KhrNet *net;
    KhrStation me;
    uint32_t game, session;
    enum { KHR_AIR_IDLE, KHR_AIR_LOOKING, KHR_AIR_PARENT, KHR_AIR_JOINING, KHR_AIR_CHILD } role;
    unsigned int tick, since, asked, sent;
    int number;
    struct {
        KhrAirPeer peer;
        uint32_t session;
    } found[KHR_AIR_FOUND];
    KhrAirPeer peer[1 + KHR_AIR_CHILDREN]; /* 0: our parent; 1 to 3: our children */
    KhrAirEvent event[KHR_AIR_EVENTS];
    unsigned int event_in, event_out;
    unsigned int loss, dice; /* a test's: so many in a hundred packets are lost */
} KhrAir;

/* Opens the network as `me` for the game `game`, on KHR_AIR_PORT but in tests; 0 when there is none. The rest does nothing then. */
int khr_air_open(KhrAir *a, const KhrStation *me, uint32_t game, uint16_t port);
void khr_air_close(KhrAir *a);
/* Once a VBlank: hears, answers, and says what is due. -1 when the network has gone (the links with it). */
int khr_air_step(KhrAir *a);
/* The next thing that happened; 0 when nothing did. */
int khr_air_event(KhrAir *a, KhrAirEvent *e);

void khr_air_look(KhrAir *a);                      /* asks who is there, for as long as it is called */
int khr_air_found(KhrAir *a, KhrStation *station); /* one of the parents that answered lately */
void khr_air_parent(KhrAir *a);
void khr_air_join(KhrAir *a, const KhrStation *parent); /* JOINED or REFUSED follows */
void khr_air_send(KhrAir *a, const uint8_t card[KHR_AIR_CARD]); /* to the parent or to every child */
void khr_air_drop(KhrAir *a, unsigned int numbers); /* these (a bit each) are told to go */
void khr_air_idle(KhrAir *a);                      /* the others are told, no link stays */

#endif
