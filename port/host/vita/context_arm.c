/* khr_context.h on ARMv7 (the Vita): a context is a saved stack pointer; the switch pushes the
 * AAPCS callee-saved registers (r4-r11, lr, d8-d15) on the running stack, stores sp, loads the
 * other context's sp and pops. A new context's stack is laid out as if it had switched away just
 * before its trampoline.
 *
 * The stacks are carved from the runtime thread's own stack (host/vita/main.c hands a block of it
 * over): the Vita's system calls fault when sp is outside the calling thread's stack, so a stack
 * from the heap fails at the first file read. Our own code. */
#include "khr_context.h"

#include <stdio.h>
#include <stdlib.h>

struct khr_host_context {
    unsigned long sp;
    void *stack;
    unsigned int stack_size;
    void (*entry)(void *);
    void *arg;
};

static khr_host_context main_context;
static khr_host_context *running;

/* Stacks the host owns (host/vita/main.c tells file names from packed ids with it). */
#define MAX_STACKS 80
static struct {
    unsigned long lo, hi;
} stacks[MAX_STACKS];

int khr_vita_stack_owns(unsigned long p)
{
    int i;
    for (i = 0; i < MAX_STACKS; i++)
        if (p >= stacks[i].lo && p < stacks[i].hi)
            return 1;
    return 0;
}

/* the block of the main thread's stack the contexts' stacks come from: bump allocation, and
 * freed stacks kept for reuse by size */
static unsigned char *pool, *pool_next, *pool_end;
static struct {
    unsigned char *p;
    unsigned int size;
} freed[MAX_STACKS];

void khr_vita_stack_pool(void *base, unsigned int size)
{
    pool = pool_next = (unsigned char *)(((unsigned long)base + 15ul) & ~15ul);
    pool_end = (unsigned char *)base + size;
}

static void *stack_alloc(unsigned int size)
{
    int i;
    void *p;
    for (i = 0; i < MAX_STACKS; i++) {
        if (freed[i].p && freed[i].size == size) {
            p = freed[i].p;
            freed[i].p = 0;
            return p;
        }
    }
    if (!pool || (unsigned long)(pool_end - pool_next) < size)
        return 0;
    p = pool_next;
    pool_next += size;
    return p;
}

static void stack_free(void *p, unsigned int size)
{
    int i;
    for (i = 0; i < MAX_STACKS; i++) {
        if (!freed[i].p) {
            freed[i].p = p;
            freed[i].size = size;
            return;
        }
    }
}

void khr_arm_switch(unsigned long *save_sp, unsigned long load_sp);
void khr_arm_trampoline(void);

/* context_switch.S */

khr_host_context *khr_host_context_current(void)
{
    if (!running)
        running = &main_context;
    return running;
}

static void start(khr_host_context *self)
{
    self->entry(self->arg);
    fprintf(stderr, "khrevita: a host context's entry returned\n");
    abort();
}

khr_host_context *khr_host_context_create(void (*entry)(void *), void *arg, unsigned int stack_size)
{
    khr_host_context *c = calloc(1, sizeof *c);
    unsigned long *frame, top;
    int i;
    if (!c)
        abort();
    stack_size = (stack_size + 15u) & ~15u;
    c->stack = stack_alloc(stack_size);
    if (!c->stack) {
        fprintf(stderr, "khrevita: no room for a %u-byte context stack (%lu bytes used of the pool)\n", stack_size,
                (unsigned long)(pool_next - pool));
        abort();
    }
    c->stack_size = stack_size;
    c->entry = entry;
    c->arg = arg;
    for (i = 0; i < MAX_STACKS; i++) {
        if (!stacks[i].hi) {
            stacks[i].lo = (unsigned long)c->stack;
            stacks[i].hi = (unsigned long)c->stack + stack_size;
            break;
        }
    }
    top = ((unsigned long)c->stack + stack_size) & ~7ul;
    /* d8-d15 (16 words), r4-r11 (8), lr (1): 100 bytes, popped back to an 8-aligned top */
    frame = (unsigned long *)(top - 25 * 4);
    for (i = 0; i < 25; i++)
        frame[i] = 0;
    frame[16] = (unsigned long)c;         /* r4 */
    frame[17] = (unsigned long)start;     /* r5 */
    frame[24] = (unsigned long)khr_arm_trampoline; /* lr -> pc */
    c->sp = (unsigned long)frame;
    return c;
}

void khr_host_context_switch(khr_host_context *from, khr_host_context *to)
{
    static unsigned long discard;
    khr_host_context_current();
    running = to;
    khr_arm_switch(from ? &from->sp : &discard, to->sp);
}

void khr_host_context_destroy(khr_host_context *c)
{
    int i;
    if (!c || c == &main_context || c == running)
        return;
    for (i = 0; i < MAX_STACKS; i++)
        if (stacks[i].lo == (unsigned long)c->stack)
            stacks[i].lo = stacks[i].hi = 0;
    stack_free(c->stack, c->stack_size);
    free(c);
}

void khr_host_context_stack(khr_host_context *c, unsigned long *sp, unsigned long *top)
{
    *sp = c->sp;
    *top = c->stack ? (unsigned long)c->stack + c->stack_size : 0;
}
