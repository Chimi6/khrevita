/* The OS tick (OS_GetTick, OS_SetTick): on the DS timer 0 counts at
 * 33.513982 MHz / 64 and its overflow interrupt carries the upper bits. The
 * register model has no running timers, so the tick comes from the host clock
 * instead, from the same start as the VBlank clock. These replace the game's
 * C units of the same names (OS_SetTick also stored to IF directly, which in
 * the plain register model cleared every other pending interrupt).
 *
 * On the fast clock (khr_irq.c) the tick is virtual too. */
#include "khr_runtime.h"

static unsigned long long offset; /* OS_SetTick's value minus the clock's then */

static unsigned long long clock_ticks(void)
{
    return khr_bus_cycles() / 64; /* the tick is 64 bus cycles */
}

unsigned long long OS_GetTick_raw(void)
{
    return (clock_ticks() + offset) & 0xffffffffffffull;
}

/* On the fast clock each read moves time on one tick, so a loop that waits
 * for the tick to reach a value ends (deterministically); on the host clock a
 * read is a delivery point when an interrupt is due (khr_irq_async). */
unsigned long long OS_GetTick_02003fd4(void)
{
    khr_clock_advance(64);
    khr_irq_async();
    return OS_GetTick_raw();
}

void OS_SetTick_02004084(unsigned long long count)
{
    offset = count - clock_ticks();
}

/* OS_GetTickLo: the low 16 bits (the timer's own count). */
unsigned int func_02003f5c(void)
{
    return (unsigned int)(OS_GetTick_02003fd4() & 0xffff);
}
