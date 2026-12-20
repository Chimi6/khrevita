/* Host execution contexts: the small interface game threads run on. Linux
 * implements it with ucontext (port/host/linux/context_ucontext.c); the Vita
 * will implement it with its own switch. One host thread runs every context;
 * switches happen only where the game's scheduler asks. */
#ifndef KHR_CONTEXT_H
#define KHR_CONTEXT_H

typedef struct khr_host_context khr_host_context;

/* The context that is running now (the first call wraps the host's own thread). */
khr_host_context *khr_host_context_current(void);
/* A new context that will run entry(arg) on its own stack of stack_size bytes
 * when first switched to. entry must never return. */
khr_host_context *khr_host_context_create(void (*entry)(void *), void *arg,
                                          unsigned int stack_size);
/* Saves the running context into `from` and runs `to`. With from == NULL the
 * running context is abandoned (its stack may be freed later). */
void khr_host_context_switch(khr_host_context *from, khr_host_context *to);
/* Frees a context that is not running. */
void khr_host_context_destroy(khr_host_context *context);

/* Diagnostics: the saved stack pointer of a context that is not running, and
 * the end of its stack (0 for the host's own thread). */
void khr_host_context_stack(khr_host_context *context, unsigned long *sp, unsigned long *top);

#endif
