/* The OS tick (OS_GetTick, OS_SetTick): on the DS timer 0 counts at
 * 33.513982 MHz / 64 and its overflow interrupt carries the upper bits. The
 * register model has no running timers, so the tick comes from the host clock
 * instead, from the same start as the VBlank clock. These replace the game's
 * C units of the same names (OS_SetTick also stored to IF directly, which in
 * the plain register model cleared every other pending interrupt).
 *
 * Not modelled: OS alarms (timer 1 and its interrupt). */
#include "khr_runtime.h"

#define TICK_HZ (33513982.0 / 64.0)

static unsigned long long offset; /* OS_SetTick's value minus the clock's then */

static unsigned long long clock_ticks(void)
{
    return (unsigned long long)(khr_seconds() * TICK_HZ);
}

unsigned long long OS_GetTick_02003fd4(void)
{
    return (clock_ticks() + offset) & 0xffffffffffffull;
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
