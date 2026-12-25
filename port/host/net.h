/* The local network for Tag Mode (runtime/khr_air.c), one interface for each host: datagrams on the network the machine
 * is on and nothing else. host/linux/net.c (BSD sockets), host/vita/net.c (SceNet). No call blocks. Our own code. */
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
/* Bytes nobody can guess. */
void khr_net_random(void *out, unsigned int size);

#endif
