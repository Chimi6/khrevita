/* Tests for host/arm/context_arm.c (the Vita's context switch and checked stack pool), run under
 * qemu-user in the armhf build: tools/arm.sh test. Our own code. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include "khr_context.h"

void khr_arm_stack_pool(void *base, unsigned int size);
int khr_arm_stack_owns(unsigned long p);

static int failures;
#define CHECK(c)                                                                                                   \
    do {                                                                                                           \
        if (!(c)) {                                                                                                \
            fprintf(stderr, "context_arm_test: %s:%d: %s\n", __FILE__, __LINE__, #c);                              \
            failures++;                                                                                            \
        }                                                                                                          \
    } while (0)

void khr_host_fatal(void)
{
    _exit(70);
}

static khr_host_context *home, *a, *b;
static int trail[16], n;
static double carried;

static void entry_a(void *arg)
{
    double d = 1.5; /* d8-d15 must survive switches */
    trail[n++] = (int)(long)arg;
    khr_host_context_switch(a, b);
    trail[n++] = 3;
    carried = d * 2;
    khr_host_context_switch(a, home);
    abort();
}

static void entry_b(void *arg)
{
    char buf[4096];
    (void)arg;
    memset(buf, 1, sizeof buf); /* some stack in use */
    trail[n++] = 2;
    CHECK(khr_arm_stack_owns((unsigned long)buf));
    khr_host_context_switch(b, a);
    abort();
}

/* in a child: a context writes into the bottom of its own stack (as an overrun would), then
 * switches away; the check must end the process with khr_host_fatal (exit 70) */
static volatile unsigned char *victim_bottom;

static void entry_overrun(void *arg)
{
    (void)arg;
    victim_bottom[100] = 0x55;
    khr_host_context_switch(b, home);
    _exit(0); /* not reached */
}

/* The same between two VBlanks, after a first clean switch away: found by the next VBlank's check. */
static void entry_overrun_later(void *arg)
{
    (void)arg;
    khr_host_context_switch(b, home);
    victim_bottom[100] = 0x55;
    khr_host_context_switch(b, home);
    _exit(0); /* not reached */
}

static int overrun_status(int later)
{
    pid_t pid = fork();
    int status;
    if (pid == 0) {
        unsigned long sp, top;
        b = khr_host_context_create(later ? entry_overrun_later : entry_overrun, 0, 64 * 1024);
        khr_host_context_stack(b, &sp, &top);
        victim_bottom = (volatile unsigned char *)(top - 64 * 1024);
        khr_host_context_switch(home, b);
        if (later) {
            khr_host_context_switch(home, b);
            khr_host_context_check();
        }
        _exit(0);
    }
    waitpid(pid, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

int main(void)
{
    unsigned char *pool = mmap(0, 4u << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(pool != MAP_FAILED);
    khr_arm_stack_pool(pool, 4u << 20);
    home = khr_host_context_current();
    a = khr_host_context_create(entry_a, (void *)1, 128 * 1024);
    b = khr_host_context_create(entry_b, 0, 128 * 1024);
    khr_host_context_switch(home, a);
    CHECK(n == 3 && trail[0] == 1 && trail[1] == 2 && trail[2] == 3);
    CHECK(carried == 3.0);
    khr_host_context_check();
    CHECK(overrun_status(0) == 70);
    CHECK(overrun_status(1) == 70);
    /* a stack the pool has no room for ends the process too */
    {
        pid_t pid = fork();
        int status;
        if (pid == 0) {
            khr_host_context_create(entry_a, 0, 8u << 20);
            _exit(0);
        }
        waitpid(pid, &status, 0);
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 70);
    }
    printf("context_arm_test: %s\n", failures ? "FAILED" : "ok");
    return failures != 0;
}
