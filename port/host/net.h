/* The network for Tag Mode, one interface for each host: datagrams on the network the machine is on and nothing else
 * (runtime/khr_air.c), and, in a socket of its own, to one server on the internet (runtime/khr_post.c).
 * host/linux/net.c (BSD sockets), host/vita/net.c (SceNet). No call blocks. Our own code. */
#ifndef KHR_NET_H
#define KHR_NET_H

#include <stdint.h>

typedef struct KhrNet KhrNet;
typedef struct {
    uint32_t ip; /* both as the packet has them (network order): only compared and handed back */
    uint16_t port;
} KhrNetAddress;

/* Opens the network: what is sent to everybody on `port` is heard, and answers to what is sent from here. NULL when there
 * is no network. */
KhrNet *khr_net_open(uint16_t port);
void khr_net_close(KhrNet *net);
/* A datagram to one address, or to `port` of every machine on the local network. One that cannot go out is lost, as on the way. */
void khr_net_send(KhrNet *net, KhrNetAddress to, const void *data, unsigned int size);
void khr_net_broadcast(KhrNet *net, const void *data, unsigned int size);
/* The next datagram, its size (at most `size`; a longer one is cut); 0 when there is none; -1 when the network has gone and
 * is to be opened again. One from outside the local network comes with a size of 0xffff, to be passed over. */
#define KHR_NET_FOREIGN 0xffff
int khr_net_receive(KhrNet *net, void *data, unsigned int size, KhrNetAddress *from);

/* A socket for a server far away, on a port the system chooses: packets go through routers, and what comes is handed over
 * wherever it is from, so the caller compares the address. khr_net_broadcast does nothing on it. NULL without a network. */
KhrNet *khr_net_open_far(void);
uint16_t khr_net_port(uint16_t port); /* a port's number as KhrNetAddress has it */
/* A host's name looked up by a thread of its own, one at a time (a name asked for later replaces the one before).
 * khr_net_looked_up: 1 found (IPv4), 0 not yet, -1 not found. */
void khr_net_lookup(const char *name);
int khr_net_looked_up(uint32_t *ip);

/* Bytes nobody can guess: 1. 0 when the system has none to give; then `out` is no secret and must not be used as one. */
int khr_net_random(void *out, unsigned int size);

#endif
