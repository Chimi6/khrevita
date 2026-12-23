/* OS alarms: timer 1 and its interrupt. The SDK programs timer 1 to overflow
 * when the alarm queue's first alarm is due (OSi_SetTimer, SetAlarmTimer_020040f4)
 * and its interrupt runs OSi_AlarmHandler, which fires the due alarms. Natively
 * there are no running timers: the port's OSi_SetTimer records the due tick
 * (OS_GetTick, from the host clock, khr_tick.c), does what the routine does
 * besides (the timer callback set, IE bit 4), and the delivery points
 * (khr_irq_poll) raise IF bit 4 once the tick is reached. The movie player's
 * frame timer is such an alarm. */
#include "khr_runtime.h"

#include <stdio.h>

#include "khr_hw.h"
#define IO16(off) (*(volatile unsigned short *)(khr_hw_io + (off)))

typedef unsigned long long OSTick;

struct OSAlarm {
    void (*handler)(void *);
    void *arg;
    unsigned int tag;
    khr_u64_a4 fire; /* +0x0c: 4-aligned, as mwcc (ATPCS) and i386 lay it out; the ARM EABI would put a
                      * plain u64 at +0x10 (the Vita and armhf read the wrong words: docs/port/arm.md) */
};
_Static_assert(__builtin_offsetof(struct OSAlarm, fire) == 0x0c, "OSAlarm.fire must be at +0x0c");

extern OSTick OS_GetTick_02003fd4(void);
extern OSTick OS_GetTick_raw(void); /* khr_tick.c: without moving the fast clock */
extern void OSi_EnterTimerCallback_02001eec(unsigned int timer, void (*callback)(void *), void *arg);
extern unsigned int OS_EnableIrqMask_02001f5c(unsigned int mask);
extern void OSi_AlarmHandler_0200442c(void);

#define ALARM_TIMER 1
#define IRQ_TIMER1 (1u << 4)
#define TM1CNT_H 0x106

static int armed;
static OSTick due;

/* OSi_SetTimer (SetAlarmTimer_020040f4): arm timer 1 for `alarm`. */
void SetAlarmTimer_020040f4(struct OSAlarm *alarm)
{
    IO16(TM1CNT_H) = 0;
    OSi_EnterTimerCallback_02001eec(ALARM_TIMER, (void (*)(void *))OSi_AlarmHandler_0200442c, 0);
    due = alarm->fire;
    armed = 1;
    IO16(TM1CNT_H) = 0x00c1; /* enabled, IRQ, prescaler 64 */
    OS_EnableIrqMask_02001f5c(IRQ_TIMER1);
}

void khr_alarm_poll(void)
{
    /* OSi_AlarmHandler stops the timer (control 0) first; a stopped timer
     * does not fire */
    if (!armed || !(IO16(TM1CNT_H) & 0x0080))
        return;
    if ((long long)(OS_GetTick_02003fd4() - due) >= 0) {
        armed = 0;
        khr_irq_raise(IRQ_TIMER1);
    }
}

long long khr_alarm_cycles_left(void)
{
    long long left;
    if (!armed || !(IO16(TM1CNT_H) & 0x0080))
        return -1;
    left = (long long)(due - OS_GetTick_raw());
    return left > 0 ? left * 64 : 0;
}

/* for a hang report (khr_movie_watch.c) */
void khr_alarm_report(void)
{
    fprintf(stderr, "khrevita:   alarm timer: armed %d, control %04x, due %llu, now %llu\n", armed, IO16(TM1CNT_H),
            (unsigned long long)due, (unsigned long long)OS_GetTick_raw());
}
