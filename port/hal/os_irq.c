/* The ARM9 IRQ path: NitroSDK's dispatcher (OS_IrqHandler) and its return path
 * with a thread switch (OS_IrqHandler_ThreadSwitch), as C. The runtime takes an
 * IRQ at a delivery point by calling khr_irq_take (port/runtime/khr_irq.c).
 *
 * Adapted from khdays-port port/hal/sdk_irq.c (commit 2037f79a171524eafcf40a1d641b16da14667a64),
 * MIT, Copyright (c) 2026 Yokimitsuro and contributors. Changes: Re:coded's
 * symbols (data_027e0000 the IRQ table, data_027e00a0 the IRQ thread queue,
 * data_02056b6c the reschedule state), native pointers. */
#include "hal.h"
#include "khr_runtime.h"

#include <stdio.h>
#include <stdlib.h>

static int khr_trace_irq = -1;

typedef void (*irq_fn)(void);
extern irq_fn data_027e0000[]; /* OS_IRQTable */
extern void *data_027e00a0[2]; /* OSi_IrqThreadQueue: head, tail */

typedef struct {
    u16 isNeedRescheduling;
    u16 irqDepth;
    u8 *current;
    u8 *list;
    void (*switchCallback)(void *from, void *to);
} RescheduleState;
extern RescheduleState data_02056b6c;

#define T_STATE(t) (*(volatile u32 *)((t) + 0x64))
#define T_STATE16(t) (*(volatile u16 *)((t) + 0x64))
#define T_NEXT(t) (*(u8 *volatile *)((t) + 0x68))
#define T_QUEUE(t) (*(void *volatile *)((t) + 0x78))
#define T_PREV(t) (*(void *volatile *)((t) + 0x7c))
#define T_LINK_NEXT(t) (*(u8 *volatile *)((t) + 0x80))

extern int OS_SaveContext_02002e48(void *context);
extern void OS_LoadContext_02002e94(void *context);

/* the CPSR the IRQ interrupted (the assembly's spsr) */
static u32 interrupted_cpsr;

void OS_IrqHandler_ThreadSwitch_01ff81b0(void);

/* OS_IrqHandler: acknowledge the lowest set bit of IE & IF (the assembly's CLZ
 * loop ends on the lowest), call its handler, then the return path. */
void OS_IrqHandler_01ff8158(void)
{
    u32 pending, index = 0;
    if (KHR_IO32(0x04000208u) == 0)
        return;
    pending = KHR_IO32(0x04000210u) & KHR_IO32(0x04000214u);
    if (pending == 0)
        return;
    while ((pending & (1u << index)) == 0)
        index++;
    khr_irq_ack(1u << index);
    if (khr_trace_irq)
        fprintf(stderr, "khrevita: IRQ %u -> %p\n", index, (void *)data_027e0000[index]);
    data_027e0000[index]();
    OS_IrqHandler_ThreadSwitch_01ff81b0();
}

void OS_IrqHandler_ThreadSwitch_01ff81b0(void)
{
    RescheduleState *st = &data_02056b6c;
    u8 *t = data_027e00a0[0], *next, *current;

    if (t) {
        do {
            T_STATE(t) = 1; /* OS_THREAD_STATE_READY */
            T_QUEUE(t) = 0;
            T_PREV(t) = 0;
            next = T_LINK_NEXT(t);
            T_LINK_NEXT(t) = 0;
            t = next;
        } while (t);
        data_027e00a0[0] = 0;
        data_027e00a0[1] = 0;
        st->isNeedRescheduling = 1;
    }
    if (st->isNeedRescheduling == 0)
        return;
    st->isNeedRescheduling = 0;
    for (t = st->list; t && T_STATE16(t) != 1; t = T_NEXT(t))
        ;
    if (!t)
        return;
    current = st->current;
    if (t == current)
        return;
    if (st->switchCallback)
        st->switchCallback(current, t);
    st->current = t;
    /* save the interrupted thread with the CPSR it was interrupted in, resume
     * the chosen one (the OSContext is the first member of OSThread) */
    OS_SaveContext_02002e48(current);
    *(u32 *)current = interrupted_cpsr;
    OS_LoadContext_02002e94(t);
}

/* Takes the IRQ exception if one is pending and unmasked: IRQ mode with IRQs
 * disabled, then the handler. Returns 1 if it did. */
int khr_irq_take(void)
{
    u32 saved;
    if ((khr_cpsr & KHR_PSR_IRQ) || KHR_IO32(0x04000208u) == 0)
        return 0;
    if ((KHR_IO32(0x04000210u) & KHR_IO32(0x04000214u)) == 0)
        return 0;
    if (khr_trace_irq < 0)
        khr_trace_irq = getenv("KHR_TRACE_IRQ") != 0;
    saved = khr_cpsr;
    interrupted_cpsr = saved;
    khr_cpsr = (saved & ~0x1fu) | KHR_PSR_IRQ | KHR_MODE_IRQ;
    OS_IrqHandler_01ff8158();
    khr_cpsr = saved;
    return 1;
}
