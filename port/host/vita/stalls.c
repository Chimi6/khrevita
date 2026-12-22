/* What held a frame up (checking build, -DKHR_STALLS=ON; docs/port/vita.md): every card access, texture upload, shader
 * compile, slow allocation and slow wait of any thread, timed through the linker's --wrap and kept in memory until the
 * program ends (a write to the card holds a thread up for some 20 ms). KHR_STALLS_FROM=<frame> is the first one kept. Our own code. */
#include "khr_runtime.h"

#include <psp2/io/fcntl.h>
#include <psp2/kernel/threadmgr.h>
#include <stdio.h>
#include <stdlib.h>

#define ROOM 90000
typedef struct {
    unsigned long long at;
    unsigned int us, frame, a, b;
    unsigned short thread;
    char what[6];
} Event;
static Event events[ROOM];
static volatile unsigned int count;
static SceUID game_thread;
static int from = -1;
static struct {
    SceUID id;
    char name[32];
} threads[32];
static volatile int thread_count;

unsigned long khr_frame_number(void);

static unsigned long long now(void)
{
    return sceKernelGetSystemTimeWide();
}

static int thread_index(void)
{
    const SceUID id = sceKernelGetThreadId();
    int i;
    for (i = 0; i < thread_count && i < 32; i++)
        if (threads[i].id == id)
            return i;
    i = __sync_fetch_and_add(&thread_count, 1);
    if (i < 32) {
        SceKernelThreadInfo info;
        info.size = sizeof info;
        threads[i].id = id;
        if (sceKernelGetThreadInfo(id, &info) >= 0)
            snprintf(threads[i].name, sizeof threads[i].name, "%s", info.name);
    }
    return i;
}

static void report(void)
{
    const unsigned int n = count < ROOM ? count : ROOM;
    static char text[32768];
    size_t at = 0;
    unsigned int i;
    FILE *f = fopen("ux0:data/khrevita/stalls.txt", "w");
    if (!f)
        return;
    from = 0x7fffffff;
    for (i = 0; i < n; i++) {
        const Event *e = &events[i];
        at += (size_t)snprintf(text + at, sizeof text - at, "%llu %u %u %.6s %s 0x%x 0x%x\n", e->at, e->us, e->frame, e->what,
                               e->thread < 32 && threads[e->thread].name[0] ? threads[e->thread].name + (threads[e->thread].name[3] == ' ' ? 4 : 0) : "?", e->a, e->b);
        if (at > sizeof text - 256 || i + 1 == n) {
            fwrite(text, 1, at, f);
            at = 0;
        }
    }
    fclose(f);
}

static void note(const char *what, unsigned long long start, unsigned int least, unsigned int a, unsigned int b)
{
    const unsigned int us = (unsigned int)(now() - start);
    unsigned int i;
    if (from < 0 || us < least || (int)khr_frame_number() < from || (i = __sync_fetch_and_add(&count, 1)) >= ROOM)
        return;
    events[i].at = start;
    events[i].us = us;
    events[i].frame = (unsigned int)khr_frame_number();
    events[i].a = a;
    events[i].b = b;
    events[i].thread = (unsigned short)thread_index();
    snprintf(events[i].what, sizeof events[i].what, "%s", what);
}

#define WRAP(ret, name, params, args, tag, least, a, b) \
    ret __real_##name params;                           \
    ret __wrap_##name params;                           \
    ret __wrap_##name params                            \
    {                                                   \
        const unsigned long long t = now();                   \
        ret r = __real_##name args;               \
        note(tag, t, least, (unsigned int)(a), (unsigned int)(b)); \
        return r;                                       \
    }
#define WRAPV(name, params, args, tag, least, a, b) \
    void __real_##name params;                      \
    void __wrap_##name params;                      \
    void __wrap_##name params                       \
    {                                               \
        const unsigned long long t = now();               \
        __real_##name args;                         \
        note(tag, t, least, (unsigned int)(a), (unsigned int)(b)); \
    }

/* the game's reads (file offset, length), and the system's calls below them and everybody else's */
WRAP(int, func_02009c4c, (void *u, void *d, unsigned int o, unsigned int n), (u, d, o, n), "card", 0, o, n)
WRAP(int, sceIoRead, (int fd, void *p, unsigned int n), (fd, p, n), "read", 0, fd, n)
WRAP(int, sceIoPread, (int fd, void *p, unsigned int n, long long o), (fd, p, n, o), "read", 0, o, n)
WRAP(int, sceIoWrite, (int fd, const void *p, unsigned int n), (fd, p, n), "write", 0, fd, n)
WRAP(int, sceIoOpen, (const char *p, int flags, int mode), (p, flags, mode), "open", 0, r, flags)
WRAP(int, sceIoClose, (int fd), (fd), "close", 0, fd, 0)
WRAP(long long, sceIoLseek, (int fd, long long o, int w), (fd, o, w), "seek", 200, fd, o)
WRAP(void *, malloc, (size_t n), (n), "alloc", 300, n, 0)
WRAPV(free, (void *p), (p), "free", 300, p, 0)
WRAPV(glCompileShader, (unsigned int s), (s), "shade", 0, s, 0)
WRAPV(glLinkProgram, (unsigned int s), (s), "link", 0, s, 0)
WRAPV(glProgramBinary, (unsigned int p, unsigned int f, const void *d, int n), (p, f, d, n), "progb", 0, p, n)
WRAPV(glTexImage2D, (unsigned int t_, int l, int i, int w, int h, int bo, unsigned int f, unsigned int ty, const void *d),
      (t_, l, i, w, h, bo, f, ty, d), "tex", 300, w, h)
WRAPV(glTexSubImage2D, (unsigned int t_, int l, int x, int y, int w, int h, unsigned int f, unsigned int ty, const void *d),
      (t_, l, x, y, w, h, f, ty, d), "sub", 500, w, h)
/* the game's thread only: the others wait for work most of the time */
int __real_khr_host_sem_wait(void *s, unsigned int us);
int __wrap_khr_host_sem_wait(void *s, unsigned int us);
int __wrap_khr_host_sem_wait(void *s, unsigned int us)
{
    const unsigned long long t = now();
    const int r = __real_khr_host_sem_wait(s, us);
    if (now() - t >= 5000 && sceKernelGetThreadId() == game_thread)
        note("sem", t, 5000, (unsigned int)s, us);
    return r;
}
WRAP(int, khr_host_present_gl, (int e, const unsigned int *p), (e, p), "shown", 0, 0, 0)

void __real_khr_power_worked(unsigned int us);
void __wrap_khr_power_worked(unsigned int us);
void __wrap_khr_power_worked(unsigned int us) /* a game frame's work, from the end of one sleep to the next */
{
    if (from < 0) { /* env.txt is read by now */
        const char *env = getenv("KHR_STALLS_FROM");
        from = env ? atoi(env) : 0;
        atexit(report);
    }
    game_thread = sceKernelGetThreadId();
    note("game", now() - us, 0, 0, 0);
    __real_khr_power_worked(us);
}
WRAPV(khr_irq_wait, (void), (), "iwait", 60, 0, 0)
WRAPV(khr_irq_poll, (void), (), "ipoll", 60, 0, 0)
WRAPV(khr_thread_switch, (void *c), (c), "switch", 60, c, 0)
WRAPV(OS_SleepThread_02002aa8, (void *q), (q), "sleep", 60, q, 0)
WRAPV(func_02009e80, (void *q), (q), "task", 0, q, 0)
WRAP(int, sceKernelDelayThread, (unsigned int us), (us), "delay", 60, us, 0)
WRAPV(khr_gx_flush, (void), (), "flush", 60, 0, 0)
