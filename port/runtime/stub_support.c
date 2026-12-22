/* Link-stub logging and the bring-up crash handler. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "stub_support.h"

#include <dlfcn.h>
#include <execinfo.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include <unistd.h>

#define MAX_SEEN 256
static const char *seen[MAX_SEEN];
static int seen_count;

void khr_stub_hit(const char *name, const char *module, unsigned ds_address)
{
    int i;
    const char *cont = getenv("KHR_STUB_CONTINUE");

    for (i = 0; i < seen_count; i++) {
        if (seen[i] == name)
            return; /* only reachable in continue mode: logged once already */
    }
    if (seen_count < MAX_SEEN)
        seen[seen_count++] = name;
    fprintf(stderr, "khrevita: STUB reached: %s (module %s, DS address 0x%08x)\n",
            name, module, ds_address);
    if (cont && strcmp(cont, "1") == 0)
        return;
    {
        void *frames[32];
        int n = backtrace(frames, 32);
        fprintf(stderr, "khrevita: backtrace:\n");
        backtrace_symbols_fd(frames, n, 2);
    }
    fprintf(stderr, "khrevita: stopping at the first stub (set KHR_STUB_CONTINUE=1 to go on)\n");
    signal(SIGABRT, SIG_DFL);
    abort();
}

static void describe(const char *what, void *address)
{
    Dl_info info;
    char line[512];
    int len;

    if (address && dladdr(address, &info) && info.dli_sname) {
        len = snprintf(line, sizeof line, "khrevita: %s %p = %s+0x%lx\n", what, address,
                       info.dli_sname,
                       (unsigned long)((char *)address - (char *)info.dli_saddr));
    } else {
        len = snprintf(line, sizeof line, "khrevita: %s %p\n", what, address);
    }
    if (len > 0)
        write(2, line, (size_t)len < sizeof line ? (size_t)len : sizeof line - 1);
}

int khr_div_fixup(void *ctx); /* host/linux/div_fixup.c */
void khr_calltrace_write(void) __attribute__((weak)); /* khr_calltrace.c: checking builds only */

static void on_crash(int sig, siginfo_t *si, void *ctx)
{
    ucontext_t *uc = ctx;
    /* x86 division by zero: the DS's result, and on (port/host/linux/div_fixup.c) */
    if (sig == SIGFPE && (si->si_code == FPE_INTDIV || si->si_code == FPE_INTOVF) &&
        khr_div_fixup(ctx))
        return;
    void *pc = 0;
    void *frames[48];
    int n;
    char line[160];
    int len;

#if defined(__i386__)
    pc = (void *)uc->uc_mcontext.gregs[REG_EIP];
#elif defined(__x86_64__)
    pc = (void *)uc->uc_mcontext.gregs[REG_RIP];
#elif defined(__arm__)
    pc = (void *)uc->uc_mcontext.arm_pc;
#endif
    len = snprintf(line, sizeof line, "khrevita: signal %d (%s)", sig, strsignal(sig));
    write(2, line, len);
    if (sig == SIGSEGV || sig == SIGBUS) {
        unsigned long fault = (unsigned long)si->si_addr;
        len = snprintf(line, sizeof line, " at address 0x%08lx%s\n", fault,
                       fault >= 0x01ff8000UL && fault < 0x08000000UL ?
                       " (a fixed DS address: see docs/port/hwaddr.md)" : "");
        write(2, line, len);
    } else {
        write(2, "\n", 1);
    }
    describe("pc", pc);
#if defined(__arm__)
    describe("lr", (void *)uc->uc_mcontext.arm_lr);
#endif
#if defined(__i386__) || defined(__arm__)
    {
        /* a jump to a bad address leaves no frame chain: show the words on the
         * stack that point into the program, newest first */
        extern char __executable_start[], etext[];
#if defined(__arm__)
        unsigned int *sp = (unsigned int *)uc->uc_mcontext.arm_sp;
#else
        unsigned int *sp = (unsigned int *)uc->uc_mcontext.gregs[REG_ESP];
#endif
        int i, shown = 0;
        for (i = 0; i < 256 && shown < 10; i++) {
            if (sp[i] >= (unsigned int)__executable_start && sp[i] < (unsigned int)etext) {
                describe("stack ->", (void *)sp[i]);
                shown++;
            }
        }
    }
#endif
    {
        void khr_threads_report(void (*describe)(const char *, void *));
        khr_threads_report(describe);
    }
    n = backtrace(frames, 48);
    write(2, "khrevita: backtrace:\n", 21);
    backtrace_symbols_fd(frames, n, 2);
    if (khr_calltrace_write)
        khr_calltrace_write();
    signal(sig, SIG_DFL);
    _exit(128 + sig);
}

void khr_install_crash_handler(void)
{
    static char altstack[64 * 1024];
    stack_t ss;
    struct sigaction sa;
    int sigs[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGALRM};
    unsigned i;

    ss.ss_sp = altstack;
    ss.ss_size = sizeof altstack;
    ss.ss_flags = 0;
    sigaltstack(&ss, 0);
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_crash;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    for (i = 0; i < sizeof sigs / sizeof sigs[0]; i++)
        sigaction(sigs[i], &sa, 0);
}
