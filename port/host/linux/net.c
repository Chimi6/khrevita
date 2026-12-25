/* The network for Tag Mode (host/net.h) with BSD sockets: one socket hears what is sent to everybody on the port (two
 * copies on one machine may share it), the other, on a port of its own, sends everything and gets the answers. For a server
 * there is only the second. */
#include "../net.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define NETWORKS 8

struct KhrNet {
    int hear, talk; /* -1: none */
    int far;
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

static int udp(uint16_t port, int far)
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
    /* one hop on the local network: no router passes a packet on, whatever its address */
    if ((!far && (setsockopt(s, SOL_SOCKET, SO_BROADCAST, &on, sizeof on) != 0 || setsockopt(s, IPPROTO_IP, IP_TTL, &hops, sizeof hops) != 0)) ||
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
    n->hear = udp(port, 0);
    n->talk = udp(0, 0);
    if (n->hear < 0 || n->talk < 0) {
        fprintf(stderr, "khrevita: no network: %s\n", strerror(errno));
        khr_net_close(n);
        return NULL;
    }
    look(n);
    return n;
}

KhrNet *khr_net_open_far(void)
{
    KhrNet *n = calloc(1, sizeof *n);
    if (!n)
        return NULL;
    n->far = 1;
    n->hear = -1;
    n->talk = udp(0, 1);
    if (n->talk < 0) {
        free(n);
        return NULL;
    }
    return n;
}

uint16_t khr_net_port(uint16_t port)
{
    return htons(port);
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
    if (n->far)
        return;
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
    for (i = 0; i < 2 - n->far; i++) {
        struct sockaddr_in a;
        socklen_t length = sizeof a;
        const ssize_t got = recvfrom(sockets[i], data, size, 0, (struct sockaddr *)&a, &length);
        if (got < 0) {
            if (errno == EBADF || errno == ENOTSOCK)
                return -1;
            continue;
        }
        if (got == 0 || length < sizeof a || a.sin_family != AF_INET || (!n->far && !is_local(n, a.sin_addr.s_addr)))
            return KHR_NET_FOREIGN;
        from->ip = a.sin_addr.s_addr;
        from->port = a.sin_port;
        return (int)got;
    }
    return 0;
}

/* The lookup: getaddrinfo may take many seconds, so a thread has it. It writes its answer only if nobody asked for another
 * name meanwhile, and ends. */
static pthread_mutex_t lookup_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned int lookup_number;
static int lookup_state; /* as khr_net_looked_up returns it */
static uint32_t lookup_ip;
typedef struct {
    unsigned int number;
    char name[96];
} Lookup;

static void *look_up(void *argument)
{
    Lookup *l = argument;
    struct addrinfo hints, *list = NULL;
    uint32_t ip = 0;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(l->name, NULL, &hints, &list) == 0 && list && list->ai_addrlen >= sizeof(struct sockaddr_in))
        ip = ((struct sockaddr_in *)(void *)list->ai_addr)->sin_addr.s_addr;
    if (list)
        freeaddrinfo(list);
    pthread_mutex_lock(&lookup_lock);
    if (l->number == lookup_number) {
        lookup_ip = ip;
        lookup_state = ip ? 1 : -1;
    }
    pthread_mutex_unlock(&lookup_lock);
    free(l);
    return NULL;
}

void khr_net_lookup(const char *name)
{
    Lookup *l = calloc(1, sizeof *l);
    pthread_t thread;
    sigset_t all, before;
    int started = 0;
    pthread_mutex_lock(&lookup_lock);
    lookup_number++;
    lookup_state = 0;
    if (l) {
        l->number = lookup_number;
        snprintf(l->name, sizeof l->name, "%s", name);
    }
    pthread_mutex_unlock(&lookup_lock);
    if (l) {
        sigfillset(&all); /* the program's signals are for its own threads */
        pthread_sigmask(SIG_SETMASK, &all, &before);
        started = pthread_create(&thread, NULL, look_up, l) == 0;
        pthread_sigmask(SIG_SETMASK, &before, NULL);
    }
    if (started)
        pthread_detach(thread);
    else {
        free(l);
        pthread_mutex_lock(&lookup_lock);
        lookup_state = -1;
        pthread_mutex_unlock(&lookup_lock);
    }
}

int khr_net_looked_up(uint32_t *ip)
{
    int state;
    pthread_mutex_lock(&lookup_lock);
    state = lookup_state;
    *ip = lookup_ip;
    pthread_mutex_unlock(&lookup_lock);
    return state;
}

int khr_net_random(void *out, unsigned int size)
{
    const int f = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    ssize_t got = f >= 0 ? read(f, out, size) : -1;
    if (f >= 0)
        close(f);
    if (got != (ssize_t)size) {
        fprintf(stderr, "khrevita: no random bytes\n");
        return 0;
    }
    return 1;
}
