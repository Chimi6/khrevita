/* The network for Tag Mode (host/net.h) with SceNet: the Wi-Fi network the console is on (none in flight mode: then
 * nobody is found), and through it a server far away. The library is started once, at the first Tag Mode, and stays; the sockets live as long as Tag Mode's
 * wireless. The packets' addresses are static, as every caller is the game's thread, on a stack of its own. */
#include "../net.h"

#include <psp2/kernel/rng.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/sysmodule.h>
#include <stdio.h>
#include <string.h>

#include "khr_runtime.h"

#define NET_MEMORY (256 * 1024)
#define CTL_RUNS_ALREADY 0x80412102 /* SCE_NET_CTL_ERROR_NOT_TERMINATED, which the SDK's headers have not */

struct KhrNet {
    int hear, talk; /* below 0: none */
    int far;
    uint16_t port;
    uint32_t ip, mask;
};

static KhrNet the_net, the_far_net;

static int start(void)
{
    static int state; /* 1: runs, -1: cannot */
    static SceNetInitParam param;
    int r;
    if (state)
        return state > 0;
    state = -1;
    r = sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    if (r < 0) {
        fprintf(stderr, "khrevita: network: module 0x%08x\n", (unsigned int)r);
        return 0;
    }
    param.memory = khr_host_card_memory(NET_MEMORY); /* (kept to the end) */
    param.size = NET_MEMORY;
    param.flags = 0;
    r = param.memory ? sceNetInit(&param) : -1;
    if (r < 0 && r != (int)SCE_NET_ERROR_EBUSY) {
        fprintf(stderr, "khrevita: network: sceNetInit 0x%08x\n", (unsigned int)r);
        return 0;
    }
    r = sceNetCtlInit();
    if (r < 0 && r != (int)CTL_RUNS_ALREADY) {
        fprintf(stderr, "khrevita: network: sceNetCtlInit 0x%08x\n", (unsigned int)r);
        return 0;
    }
    state = 1;
    return 1;
}

/* The console's address and its network's mask; 0 without a connection. */
static int look(KhrNet *n)
{
    static SceNetCtlInfo info;
    static SceNetInAddr ip, mask;
    static int state;
    if (sceNetCtlInetGetState(&state) < 0 || state != SCE_NETCTL_STATE_CONNECTED)
        return 0;
    if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_IP_ADDRESS, &info) < 0 || sceNetInetPton(SCE_NET_AF_INET, info.ip_address, &ip) <= 0)
        return 0;
    if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_NETMASK, &info) < 0 || sceNetInetPton(SCE_NET_AF_INET, info.netmask, &mask) <= 0)
        return 0;
    if (mask.s_addr == 0 || mask.s_addr == 0xffffffffu)
        return 0;
    n->ip = ip.s_addr;
    n->mask = mask.s_addr;
    return 1;
}

static int udp(const char *name, uint16_t port, int far)
{
    static SceNetSockaddrIn a;
    static int on = 1, hops = 1;
    int r;
    const int s = sceNetSocket(name, SCE_NET_AF_INET, SCE_NET_SOCK_DGRAM, SCE_NET_IPPROTO_UDP);
    if (s < 0)
        return s;
    memset(&a, 0, sizeof a);
    a.sin_len = sizeof a;
    a.sin_family = SCE_NET_AF_INET;
    a.sin_port = sceNetHtons(port);
    /* one hop on the local network: no router passes a packet on, whatever its address */
    if ((r = sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_NBIO, &on, sizeof on)) < 0 ||
        (!far && ((r = sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_REUSEADDR, &on, sizeof on)) < 0 ||
                  (r = sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_BROADCAST, &on, sizeof on)) < 0 ||
                  (r = sceNetSetsockopt(s, SCE_NET_IPPROTO_IP, SCE_NET_IP_TTL, &hops, sizeof hops)) < 0)) ||
        (r = sceNetBind(s, (SceNetSockaddr *)&a, sizeof a)) < 0) {
        sceNetSocketClose(s);
        return r;
    }
    return s;
}

KhrNet *khr_net_open(uint16_t port)
{
    KhrNet *n = &the_net;
    if (!start() || !look(n))
        return NULL;
    n->port = sceNetHtons(port);
    n->hear = udp("khr tag hear", port, 0);
    n->talk = udp("khr tag talk", 0, 0);
    if (n->hear < 0 || n->talk < 0) {
        fprintf(stderr, "khrevita: network: sockets 0x%08x 0x%08x\n", (unsigned int)n->hear, (unsigned int)n->talk);
        khr_net_close(n);
        return NULL;
    }
    return n;
}

KhrNet *khr_net_open_far(void)
{
    KhrNet *n = &the_far_net;
    if (!start() || !look(n))
        return NULL;
    n->far = 1;
    n->hear = -1;
    n->talk = udp("khr tag far", 0, 1);
    if (n->talk < 0) {
        fprintf(stderr, "khrevita: network: far socket 0x%08x\n", (unsigned int)n->talk);
        return NULL;
    }
    return n;
}

uint16_t khr_net_port(uint16_t port)
{
    return __builtin_bswap16(port); /* (not sceNetHtons: this is asked before the library is there) */
}

void khr_net_close(KhrNet *n)
{
    if (!n)
        return;
    if (n->hear >= 0)
        sceNetSocketClose(n->hear);
    if (n->talk >= 0)
        sceNetSocketClose(n->talk);
    n->hear = n->talk = -1;
}

void khr_net_send(KhrNet *n, KhrNetAddress to, const void *data, unsigned int size)
{
    static SceNetSockaddrIn a;
    memset(&a, 0, sizeof a);
    a.sin_len = sizeof a;
    a.sin_family = SCE_NET_AF_INET;
    a.sin_addr.s_addr = to.ip;
    a.sin_port = to.port;
    (void)sceNetSendto(n->talk, data, size, SCE_NET_MSG_DONTWAIT, (SceNetSockaddr *)&a, sizeof a);
}

void khr_net_broadcast(KhrNet *n, const void *data, unsigned int size)
{
    if (!n->far && look(n)) {
        const KhrNetAddress all = {n->ip | ~n->mask, n->port};
        khr_net_send(n, all, data, size);
    }
}

int khr_net_receive(KhrNet *n, void *data, unsigned int size, KhrNetAddress *from)
{
    int i;
    for (i = 0; i < 2 - n->far; i++) {
        static SceNetSockaddrIn a;
        static unsigned int length;
        int got;
        length = sizeof a;
        got = sceNetRecvfrom(i ? n->hear : n->talk, data, size, SCE_NET_MSG_DONTWAIT, (SceNetSockaddr *)&a, &length);
        if (got == (int)SCE_NET_ERROR_EAGAIN)
            continue;
        if (got < 0)
            return -1; /* the console slept, or changed its network */
        if (got == 0 || (!n->far && ((a.sin_addr.s_addr ^ n->ip) & n->mask) != 0))
            return KHR_NET_FOREIGN;
        from->ip = a.sin_addr.s_addr;
        from->port = a.sin_port;
        return got;
    }
    return 0;
}

/* The lookup: the resolver waits for the network, so a thread has it, of the lowest priority. There is one at a time: when it
 * comes back and another name was asked for meanwhile, it looks that one up too, and else ends. */
static SceUID lookup_lock = -1;
static struct {
    unsigned int number;
    int state, running; /* state: as khr_net_looked_up returns it */
    uint32_t ip;
    char name[96];
} lookup;

static int look_up(SceSize size, void *argument)
{
    char name[sizeof lookup.name];
    unsigned int number;
    (void)size;
    (void)argument;
    for (;;) {
        SceNetInAddr found;
        int id, r;
        sceKernelLockMutex(lookup_lock, 1, NULL);
        memcpy(name, lookup.name, sizeof name);
        number = lookup.number;
        sceKernelUnlockMutex(lookup_lock, 1);
        memset(&found, 0, sizeof found);
        id = sceNetResolverCreate("khr names", NULL, 0);
        r = id < 0 ? id : sceNetResolverStartNtoa(id, name, &found, 0, 0, 0);
        if (id >= 0)
            sceNetResolverDestroy(id);
        sceKernelLockMutex(lookup_lock, 1, NULL);
        if (number == lookup.number) {
            lookup.ip = found.s_addr;
            lookup.state = r >= 0 && found.s_addr ? 1 : -1;
            lookup.running = 0;
            sceKernelUnlockMutex(lookup_lock, 1);
            return sceKernelExitDeleteThread(0);
        }
        sceKernelUnlockMutex(lookup_lock, 1);
    }
}

void khr_net_lookup(const char *name)
{
    int run;
    if (lookup_lock < 0)
        lookup_lock = sceKernelCreateMutex("khr names", 0, 0, NULL);
    if (lookup_lock < 0 || !start()) {
        lookup.state = -1;
        return;
    }
    sceKernelLockMutex(lookup_lock, 1, NULL);
    lookup.number++;
    lookup.state = 0;
    snprintf(lookup.name, sizeof lookup.name, "%s", name);
    run = !lookup.running;
    lookup.running = 1;
    sceKernelUnlockMutex(lookup_lock, 1);
    if (run) {
        const SceUID t = sceKernelCreateThread("khr names", look_up, 0x10000100 + 25, 0x4000, 0, 0, NULL);
        if (t < 0 || sceKernelStartThread(t, 0, NULL) < 0) {
            lookup.running = 0; /* (it never ran) */
            lookup.state = -1;
        }
    }
}

int khr_net_looked_up(uint32_t *ip)
{
    int state;
    if (lookup_lock < 0)
        return -1;
    sceKernelLockMutex(lookup_lock, 1, NULL);
    state = lookup.state;
    *ip = lookup.ip;
    sceKernelUnlockMutex(lookup_lock, 1);
    return state;
}

int khr_net_random(void *out, unsigned int size)
{
    unsigned char *to = out;
    while (size) {
        const unsigned int some = size < 64 ? size : 64; /* (the most it gives at a time) */
        const int result = sceKernelGetRandomNumber(to, some);
        if (result < 0) {
            fprintf(stderr, "khrevita: no random bytes: %08x\n", (unsigned int)result);
            return 0;
        }
        to += some;
        size -= some;
    }
    return 1;
}
