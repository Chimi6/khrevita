/* The local network for Tag Mode (host/net.h) with BSD sockets: one socket hears what is sent to everybody on the port (two
 * copies on one machine may share it), the other, on a port of its own, sends everything and gets the answers. */
#include "../net.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define NETWORKS 8

struct KhrNet {
    int hear, talk;
    uint16_t port;
    int networks;
    struct {
        uint32_t ip, mask, all;
    } network[NETWORKS];
};

/* The networks this machine is on. Point-to-point links are left out (a VPN is not the local network); the loopback is
 * in, for two copies on one machine. */
static void look(KhrNet *n)
{
    struct ifaddrs *list, *i;
    if (getifaddrs(&list) != 0)
        return;
    n->networks = 0;
    for (i = list; i && n->networks < NETWORKS; i = i->ifa_next) {
        uint32_t ip, mask;
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !i->ifa_netmask || !(i->ifa_flags & IFF_UP) ||
            !(i->ifa_flags & (IFF_BROADCAST | IFF_LOOPBACK)) || (i->ifa_flags & IFF_POINTOPOINT))
            continue;
        ip = ((struct sockaddr_in *)i->ifa_addr)->sin_addr.s_addr;
        mask = ((struct sockaddr_in *)i->ifa_netmask)->sin_addr.s_addr;
        if (mask == 0xffffffffu)
            continue;
        n->network[n->networks].ip = ip;
        n->network[n->networks].mask = mask;
        n->network[n->networks].all = ip | ~mask;
        n->networks++;
    }
    freeifaddrs(list);
}

static int is_local(const KhrNet *n, uint32_t ip)
{
    int i;
    for (i = 0; i < n->networks; i++)
        if (((ip ^ n->network[i].ip) & n->network[i].mask) == 0)
            return 1;
    return 0;
}

static int udp(uint16_t port)
{
    struct sockaddr_in a;
    const int on = 1, hops = 1;
    const int s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (s < 0)
        return -1;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    if (port)
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    /* one hop: no router passes a packet on, whatever its address */
    if (setsockopt(s, SOL_SOCKET, SO_BROADCAST, &on, sizeof on) != 0 || setsockopt(s, IPPROTO_IP, IP_TTL, &hops, sizeof hops) != 0 ||
        bind(s, (struct sockaddr *)&a, sizeof a) != 0) {
        close(s);
        return -1;
    }
    return s;
}

KhrNet *khr_net_open(uint16_t port)
{
    KhrNet *n = calloc(1, sizeof *n);
    if (!n)
        return NULL;
    n->port = htons(port);
    n->hear = udp(port);
    n->talk = udp(0);
    if (n->hear < 0 || n->talk < 0) {
        fprintf(stderr, "khrevita: no network: %s\n", strerror(errno));
        khr_net_close(n);
        return NULL;
    }
    look(n);
    return n;
}

void khr_net_close(KhrNet *n)
{
    if (!n)
        return;
    if (n->hear >= 0)
        close(n->hear);
    if (n->talk >= 0)
        close(n->talk);
    free(n);
}

void khr_net_send(KhrNet *n, KhrNetAddress to, const void *data, unsigned int size)
{
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = to.ip;
    a.sin_port = to.port;
    (void)sendto(n->talk, data, size, MSG_NOSIGNAL, (struct sockaddr *)&a, sizeof a);
}

void khr_net_broadcast(KhrNet *n, const void *data, unsigned int size)
{
    int i;
    look(n);
    for (i = 0; i < n->networks; i++) {
        const KhrNetAddress all = {n->network[i].all, n->port};
        khr_net_send(n, all, data, size);
    }
}

int khr_net_receive(KhrNet *n, void *data, unsigned int size, KhrNetAddress *from)
{
    const int sockets[2] = {n->talk, n->hear};
    int i;
    for (i = 0; i < 2; i++) {
        struct sockaddr_in a;
        socklen_t length = sizeof a;
        const ssize_t got = recvfrom(sockets[i], data, size, 0, (struct sockaddr *)&a, &length);
        if (got < 0) {
            if (errno == EBADF || errno == ENOTSOCK)
                return -1;
            continue;
        }
        if (got == 0 || length < sizeof a || a.sin_family != AF_INET || !is_local(n, a.sin_addr.s_addr))
            return KHR_NET_FOREIGN;
        from->ip = a.sin_addr.s_addr;
        from->port = a.sin_port;
        return (int)got;
    }
    return 0;
}

void khr_net_random(void *out, unsigned int size)
{
    const int f = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    ssize_t got = f >= 0 ? read(f, out, size) : -1;
    if (f >= 0)
        close(f);
    if (got != (ssize_t)size) {
        fprintf(stderr, "khrevita: no random bytes\n");
        abort();
    }
}
