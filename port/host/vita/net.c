/* The local network for Tag Mode (host/net.h) with SceNet: the Wi-Fi network the console is on (none in flight mode: then
 * nobody is found). The library is started once, at the first Tag Mode, and stays; the sockets live as long as Tag Mode's
 * wireless. The packets' addresses are static, as every caller is the game's thread, on a stack of its own. */
#include "../net.h"

#include <psp2/kernel/rng.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/sysmodule.h>
#include <stdio.h>
#include <string.h>

#include "khr_runtime.h"

#define NET_MEMORY (256 * 1024)
#define CTL_RUNS_ALREADY 0x80412102 /* SCE_NET_CTL_ERROR_NOT_TERMINATED, which the SDK's headers have not */

struct KhrNet {
    int hear, talk;
    uint16_t port;
    uint32_t ip, mask;
};

static KhrNet the_net;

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

static int udp(const char *name, uint16_t port)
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
    /* one hop: no router passes a packet on, whatever its address */
    if ((r = sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_NBIO, &on, sizeof on)) < 0 ||
        (r = sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_REUSEADDR, &on, sizeof on)) < 0 ||
        (r = sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_BROADCAST, &on, sizeof on)) < 0 ||
        (r = sceNetSetsockopt(s, SCE_NET_IPPROTO_IP, SCE_NET_IP_TTL, &hops, sizeof hops)) < 0 ||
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
    n->hear = udp("khr tag hear", port);
    n->talk = udp("khr tag talk", 0);
    if (n->hear < 0 || n->talk < 0) {
        fprintf(stderr, "khrevita: network: sockets 0x%08x 0x%08x\n", (unsigned int)n->hear, (unsigned int)n->talk);
        khr_net_close(n);
        return NULL;
    }
    return n;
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
    if (look(n)) {
        const KhrNetAddress all = {n->ip | ~n->mask, n->port};
        khr_net_send(n, all, data, size);
    }
}

int khr_net_receive(KhrNet *n, void *data, unsigned int size, KhrNetAddress *from)
{
    int i;
    for (i = 0; i < 2; i++) {
        static SceNetSockaddrIn a;
        static unsigned int length;
        int got;
        length = sizeof a;
        got = sceNetRecvfrom(i ? n->hear : n->talk, data, size, SCE_NET_MSG_DONTWAIT, (SceNetSockaddr *)&a, &length);
        if (got == (int)SCE_NET_ERROR_EAGAIN)
            continue;
        if (got < 0)
            return -1; /* the console slept, or changed its network */
        if (got == 0 || ((a.sin_addr.s_addr ^ n->ip) & n->mask) != 0)
            return KHR_NET_FOREIGN;
        from->ip = a.sin_addr.s_addr;
        from->port = a.sin_port;
        return got;
    }
    return 0;
}

void khr_net_random(void *out, unsigned int size)
{
    static unsigned char bytes[64];
    if (size > sizeof bytes)
        size = sizeof bytes;
    sceKernelGetRandomNumber(bytes, size);
    memcpy(out, bytes, size);
}
