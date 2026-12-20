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

khr_host_context *khr_host_context_create(void (*entry)(void *), void *arg,
                                          unsigned int stack_size)
{
    khr_host_context *c = calloc(1, sizeof *c);
    if (!c)
        abort();
    c->stack = mmap(0, stack_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (c->stack == MAP_FAILED) {
        perror("khrevita: context stack");
        abort();
    }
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
