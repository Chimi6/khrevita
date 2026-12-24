/* Interrupts and time. VBlank runs at the DS's 59.8261 Hz on the host clock:
 * the ticks due are worked out from the elapsed time at each delivery point, so
 * there is no timer thread and nothing runs behind the game's back.
 *
 * Fast clock (KHR_FAST=1, the default when headless; KHR_FAST=0 turns it off):
 * time is a virtual count of ARM9 bus cycles (33.513982 MHz) that moves only
 * when the game waits. A halt or BIOS wait jumps to the next event (the next
 * VBlank, OS alarm or sound alarm), a spin on the VBlank counter does the same,
 * and each OS_GetTick read moves it one tick (so loops timed by the tick end).
 * Nothing depends on the host's speed, so a scripted run sees the same frames
 * every time and goes as fast as the CPU allows. KHR_FAST_UNTIL=N runs the fast clock to displayed
 * frame N and the host clock from there on (timed device runs: a scripted route to a scene, then
 * real time). A tick
 * raises VBlank (IF bit 0, when DISPSTAT enables it), advances the vblank
 * counter the ARM7 keeps at 0x027ffc3c, and refreshes the ARM7's button word.
 * The IRQ is then taken if IME, IE and the CPSR allow (hal/os_irq.c). */
#include "khr_runtime.h"

#include <stdio.h>
#include <stdlib.h>

#include "khr_hw.h"
#include "khr_prof.h"
#include "../render/khr_power.h"

/* the ARM7 clock over 263 lines of 2130 cycles: 59.8261 Hz */
#define VBLANK_HZ (33513982.0 / (263.0 * 2130.0))

#define IO16(off) (*(volatile unsigned short *)(khr_hw_io + (off)))
#define IO32(off) (*(volatile unsigned int *)(khr_hw_io + (off)))

int khr_irq_take(void); /* hal/os_irq.c */

#define BUS_HZ 33513982.0
#define BUS_CYCLES_HZ 33513982ull
/* The fast clock's VBlank in bus cycles. The DS's is 263 * 2130 = 560,190; the input scripts were walked with twice that
 * (what is timed by the tick, movies and sound among them, runs twice as fast against the frames), so that stays the
 * default, and KHR_FAST=2 gives the DS's (docs/port/oracle.md, docs/tech_debt.md). */
#define CYCLES_PER_VBLANK (263ull * 2130ull * (fast == 2 ? 1ull : 2ull))

static unsigned long long start_count, frequency;
static unsigned long long ticks_done;
static int fast; /* 0 the host clock, 1 the fast clock, 2 the fast clock at the DS's cycles per VBlank */
static unsigned long long vcycles; /* fast clock: bus cycles since start */
static unsigned long long base_ticks, base_cycles; /* the fast clock's when the host clock took over */
static unsigned long fast_until;   /* KHR_FAST_UNTIL: the frame the host clock takes over at (0: never) */

/* The console asleep (or the program suspended): the host's counter may go on meanwhile, and the game and its sound would then
 * make up for the hours at once (the sound's thread, above all others, played them all in silence, and the 3D's helper beside
 * it never ran). So the time does not count, as in the settings menu. Both the game's thread and the sound's note when they last
 * looked at the clock (in units of about a millisecond, so that a word holds it for both); when neither did for STOPPED units,
 * everything stood still. A load that holds the game's thread up is not that: the sound's thread goes on looking. Only the
 * game's thread moves the clock's start, with the sound's lock held, as the sound's thread reads it (64 bits: two words). */
#define STOPPED 2000u
static unsigned int seen; /* when either thread looked last */
static unsigned int seen_shift;
static int clock_held; /* khr_clock_hold */

/* The host's counter as the game sees it: `speed` times as fast while the player speeds the game up (khr_speed_set). Everything in the game goes by
 * this one clock, the sound's driver with it. The sound's thread reads it with its lock held, which a change of the speed takes too. */
static int speed = 1;
static unsigned long long sped_from, sped_extra; /* the host's when the speed was set; what the faster times before that added */

static unsigned long long game_counter(void)
{
    const unsigned long long host = khr_host_counter();
    return speed == 1 ? host + sped_extra : host + sped_extra + (host - sped_from) * (unsigned int)(speed - 1);
}

int khr_speed(void)
{
    return speed;
}

void khr_speed_set(int times)
{
    unsigned long long now;
    if (times == speed || times < 1)
        return;
    khr_sound_lock();
    now = khr_host_counter();
    sped_extra += (now - sped_from) * (unsigned int)(speed - 1);
    sped_from = now;
    speed = times;
    khr_sound_unlock();
    fprintf(stderr, "khrevita: frame %lu: speed %d\n", khr_frame_number(), times);
}

static unsigned int not_seen_for(unsigned long long now)
{
    const unsigned int gap = (unsigned int)(now >> seen_shift) - __atomic_load_n(&seen, __ATOMIC_RELAXED);
    return gap < 0x80000000u ? gap : 0; /* (the other thread looked a moment later) */
}

static void look(unsigned long long now)
{
    __atomic_store_n(&seen, (unsigned int)(now >> seen_shift), __ATOMIC_RELAXED);
}

/* The host's counter, for the game's thread. */
static unsigned long long host_now(void)
{
    const unsigned long long now = game_counter();
    if (!clock_held) {
        const unsigned int gap = not_seen_for(now);
        if (gap > STOPPED) {
            khr_sound_lock();
            start_count += (unsigned long long)(gap - 1) << seen_shift;
            look(now);
            khr_sound_unlock();
            fprintf(stderr, "khrevita: everything stood still for %u s: not counted\n",
                    (unsigned int)(((unsigned long long)gap << seen_shift) / frequency));
            khr_power_awake();
        } else {
            look(now);
        }
    }
    return now;
}

void khr_time_start(void)
{
    const char *env = getenv("KHR_FAST");
    fast = env && *env ? atoi(env) : khr_headless();
    env = getenv("KHR_FAST_UNTIL");
    fast_until = env && *env ? strtoul(env, NULL, 10) : 0;
    if (fast_until)
        fast = 1;
    frequency = khr_host_counter_hz();
    start_count = game_counter();
    for (seen_shift = 0; frequency >> seen_shift > 1500; seen_shift++)
        ;
    look(start_count);
    ticks_done = 0;
    vcycles = 0;
    if (fast)
        fprintf(stderr, "khrevita: fast clock (time moves only when the game waits)\n");
}

int khr_fast_clock(void)
{
    return fast;
}

/* The game held (the settings menu): on the host clock the time held does not count, so the game goes on
 * where it stopped instead of catching up. */
void khr_clock_hold(int on)
{
    static unsigned long long held_at;
    /* The sound stops before the clock is read and goes on after its start has moved: with the sound going first, its thread
     * could see the whole time held as passed and play it all at once. */
    if (on)
        khr_sound_hold(1);
    if (!fast) {
        const unsigned long long now = on ? host_now() : game_counter();
        if (on)
            held_at = now;
        else if (held_at)
            start_count += now - held_at;
        look(now);
        clock_held = on;
    }
    if (!on)
        khr_sound_hold(0);
}

/* KHR_FAST_UNTIL: at that frame the host clock goes on from where the fast clock is (no jump). */
static void switch_clock(void)
{
    if (!fast || !fast_until || khr_frame_number() < fast_until)
        return;
    fast_until = 0;
    /* the VBlank count and the bus cycles go on from the fast clock's (which count VBlanks and cycles
     * in their own proportion) */
    start_count = game_counter();
    base_ticks = ticks_done;
    base_cycles = vcycles;
    look(start_count);
    __sync_synchronize();
    fast = 0; /* last: the sound's thread goes by it */
    fprintf(stderr, "khrevita: host clock from frame %lu on\n", khr_frame_number());
}

void khr_clock_advance(unsigned long long cycles)
{
    if (fast)
        vcycles += cycles;
}

static unsigned long long ticks_due(void)
{
    if (fast)
        return vcycles / CYCLES_PER_VBLANK;
    unsigned long long elapsed = host_now(); /* (it may move start_count) */
    elapsed -= start_count;
    return base_ticks + (unsigned long long)((double)elapsed / (double)frequency * VBLANK_HZ);
}

double khr_seconds(void)
{
    if (fast)
        return (double)vcycles / BUS_HZ;
    return (double)khr_bus_cycles() / BUS_HZ;
}

/* In integers, so that no host's floating point (x87's extended precision, ARM's doubles) moves
 * the OS tick or a sound alarm by a cycle (docs/port/arm.md). */
static unsigned long long cycles_at(unsigned long long now)
{
    const unsigned long long elapsed = now - start_count;
    return base_cycles + elapsed / frequency * BUS_CYCLES_HZ + elapsed % frequency * BUS_CYCLES_HZ / frequency;
}

unsigned long long khr_bus_cycles(void)
{
    unsigned long long now;
    if (fast)
        return vcycles;
    now = host_now(); /* (it may move start_count) */
    return cycles_at(now);
}

/* The same for the sound's side, under its lock, from either thread: 0 when everything stood still and the game's thread has
 * not moved the clock's start yet. */
int khr_bus_cycles_sound(unsigned long long *cycles)
{
    unsigned long long now;
    if (fast) {
        *cycles = vcycles;
        return 1;
    }
    now = game_counter();
    if (!clock_held) {
        if (not_seen_for(now) > STOPPED)
            return 0;
        look(now);
    }
    *cycles = cycles_at(now);
    return 1;
}

/* fast clock: move to the next thing that would wake a halted CPU */
static void advance_to_next_event(void)
{
    unsigned long long next = (vcycles / CYCLES_PER_VBLANK + 1) * CYCLES_PER_VBLANK;
    long long s, t;
    if ((t = khr_alarm_cycles_left()) >= 0 && vcycles + (unsigned long long)t < next)
        next = vcycles + (unsigned long long)t;
    if ((s = khr_sound_cycles_left()) >= 0) {
        unsigned long long c = (unsigned long long)s + 1;
        if (vcycles + c < next)
            next = vcycles + c;
    }
    if (next <= vcycles)
        next = vcycles + 1;
    vcycles = next;
}

unsigned int khr_vblank_ticks(void)
{
    return (unsigned int)ticks_done;
}

void khr_irq_raise(unsigned int bits)
{
    IO32(0x214) |= bits;
}

void khr_irq_ack(unsigned int bits)
{
    IO32(0x214) &= ~bits;
}

static void vblank(unsigned long long count)
{
    volatile unsigned int *counter = (volatile unsigned int *)KHR_HW(0x027ffc3cu);
    *counter += (unsigned int)count;
    IO16(0x004) |= 1;   /* DISPSTAT: in VBlank */
    IO16(0x006) = 192;  /* VCOUNT: first VBlank line */
    khr_dma_vblank();
    if (IO16(0x004) & 0x0008)
        khr_irq_raise(1);
    khr_wm_vblank();
    khr_display_vblank();
}

/* On the host clock a delivery point reads the clock every 8th time, and works out what is due at most every 0.1 ms (`always`:
 * both, for the places that wait). There is one at each OS_RestoreInterrupts, 44 for each 512 bytes a file is read in, and
 * on the Vita to read the clock takes a system call and what is due three more and 64-bit divisions: most of what loading a
 * battle took (docs/port/vita.md, "Loading a battle"). An interrupt already raised is taken at every one. */
static unsigned long long looked_at;
static unsigned int passed;
static int look_due(int always)
{
    unsigned long long now;
    if (fast)
        return 1;
    if (!always && ++passed & 7)
        return 0;
    now = game_counter();
    if (!always && now - looked_at < frequency / 10000)
        return 0;
    looked_at = now;
    return 1;
}

/* Test switches for the host clock: KHR_STALL=<frame>:<ms>[:<every>] stops the game's thread that long in the VBlank of that
 * frame (and again every so many frames), while the sound's looks at the clock as ever; KHR_SLEEP=<frame>:<ms> stops
 * everything, as when the console sleeps; KHR_JITTER=<us> makes one delivery in eight take up to that much longer, at random. */
static void test_delays(int ticked)
{
    static int on = -1;
    static unsigned long at, every, sleep_at;
    static unsigned int stall_ms, sleep_ms, jitter, seed = 1;
    if (on < 0) {
        const char *s = getenv("KHR_STALL"), *j = getenv("KHR_JITTER"), *z = getenv("KHR_SLEEP");
        if (s)
            sscanf(s, "%lu:%u:%lu", &at, &stall_ms, &every);
        if (j)
            sscanf(j, "%u:%u", &jitter, &seed);
        if (z)
            sscanf(z, "%lu:%u", &sleep_at, &sleep_ms);
        on = s || j || z;
    }
    if (!on || fast)
        return;
    if (ticked && at && khr_frame_number() >= at) {
        at = every ? khr_frame_number() + every : 0;
        for (unsigned int ms = 0; ms < stall_ms; ms += 100) {
            khr_host_sleep_ms(stall_ms - ms < 100 ? stall_ms - ms : 100);
            (void)host_now();
        }
    }
    if (ticked && sleep_at && khr_frame_number() >= sleep_at) {
        sleep_at = 0;
        khr_host_sleep_ms(sleep_ms);
    }
    if (jitter) {
        seed = seed * 1103515245u + 12345u;
        if ((seed >> 16 & 7) == 0)
            khr_host_sleep_us((seed >> 8) % jitter);
    }
}

static int delivering; /* in deliver(): the display and the alarms read the tick themselves */

/* the VBlanks and alarms that fell due raise their flags (and the display draws) */
static int deliver(void)
{
    unsigned long long due;
    int ticked = 0;
    delivering = 1;
    switch_clock();
    due = ticks_due();
    if (due > ticks_done) {
        if (due > ticks_done + 1)
            khr_power_late((unsigned int)(due - ticks_done - 1));
        khr_prof_ticks((unsigned long)(due - ticks_done));
        vblank(due - ticks_done);
        ticks_done = due;
        ticked = 1;
    }
    test_delays(ticked);
    khr_sound_alarms();
    khr_sound_poll();
    khr_alarm_poll();
    delivering = 0;
    return ticked;
}

static int waiting; /* in khr_irq_wait: the game sleeps until an interrupt */

extern unsigned int khr_cpsr; /* hal/os_cpu.c */
static void poll(int always)
{
    const int slept = waiting;
    int ticked;
    waiting = 0; /* (a handler may switch to a thread that polls for itself) */
    khr_prof_count(KHR_COUNT_POLLS, 1);
    ticked = look_due(always) && deliver();
    /* every pending source, as the DS re-enters the handler at once while IE &
     * IF is non-zero (one per poll let VBlank starve the higher bits); a handler may switch threads */
    for (int i = 0; i < 32 && khr_irq_take(); i++)
        ;
    /* The VBlank's picture waits for the textures that the game loads in it: a game that slept until this VBlank sends
     * them once it wakes (func_02014008, patched to call khr_display_loaded); one that was at work does not get to it
     * before the DS draws. */
    if (ticked && !slept && (khr_cpsr & 0x1f) != 0x12)
        khr_display_loaded();
}

void khr_irq_poll(void)
{
    poll(0);
}

/* A place where the DS would take a due interrupt by itself (khr_runtime.h): on the host clock, a delivery
 * point when a VBlank or the OS alarm is due and interrupts are enabled. Natively interrupts come only at
 * delivery points, and some of the game's loops reach none while they wait for what an interrupt does. Met:
 * after Start skips a movie the movie loop (RunMoviePlaybackState_020a7414, ov022, patched to call this)
 * waits for the fade the VBlank moves on, with no delivery point left in it: the game froze there on the
 * real clock. Reads of the OS tick (khr_tick.c) call it too, for loops timed by the tick. On the fast clock
 * time moves only when the game waits, so there it does nothing until it has been called 65,536 times with the clock
 * standing still: the same loop, met when Start skips a movie whose sound no longer waits (the run hung for ever). */
void khr_irq_async(void)
{
    if (delivering || (khr_cpsr & 0x80u))
        return;
    if (fast) {
        static unsigned long long still_at;
        static unsigned int calls;
        if (vcycles != still_at) {
            still_at = vcycles;
            calls = 0;
        } else if (++calls >= 0x10000) {
            calls = 0;
            advance_to_next_event();
            poll(1);
        }
        return;
    }
    if (ticks_due() <= ticks_done && khr_alarm_cycles_left() != 0)
        return;
    poll(1);
}

/* Each turn of the loop of a movie played in a field (RunMoviePlaybackState_020a7414, patched to call this): a delivery
 * point, and on the host clock a short sleep when the last eight turns took next to no time, for then the loop only looks at
 * the clock until the film's next frame is due. The title's movies have a loop of their own (func_01ff80d4). */
void khr_movie_wait(void)
{
    static unsigned long long last;
    static unsigned int quick;
    khr_irq_async();
    if (fast)
        return;
    quick = (game_counter() - last) * 1000000 / frequency < 100 ? quick + 1 : 0;
    if (quick >= 8) {
        khr_prof_begin(KHR_PROF_WAIT);
        khr_host_sleep_us(200);
        khr_prof_end(KHR_PROF_WAIT);
    }
    last = game_counter();
}

void khr_irq_wait(void)
{
    unsigned long long due;
    khr_display_loaded(); /* the last VBlank's picture, if nothing was loaded for it */
    due = ticks_due();
    /* an interrupt already pending (a PXI reply queued while the thread went
     * to sleep) wakes the CPU at once */
    int pending = IO32(0x208) && (IO32(0x210) & IO32(0x214));
    if (fast) {
        if (due <= ticks_done && !pending)
            advance_to_next_event();
    } else if (due <= ticks_done && !pending) {
        /* sleep to the next tick */
        unsigned long long next = start_count + (unsigned long long)((double)(ticks_done + 1 - base_ticks) / VBLANK_HZ *
                                             (double)frequency) + 1;
        unsigned long long now = game_counter();
        static unsigned long long woke; /* the end of the last sleep: the game has worked since */
        if (next > now) {
            if (woke)
                khr_power_worked((unsigned int)((now - woke) * 1000000 / frequency));
            /* the game's last store before it waits is its SwapBuffers, which the register hook would only see at the
             * VBlank (render/khr_gx.c): the list closed now, the 3D's helper has the wait to work in */
            khr_gx_flush();
            khr_prof_begin(KHR_PROF_WAIT);
            /* asleep to the end: a spin of the last part of a millisecond cost 3 % of a core all the time */
            do {
                khr_host_sleep_us((unsigned int)((next - now) * 1000000 / frequency / (unsigned int)speed) + 1);
                now = game_counter();
            } while (now < next);
            woke = now;
            khr_prof_end(KHR_PROF_WAIT);
        }
    }
    waiting = 1;
    poll(1);
}

/* func_01ff80d4 (ITCM): returns the VBlank handler's frame counter
 * (data_020569cc). The movie scene's loop (MovieScene_Run) spins on it with no
 * other SDK call, waiting for the count to change; natively nothing delivers
 * VBlank or the movie's frame alarm during such a spin, so reading the counter
 * is a delivery point. On the fast clock a run of reads with nothing changed
 * is a spin, which waits for the next event. The run must be long: code that
 * only looks at the count reads it several times a frame (the Stat Matrix
 * about six), and taking each repeat as a spin made every such frame last six
 * VBlanks. */
#define SPIN_READS 256
#define HOST_SPIN_READS 32
extern unsigned int data_020569cc[];
unsigned int func_01ff80d4(void)
{
    static unsigned int last, same;
    static unsigned long long last_at = ~0ull;
    if (fast && last_at == vcycles && data_020569cc[0] == last) {
        if (++same >= SPIN_READS) {
            same = 0;
            advance_to_next_event();
        }
    } else if (!fast && data_020569cc[0] == last) {
        /* the same spin on the host clock (a movie's loop between its frames: a core at 94 % on the Vita): asleep a
         * little at a time, as alarms and the movie's own work may end it before the next VBlank */
        if (++same >= HOST_SPIN_READS && ticks_due() <= ticks_done) {
            khr_prof_begin(KHR_PROF_WAIT);
            khr_host_sleep_us(200);
            khr_prof_end(KHR_PROF_WAIT);
        }
    } else {
        same = 0;
    }
    poll(1);
    last = data_020569cc[0];
    last_at = vcycles;
    return last;
}
