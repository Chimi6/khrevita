/* KHR_SAMPLE=<file> (measuring): where the game's thread spends its time. Our own code.
 *
 * Every 0.25 ms of the thread's own CPU time a signal notes the program counter; at exit the counts go to the file, one line
 * for each address seen ("<count> <address> [lib:<name>]", tools/sample.py names the functions). KHR_SAMPLE_FROM=<frame> starts it there.
 * KHR_SAMPLE_CALLERS=1 counts a library's function as its caller in the program. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "../../runtime/khr_runtime.h"

#include <dlfcn.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#ifndef sigev_notify_thread_id
#define sigev_notify_thread_id _sigev_un._tid
#endif

#define MOST (1u << 21)
static unsigned int *pcs;
static volatile unsigned int count;
static const char *path;
static unsigned long from;
static int callers;
extern char __executable_start[], etext[];

static void on_time(int sig, siginfo_t *info, void *context)
{
    const ucontext_t *uc = (const ucontext_t *)context;
    (void)sig;
    (void)info;
#if defined(__i386__)
    unsigned int pc = (unsigned int)uc->uc_mcontext.gregs[REG_EIP];
    const unsigned int *stack = (const unsigned int *)uc->uc_mcontext.gregs[REG_ESP];
#else
    unsigned int pc = (unsigned int)uc->uc_mcontext.arm_pc;
    const unsigned int *stack = (const unsigned int *)uc->uc_mcontext.arm_sp;
#endif
    if (callers && !(pc >= (unsigned int)__executable_start && pc < (unsigned int)etext)) {
        /* in a library: the first word on the stack that lies in the program's code, the caller most likely */
        int i;
        for (i = 0; i < 64; i++)
            if (stack[i] >= (unsigned int)__executable_start && stack[i] < (unsigned int)etext) {
                pc = stack[i];
                break;
            }
    }
    if (count < MOST && khr_frame_number() >= from)
        pcs[count++] = pc;
}

static int by_value(const void *a, const void *b)
{
    const unsigned int x = *(const unsigned int *)a, y = *(const unsigned int *)b;
    return x < y ? -1 : x > y;
}

static void write_out(void)
{
    unsigned int n = count, i, j;
    FILE *f = fopen(path, "w");
    if (!f)
        return;
    qsort(pcs, n, sizeof *pcs, by_value);
    for (i = 0; i < n; i = j) {
        for (j = i; j < n && pcs[j] == pcs[i]; j++)
            ;
        {
            Dl_info d; /* the libraries' functions, by the nearest name they export */
            const int known = dladdr((void *)(uintptr_t)pcs[i], &d) && d.dli_fname && strstr(d.dli_fname, ".so");
            fprintf(f, "%u %08x%s%s\n", j - i, pcs[i], known ? " lib:" : "", known ? (d.dli_sname ? d.dli_sname : d.dli_fname) : "");
        }
    }
    fclose(f);
}

void khr_sample_init(void)
{
    struct sigaction sa;
    struct sigevent ev;
    struct itimerspec every = {{0, 250000}, {0, 250000}};
    timer_t timer;
    path = getenv("KHR_SAMPLE");
    if (!path || !*path)
        return;
    from = getenv("KHR_SAMPLE_FROM") ? strtoul(getenv("KHR_SAMPLE_FROM"), NULL, 10) : 0;
    callers = getenv("KHR_SAMPLE_CALLERS") && atoi(getenv("KHR_SAMPLE_CALLERS"));
    pcs = (unsigned int *)malloc(MOST * sizeof *pcs);
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_time;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigaction(SIGPROF, &sa, NULL);
    memset(&ev, 0, sizeof ev);
    ev.sigev_notify = SIGEV_THREAD_ID;
    ev.sigev_signo = SIGPROF;
    ev.sigev_notify_thread_id = (int)syscall(SYS_gettid);
    if (!pcs || timer_create(CLOCK_THREAD_CPUTIME_ID, &ev, &timer) != 0 || timer_settime(timer, 0, &every, NULL) != 0) {
        fprintf(stderr, "khrevita: KHR_SAMPLE: no timer\n");
        return;
    }
    atexit(write_out);
}
