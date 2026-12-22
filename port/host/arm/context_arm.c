/* khr_context.h on ARMv7 (the Vita, and the armhf Linux build that runs under qemu-user: see
 * docs/port/arm.md): a context is a saved stack pointer; the switch pushes the AAPCS callee-saved
 * registers (r4-r11, lr, d8-d15) on the running stack, stores sp, loads the other context's sp and
 * pops. A new context's stack is laid out as if it had switched away just before its trampoline.
 *
 * The stacks are carved from one block the host hands over (khr_arm_stack_pool). On the Vita it
 * is the runtime thread's own stack, its bounds read back from the kernel (host/vita/main.c): the
 * Vita's system calls fault when sp is outside the calling thread's stack, so a stack from the heap
 * fails at the first file read. There is no MMU guard on either side of a stack there, so:
 *   - the block starts with a guard (POOL_GUARD bytes of a fill pattern) that no stack uses;
 *   - every stack is filled with the pattern when it is made; its lowest RED_ZONE bytes must keep it;
 *   - each switch checks the context it leaves: its saved sp above its red zone, and the red zone, whole at the first
 *     switch away since the last VBlank and then its top, which an overrun reaches first; khr_host_context_check (each
 *     VBlank) checks whole the running one's, those switched away from again since, and an eighth of the pool guard. (All of it
 *     whole at each switch was 80 KiB read, 0.4 ms on the Vita, and the game switches several times for each 512 bytes from the
 *     card: half of a stall in a fight.)
 *   - on a failed check, or a pool too small for a new stack, the host's khr_host_fatal logs and
 *     ends the process: nothing runs on with a stack that has run past its end.
 * A stack overrun is caught after the fact, but within the host's own block as long as it goes
 * no further than the red zone and the stack (or the pool guard) below it.
 * Our own code. */
#include "khr_context.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RED_ZONE (16u * 1024)  /* the bottom of every stack: never used */
#define POOL_GUARD (64u * 1024) /* the bottom of the pool: never used */
#define EDGE 1024u              /* the red zone's top, looked at by each switch */
#define FILL 0x6b687273u        /* "khrs" */
#define MAX_STACKS 80

struct khr_host_context {
    unsigned long sp;
    unsigned char *stack;
    unsigned int stack_size;
    void (*entry)(void *);
    void *arg;
    unsigned int looked; /* the check (VBlank) its red zone was last read whole after */
    int again;           /* only its top was, at a switch since */
};

static khr_host_context main_context;
static khr_host_context *running;

/* the pool: bump allocation, freed stacks kept for reuse by size */
static unsigned char *pool, *pool_next, *pool_end;
static unsigned long pool_lo, pool_hi;
static struct {
    unsigned char *p;
    unsigned int size;
} freed[MAX_STACKS];
/* the stacks in use (khr_arm_stack_owns) */
static struct {
    unsigned long lo, hi;
    khr_host_context *c;
} stacks[MAX_STACKS];
static unsigned int checks = 1;

static void fill(void *p, unsigned int bytes)
{
    unsigned int *w = p, i;
    for (i = 0; i < bytes / 4; i++)
        w[i] = FILL;
}

/* the first word of [p, p + bytes) that lost the fill, or NULL */
static const unsigned int *damaged(const void *p, unsigned int bytes)
{
    const unsigned int *w = p;
    unsigned int i;
    for (i = 0; i < bytes / 4; i++)
        if (w[i] != FILL)
            return &w[i];
    return 0;
}

static void fatal(const char *what, const khr_host_context *c, unsigned long sp, const void *at)
{
    fprintf(stderr, "khrevita: context stack check failed: %s (context %p, stack %p-%p, sp 0x%08lx, at %p)\n",
            what, (const void *)c, c ? (void *)c->stack : 0, c ? (void *)(c->stack + c->stack_size) : 0, sp, at);
    khr_host_fatal();
}

void khr_arm_stack_pool(void *base, unsigned int size)
{
    unsigned long lo = ((unsigned long)base + 15ul) & ~15ul, hi = ((unsigned long)base + size) & ~15ul;
    if (pool || hi <= lo || hi - lo < POOL_GUARD + RED_ZONE * 2) {
        fprintf(stderr, "khrevita: bad context stack pool %p, %u bytes\n", base, size);
        khr_host_fatal();
    }
    pool = (unsigned char *)lo;
    pool_end = (unsigned char *)hi;
    pool_lo = lo;
    pool_hi = hi;
    fill(pool, POOL_GUARD);
    pool_next = pool + POOL_GUARD;
    fprintf(stderr, "khrevita: context stacks from %p-%p (%lu KiB, guard %u KiB, red zones %u KiB)\n", (void *)pool,
            (void *)pool_end, (hi - lo) / 1024, POOL_GUARD / 1024, RED_ZONE / 1024);
}

int khr_arm_stack_owns(unsigned long p)
{
    int i;
    for (i = 0; i < MAX_STACKS; i++)
        if (p >= stacks[i].lo && p < stacks[i].hi)
            return 1;
    return 0;
}

static unsigned char *stack_alloc(unsigned int size)
{
    int i;
    unsigned char *p;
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

static void stack_free(unsigned char *p, unsigned int size)
{
    int i;
    for (i = 0; i < MAX_STACKS; i++) {
        if (!freed[i].p) {
            freed[i].p = p;
            freed[i].size = size;
            return;
        }
    }
    /* not kept: the bytes stay unused (a leak inside the pool, never a write outside it) */
}

void khr_arm_switch(unsigned long *save_sp, unsigned long load_sp);
void khr_arm_trampoline(void);

/* context_switch.S */

static unsigned long current_sp(void)
{
    unsigned long sp;
    __asm__ volatile("mov %0, sp" : "=r"(sp));
    return sp;
}

static void check(const khr_host_context *c, unsigned long sp, unsigned int bytes)
{
    const unsigned int *at;
    if (!c || !c->stack)
        return; /* the host's own thread */
    if (sp < (unsigned long)c->stack + RED_ZONE || sp > (unsigned long)c->stack + c->stack_size)
        fatal("sp outside the stack", c, sp, 0);
    if ((at = damaged(c->stack + RED_ZONE - bytes, bytes)))
        fatal("the red zone was written (stack overrun)", c, sp, at);
}

khr_host_context *khr_host_context_current(void)
{
    if (!running)
        running = &main_context;
    return running;
}

void khr_host_context_check(void)
{
    const khr_host_context *c = khr_host_context_current();
    const unsigned int *at, part = POOL_GUARD / 8;
    int i;
    check(c, current_sp(), RED_ZONE);
    checks++;
    if (pool && (at = damaged(pool + checks % 8 * part, part)))
        fatal("the pool's guard was written", c, current_sp(), at);
    for (i = 0; i < MAX_STACKS; i++) {
        if (!stacks[i].hi || !stacks[i].c->again)
            continue;
        stacks[i].c->again = 0;
        if ((at = damaged(stacks[i].c->stack, RED_ZONE)))
            fatal("the red zone was written (stack overrun)", stacks[i].c, stacks[i].c->sp, at);
    }
}

static void start(khr_host_context *self)
{
    self->entry(self->arg);
    fprintf(stderr, "khrevita: a host context's entry returned\n");
    khr_host_fatal();
}

khr_host_context *khr_host_context_create(void (*entry)(void *), void *arg, unsigned int stack_size)
{
    khr_host_context *c = calloc(1, sizeof *c);
    unsigned long *frame, top;
    int i;
    if (!c) {
        fprintf(stderr, "khrevita: no memory for a context\n");
        khr_host_fatal();
    }
    stack_size = (stack_size + 15u) & ~15u;
    if (stack_size < RED_ZONE * 2) {
        fprintf(stderr, "khrevita: a %u-byte context stack is too small\n", stack_size);
        khr_host_fatal();
    }
    c->stack = stack_alloc(stack_size);
    if (!c->stack) {
        fprintf(stderr, "khrevita: no room for a %u-byte context stack (%lu of %lu bytes of the pool used)\n",
                stack_size, (unsigned long)(pool_next - pool), (unsigned long)(pool_end - pool));
        khr_host_fatal();
    }
    if ((unsigned long)c->stack < pool_lo + POOL_GUARD || (unsigned long)c->stack + stack_size > pool_hi) {
        fprintf(stderr, "khrevita: a context stack %p (%u bytes) outside the pool\n", (void *)c->stack, stack_size);
        khr_host_fatal();
    }
    fill(c->stack, stack_size); /* the red zone, and a high-water mark for khr_arm_stack_report */
    c->stack_size = stack_size;
    c->entry = entry;
    c->arg = arg;
    for (i = 0; i < MAX_STACKS; i++) {
        if (!stacks[i].hi) {
            stacks[i].lo = (unsigned long)c->stack;
            stacks[i].hi = (unsigned long)c->stack + stack_size;
            stacks[i].c = c;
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
    khr_host_context *leaving = khr_host_context_current();
    check(leaving, current_sp(), leaving->looked == checks ? EDGE : RED_ZONE);
    leaving->again = leaving->looked == checks;
    leaving->looked = checks;
    if (to->stack && (to->sp < (unsigned long)to->stack + RED_ZONE || to->sp > (unsigned long)to->stack + to->stack_size))
        fatal("switch to a context whose saved sp is outside its stack", to, to->sp, 0);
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

/* The deepest use of any stack in use, from the fill left untouched (for the memory report). */
void khr_arm_stack_report(FILE *out)
{
    unsigned long deepest = 0, size = 0;
    int i, n = 0;
    for (i = 0; i < MAX_STACKS; i++) {
        const unsigned int *w;
        unsigned long used;
        if (!stacks[i].hi)
            continue;
        n++;
        for (w = (const unsigned int *)stacks[i].lo; (unsigned long)w < stacks[i].hi && *w == FILL; w++)
            ;
        used = stacks[i].hi - (unsigned long)w;
        if (used > deepest) {
            deepest = used;
            size = stacks[i].hi - stacks[i].lo;
        }
    }
    fprintf(out, "khrevita: context stacks: %d in use, pool %lu of %lu KiB, deepest use %lu of %lu KiB\n", n,
            (unsigned long)(pool_next - pool) / 1024, (unsigned long)(pool_end - pool) / 1024, deepest / 1024,
            size / 1024);
}
