/* khr_context.h on Linux: ucontext (getcontext/makecontext/swapcontext). */
#include "khr_context.h"

#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <ucontext.h>

struct khr_host_context {
    ucontext_t uc;
    void *stack;
    unsigned int stack_size;
    void (*entry)(void *);
    void *arg;
};

static khr_host_context main_context;
static khr_host_context *running;

khr_host_context *khr_host_context_current(void)
{
    if (!running)
        running = &main_context;
    return running;
}

static void start(unsigned int lo)
{
    /* makecontext passes int arguments; one is enough on 32-bit */
    khr_host_context *self = (khr_host_context *)(unsigned long)lo;
    self->entry(self->arg);
    fprintf(stderr, "khrevita: a host context's entry returned\n");
    abort();
}

/* Stacks live below 0x80000000: the game tests bit 31 of a pointer it was
 * handed as a file name to tell a packed file id from a string
 * (FileLoader_LoadAlloc), and on the DS no address has it set. mmap is asked
 * for addresses from 0x40000000 up and the result checked. */
static void *low_stack(unsigned int size)
{
    static unsigned long hint = 0x40000000ul;
    void *p = mmap((void *)hint, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) {
        perror("khrevita: context stack");
        abort();
    }
    if ((unsigned long)p + size > 0x80000000ul) {
        fprintf(stderr, "khrevita: context stack at %p: not below 0x80000000\n", p);
        abort();
    }
    hint = (unsigned long)p + size + 0x1000; /* a gap page between stacks */
    return p;
}

khr_host_context *khr_host_context_create(void (*entry)(void *), void *arg,
                                          unsigned int stack_size)
{
    khr_host_context *c = calloc(1, sizeof *c);
    if (!c)
        abort();
    c->stack = low_stack(stack_size);
    c->stack_size = stack_size;
    c->entry = entry;
    c->arg = arg;
    getcontext(&c->uc);
    c->uc.uc_stack.ss_sp = c->stack;
    c->uc.uc_stack.ss_size = stack_size;
    c->uc.uc_link = 0;
    makecontext(&c->uc, (void (*)(void))start, 1, (unsigned int)(unsigned long)c);
    return c;
}

void khr_host_context_switch(khr_host_context *from, khr_host_context *to)
{
    khr_host_context_current();
    running = to;
    if (from)
        swapcontext(&from->uc, &to->uc);
    else
        setcontext(&to->uc);
}

void khr_host_context_destroy(khr_host_context *c)
{
    if (!c || c == &main_context || c == running)
        return;
    munmap(c->stack, c->stack_size);
    free(c);
}

void khr_host_context_stack(khr_host_context *c, unsigned long *sp, unsigned long *top)
{
#if defined(__i386__)
    *sp = (unsigned long)c->uc.uc_mcontext.gregs[REG_ESP];
#else
    *sp = 0;
#endif
    *top = c->stack ? (unsigned long)c->stack + c->stack_size : 0;
}

void khr_host_context_check(void)
{
    /* mmap'd stacks: a run past one faults on the gap page below it */
}
