/* KHR_WATCH=<address>[,<address>...]: a debugging aid. Each address (a host
 * address, 4 bytes) gets a hardware write watchpoint (perf_event_open, user
 * space only, up to 4); every write prints the new value and a backtrace of the
 * writer. Game memory is at fixed host addresses on the fast clock (static
 * arenas, no PIE), so an address from one run is good for the next (of the same
 * build: the arenas move with the link's layout). KHR_WATCH_FROM=<frame> prints
 * only the writes from that VBlank on. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <execinfo.h>
#include <fcntl.h>
#include <linux/hw_breakpoint.h>
#include <linux/perf_event.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>

unsigned long khr_frame_number(void);

static unsigned long watched[4], from_frame;
static int fds[4], count;

static void on_write(int sig, siginfo_t *si, void *ctx)
{
    void *frames[16];
    int i, n;
    (void)sig;
    (void)ctx;
    for (i = 0; i < count; i++)
        if (si->si_fd == fds[i])
            break;
    if (i == count)
        return;
    if (khr_frame_number() >= from_frame) {
        fprintf(stderr, "khrevita: watch %#lx now %#x at frame %lu, written by:\n", watched[i],
                *(volatile unsigned int *)watched[i], khr_frame_number());
        n = backtrace(frames, 16);
        backtrace_symbols_fd(frames + 1, n - 1, 2);
    }
    ioctl(fds[i], PERF_EVENT_IOC_ENABLE, 0);
}

void khr_watch_init(void)
{
    const char *env = getenv("KHR_WATCH");
    if (getenv("KHR_WATCH_FROM"))
        from_frame = strtoul(getenv("KHR_WATCH_FROM"), NULL, 0);
    struct sigaction sa;
    char *p;
    if (!env || !*env)
        return;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_write;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigaction(SIGIO, &sa, 0);
    for (p = (char *)env; *p && count < 4;) {
        struct perf_event_attr attr;
        unsigned long address = strtoul(p, &p, 0);
        int fd;
        memset(&attr, 0, sizeof attr);
        attr.type = PERF_TYPE_BREAKPOINT;
        attr.size = sizeof attr;
        attr.bp_type = HW_BREAKPOINT_W;
        attr.bp_addr = address;
        attr.bp_len = HW_BREAKPOINT_LEN_4;
        attr.sample_period = 1;
        attr.exclude_kernel = 1;
        attr.exclude_hv = 1;
        attr.wakeup_events = 1;
        fd = (int)syscall(SYS_perf_event_open, &attr, 0, -1, -1, 0);
        if (fd < 0) {
            perror("khrevita: KHR_WATCH perf_event_open");
        } else {
            fcntl(fd, F_SETFL, O_ASYNC);
            fcntl(fd, F_SETSIG, SIGIO);
            fcntl(fd, F_SETOWN, getpid());
            ioctl(fd, PERF_EVENT_IOC_ENABLE, 0);
            watched[count] = address;
            fds[count++] = fd;
            fprintf(stderr, "khrevita: watching writes to %#lx\n", address);
        }
        while (*p == ',' || *p == ' ')
            p++;
    }
}
