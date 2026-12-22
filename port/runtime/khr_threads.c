/* NitroSDK threads on host contexts. The SDK's scheduler is the decomp's C and
 * runs unchanged; the HAL's OS_InitContext/OS_SaveContext/OS_LoadContext call
 * here, and each OSContext (the first member of OSThread) is tied to one host
 * context (khr_context.h). OS_SaveContext returning 1 on resume becomes
 * OS_LoadContext returning in the resumed thread: the decomp's callers
 * (OSi_RescheduleThread, the IRQ return path) only return after that call. */
#include "khr_runtime.h"

#include <stdio.h>
#include <execinfo.h>
#include <stdlib.h>

#include "khr_context.h"

#ifdef KHR_ASAN
#define KHR_THREAD_STACK (2048 * 1024) /* red zones make the frames larger */
#else
#define KHR_THREAD_STACK (512 * 1024)
#endif
#define MAX_THREADS 64

/* OSContext as the assembly lays it out: cpsr, r0-r12, sp, lr, pc+4, svc sp,
 * then the coprocessor context. */
typedef struct {
    unsigned int cpsr;
    unsigned int r[13];
    unsigned int sp;
    unsigned int lr;
    unsigned int pc_plus4;
    unsigned int sp_svc;
    unsigned char cp_context[0x1c];
} OSContextImage;

static struct {
    void *os_context;
    khr_host_context *host;
} table[MAX_THREADS];

static khr_host_context *zombie; /* replaced while running; freed after the switch */

static int find(void *os_context)
{
    int i;
    for (i = 0; i < MAX_THREADS; i++)
        if (table[i].os_context == os_context)
            return i;
    return -1;
}

static int slot(void *os_context)
{
    int i = find(os_context);
    if (i >= 0)
        return i;
    for (i = 0; i < MAX_THREADS; i++) {
        if (!table[i].os_context) {
            table[i].os_context = os_context;
            table[i].host = 0;
            return i;
        }
    }
    fprintf(stderr, "khrevita: more than %d game threads\n", MAX_THREADS);
    abort();
}

static void bury(void)
{
    if (zombie && zombie != khr_host_context_current()) {
        khr_host_context_destroy(zombie);
        zombie = 0;
    }
}

static void thread_entry(void *arg)
{
    OSContextImage *c = arg;
    void (*fn)(void *) = (void (*)(void *))(unsigned long)(c->pc_plus4 - 4);
    void (*exit_hook)(void) = (void (*)(void))(unsigned long)c->lr;
    bury();
    fn((void *)(unsigned long)c->r[0]);
    if (exit_hook)
        exit_hook();
    fprintf(stderr, "khrevita: a game thread returned with no exit hook\n");
    abort();
}

void khr_thread_init(void *os_context)
{
    int i = slot(os_context);
    khr_host_context *old = table[i].host;
    table[i].host = khr_host_context_create(thread_entry, os_context, KHR_THREAD_STACK);
    if (old) {
        if (old == khr_host_context_current())
            zombie = old; /* a thread re-initialising itself (thread exit) */
        else
            khr_host_context_destroy(old);
    }
}

void khr_thread_adopt(void *os_context)
{
    khr_host_context *self = khr_host_context_current();
    int i, j = slot(os_context);
    for (i = 0; i < MAX_THREADS; i++)
        if (i != j && table[i].host == self)
            table[i].host = 0;
    if (table[j].host && table[j].host != self)
        khr_host_context_destroy(table[j].host);
    table[j].host = self;
}

void khr_thread_switch(void *os_context)
{
    khr_host_context *self = khr_host_context_current();
    khr_host_context *to;
    static int trace = -1;
    int i = find(os_context), owned = 0, k;

    if (i < 0 || !table[i].host) {
        /* a context never initialised or saved: the thread that is running now
         * (the launcher thread before its first save) */
        i = slot(os_context);
        table[i].host = self;
    }
    to = table[i].host;
    if (to == self)
        return;
    if (trace < 0) /* (looked up once: each 512 bytes of a file switch twice) */
        trace = getenv("KHR_TRACE_THREADS") ? 1 + (getenv("KHR_TRACE_THREADS")[0] == '2') : 0;
    if (trace) {
        /* who is switching away, and from where (KHR_TRACE_THREADS=2: the stack) */
        void *frames[10];
        int n = backtrace(frames, 10);
        fprintf(stderr, "khrevita: switch to thread context %p\n", os_context);
        if (trace == 2)
            backtrace_symbols_fd(frames + 1, n - 1, 2);
    }
    for (k = 0; k < MAX_THREADS; k++)
        if (table[k].host == self)
            owned = 1;
    khr_host_context_switch(owned && self != zombie ? self : 0, to);
    bury();
}

/* For the watchdog and crashes: each waiting game thread's stack words that
 * point into the program (newest first, at most 12), to see where it waits. */
void khr_threads_report(void (*describe)(const char *what, void *address))
{
    extern char __executable_start[], etext[];
    khr_host_context *running = khr_host_context_current();
    int i;
    for (i = 0; i < MAX_THREADS; i++) {
        unsigned long sp, top, *p;
        int shown = 0;
        char what[48];
        if (!table[i].os_context || !table[i].host || table[i].host == running)
            continue;
        khr_host_context_stack(table[i].host, &sp, &top);
        if (!sp || !top)
            continue;
        snprintf(what, sizeof what, "thread %p ->", table[i].os_context);
        for (p = (unsigned long *)sp; (unsigned long)p < top && shown < 12; p++) {
            if (*p >= (unsigned long)__executable_start && *p < (unsigned long)etext) {
                describe(what, (void *)*p);
                shown++;
            }
        }
    }
}
