/* Power modes (khr_power.h, docs/port/vita.md "Power modes"). Our own code.
 *
 * On the owner's Vita the system grants an application a CPU of 333 or 444 MHz (less is asked for in vain), a bus of
 * 222 and a GPU of 41 to 222: so there are two CPU steps and a few GPU ones, chosen apart. Performance is the top of
 * both, Balanced the lower CPU step with a middle GPU. Auto and Battery saver follow the work. Every WINDOW VBlanks they
 * look at the busiest core's share, the longest of the game's own frames and the time a picture takes (from its VBlank to
 * being sent); before a
 * GPU step down, at the GPU's time for one picture (waited for that once). A step down is taken only when there has been
 * room for a while (the CPU's: with the figures longer by the clocks' ratio); near the limit it is a step up at once. A GPU that
 * falls behind holds up the swap before a picture is missed: that puts the GPU a step up, and missed pictures
 * both back to the top, without waiting for the window's end. A step that had to be taken back is not tried again for a
 * time that doubles each time, so that a scene on the edge does not swing. */
#include "khr_power.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "khr_layout.h"
#include "khr_runtime.h"

static const int cpu_steps[] = {333, 444};
static const int gpu_steps[] = {55, 83, 111, 166, 222};
enum { CPU_TOP = 1, GPU_TOP = 4, GPU_MIDDLE = 3 };

static const char *const names[KHR_POWER_COUNT] = {"auto", "performance", "balanced", "saver"};
static const char *const titles[KHR_POWER_COUNT] = {"Auto", "Performance", "Balanced", "Battery saver"};

#define WINDOW 15        /* VBlanks a look (a quarter of a second) */
#define CALM 8           /* looks with room before a step down (2 s) */
#define FULL 0.92        /* a core's share that asks for more */
#define BUSY 0.55        /* a core's share at the lowest step, below which slow game frames are not the CPU's doing */
#define SLOT 32500       /* microseconds: a game frame's two VBlanks, less a little */
#define HOLD_FIRST 24    /* looks before a step that failed is tried again (6 s), doubled up to HOLD_MOST (4 min) */
#define HOLD_MOST 960

static int mode = -1, idle, fixed = -1;
static int cpu = -1, gpu = -1; /* the steps in force */
static volatile unsigned int longest, gpu_done; /* the window's longest frame; the GPU's time for a picture, when asked */
static volatile int probe;

/* the `power` setting, or KHR_POWER=<its value> (measuring) */
int khr_power_mode(void)
{
    if (mode < 0) {
        const char *v = getenv("KHR_POWER") ? getenv("KHR_POWER") : khr_setting("power", names[KHR_POWER_AUTO]);
        int i;
        mode = KHR_POWER_AUTO;
        for (i = 0; i < KHR_POWER_COUNT; i++)
            if (!strcmp(v, names[i]))
                mode = i;
    }
    return mode;
}

const char *khr_power_title(int m)
{
    return m >= 0 && m < KHR_POWER_COUNT ? titles[m] : "?";
}

static int use_cpu, use_gpu, use_rate; /* khr_power_use_clocks, khr_power_use_rate */
static void start_steps(void);

int khr_power_native_rate(void)
{
    return use_rate ? use_rate == 30 : khr_power_mode() == KHR_POWER_SAVER;
}

void khr_power_use_rate(int pictures)
{
    use_rate = pictures;
}

void khr_power_use_clocks(int c, int g)
{
    use_cpu = g > 0 ? c : 0;
    use_gpu = g;
    cpu = gpu = -1; /* set anew, these or the mode's */
    if (use_cpu)
        khr_host_set_clocks(c, 222, g, g > 111 ? 166 : 111);
    else
        start_steps();
}

static const char *const sharp_names[KHR_SHARP_COUNT] = {"original", "sharp", "sharpest", "auto"};
static const char *const sharp_titles[KHR_SHARP_COUNT] = {"Original", "Sharp", "Sharpest", "Auto"};
/* Auto's, by power mode: what holds 60 in every scene measured, at clocks the mode has (docs/port/vita.md "Sharper 3D") */
static const int sharp_auto[KHR_POWER_COUNT] = {KHR_SHARP_TWICE, KHR_SHARP_SCREEN, KHR_SHARP_TWICE, KHR_SHARP_ORIGINAL};
static int sharp = -1, sharp_forced = -1, sharp_w, sharp_h;
static int sharp_eased; /* Performance, sharpness Auto: Sharp for a while, the GPU is behind (ease_sharpness) */

int khr_sharp_setting(void)
{
    if (sharp < 0) {
        /* (headless runs: the DS's own, so that their pictures stay the same) */
        const char *v = khr_setting("sharpness", sharp_names[khr_headless() ? KHR_SHARP_ORIGINAL : KHR_SHARP_AUTO]), *env = getenv("KHR_SHARP");
        int i;
        sharp = KHR_SHARP_AUTO;
        for (i = 0; i < KHR_SHARP_COUNT; i++)
            if (!strcmp(v, sharp_names[i]))
                sharp = i;
        if (env && sscanf(env, "%dx%d", &sharp_w, &sharp_h) == 2)
            sharp_forced = KHR_SHARP_TWICE;
        else if (env && *env)
            sharp_forced = atoi(env) < 0 || atoi(env) >= KHR_SHARP_AUTO ? 0 : atoi(env);
    }
    return sharp;
}

void khr_sharp_set(int level)
{
    khr_sharp_setting();
    if (level < 0 || level >= KHR_SHARP_COUNT)
        return;
    sharp = level;
    khr_setting_set("sharpness", sharp_names[level]);
}

void khr_sharp_use(int level)
{
    khr_sharp_setting();
    sharp_forced = level;
}

const char *khr_sharp_title(int level)
{
    return level >= 0 && level < KHR_SHARP_COUNT ? sharp_titles[level] : "?";
}

int khr_sharp(void)
{
    const int level = khr_sharp_setting();
    if (sharp_forced >= 0)
        return sharp_forced;
    if (level != KHR_SHARP_AUTO)
        return level;
    return sharp_eased && sharp_auto[khr_power_mode()] == KHR_SHARP_SCREEN ? KHR_SHARP_TWICE : sharp_auto[khr_power_mode()];
}

int khr_sharp_size(int level, int lower, int cols, int *w, int *h)
{
    if (!khr_layout_sharp_size(lower, cols, level, w, h))
        return 0;
    if (level <= 0) {
        /* Battery saver draws the DS's own size by the sharper 3D's way: the same picture but for the last step of a colour,
         * for a half to two thirds of the GPU's time */
        if (khr_power_mode() != KHR_POWER_SAVER || (getenv("KHR_3D_LEAN") && !atoi(getenv("KHR_3D_LEAN"))))
            return 0;
        *w = 256 + 2 * cols;
        *h = 192;
        return 1;
    }
    if (sharp_w > 0 && sharp_h > 0) {
        *w = sharp_w;
        *h = sharp_h;
    }
    return 1;
}

static void to_steps(int c, int g)
{
    if (c == cpu && g == gpu)
        return;
    cpu = c;
    gpu = g;
    khr_host_set_clocks(cpu_steps[c], 222, gpu_steps[g], gpu_steps[g] > 111 ? 166 : 111);
}

static void start_steps(void)
{
    to_steps(khr_power_mode() == KHR_POWER_BALANCED ? 0 : CPU_TOP, khr_power_mode() == KHR_POWER_BALANCED ? GPU_MIDDLE : GPU_TOP); /* Auto comes down as the work allows */
}

void khr_power_use_mode(int m)
{
    khr_power_mode();
    mode = m;
}

void khr_power_set_mode(int m)
{
    if (m < 0 || m >= KHR_POWER_COUNT)
        return;
    khr_power_mode();
    mode = m;
    khr_setting_set("power", names[m]);
    fprintf(stderr, "khrevita: power mode %s\n", titles[m]);
}

static volatile unsigned int frames_drawn, frames_us;
static volatile unsigned int frames_moved, vblanks_late;
static unsigned int worked_longest, worked_over; /* (the game's thread) in the window: the longest stretch of work, those past SLOT */

void khr_power_moved(void)
{
    frames_moved++;
}

void khr_power_late(unsigned int vblanks)
{
    vblanks_late += vblanks;
}

void khr_power_frame(unsigned int us)
{
    frames_drawn++;
    if (us > longest)
        longest = us;
    frames_us += us;
}

unsigned int khr_power_pictures(void)
{
    return frames_drawn;
}

static unsigned long long gpu_from; /* (the drawing's thread) */
static volatile unsigned int held_up; /* swaps in a row that waited for the GPU */

void khr_power_gpu_starts(void)
{
    gpu_from = khr_host_counter();
}

int khr_power_probe(void)
{
    const int now = probe;
    probe = 0;
    return now;
}

void khr_power_gpu_done(void)
{
    gpu_done = (unsigned int)((khr_host_counter() - gpu_from) * 1000000ull / khr_host_counter_hz()) + 1;
}

void khr_power_swap(unsigned int us)
{
    held_up = us > 2500 ? held_up + 1 : 0;
}

void khr_power_worked(unsigned int us)
{
    if (us > worked_longest)
        worked_longest = us;
    if (us > SLOT)
        worked_over++;
}

/* KHR_VITA_CLOCKS=<cpu>,<bus>,<gpu>,<xbar>[,<3D sharpness 0-2>][/<the next>...] (measuring): those, whatever the mode; several are each
 * kept for STEP VBlanks of the host clock, the last one to the end. After each a line sums it up: what the system
 * granted, the pictures and game frames a second, the cores, the longest frame, the GPU (tools/power_map.py). */
#define STEP 480
#define SETTLE 90 /* of each step, not counted */
static const char *fixed_next;

static void fixed_step(void)
{
    int c[4] = {444, 222, 222, 166}, level = -1;
    if (!fixed_next || sscanf(fixed_next, "%d,%d,%d,%d,%d", &c[0], &c[1], &c[2], &c[3], &level) < 1)
        return;
    if (level >= 0 && level < KHR_SHARP_AUTO)
        khr_sharp_use(level);
    khr_host_set_clocks(c[0], c[1], c[2], c[3]);
    fprintf(stderr, "khrevita: power: clocks set to %d %d %d %d\n", c[0], c[1], c[2], c[3]);
    fixed_next = strchr(fixed_next, '/');
    if (fixed_next)
        fixed_next++;
}

static int clocks_fixed(void)
{
    if (fixed < 0) {
        fixed_next = getenv("KHR_VITA_CLOCKS");
        fixed = fixed_next && *fixed_next;
        if (fixed)
            fixed_step();
    }
    return fixed;
}

/* a VBlank with the clocks fixed */
static void fixed_vblank(unsigned int lists, unsigned int missed)
{
    static unsigned int vblanks, lists0, missed0, drawn0, moved0, late0, gpu_n, gpu_max;
    static unsigned long long idle0[3], at0, gpu_sum;
    unsigned long long idle_now[3], now;
    if (khr_fast_clock())
        return;
    vblanks++;
    if (vblanks == SETTLE) {
        khr_host_core_idle(idle0);
        at0 = khr_host_counter();
        lists0 = lists;
        missed0 = missed;
        drawn0 = frames_drawn;
        moved0 = frames_moved;
        late0 = vblanks_late;
        worked_longest = worked_over = 0;
        gpu_n = gpu_max = 0;
        gpu_sum = 0;
        longest = 0;
        gpu_done = 0;
    }
    if (vblanks > SETTLE && gpu_done) {
        gpu_n++;
        gpu_sum += gpu_done;
        gpu_max = gpu_done > gpu_max ? gpu_done : gpu_max;
        gpu_done = 0;
    }
    if (vblanks % 32 == 0)
        probe = 1;
    if (vblanks < STEP)
        return;
    vblanks = 0;
    now = khr_host_counter();
    if (khr_host_core_idle(idle_now)) {
        const double us = (double)(now - at0) * 1e6 / (double)khr_host_counter_hz();
        int granted[4] = {0, 0, 0, 0};
        khr_host_get_clocks(granted);
        fprintf(stderr, "khrevita: map CPU %d bus %d GPU %d xbar %d 3D %s: %.1f pictures/s (%.1f moved), %.1f game frames/s, missed %u, late VBlanks %u, slow game frames %u, longest %.1f ms; cores %d%% %d%% %d%%; "
                        "longest frame %.1f ms; GPU %.1f ms a picture, at most %.1f\n",
                granted[0], granted[1], granted[2], granted[3], khr_sharp_title(khr_sharp()), (frames_drawn - drawn0) * 1e6 / us,
                (frames_moved - moved0) * 1e6 / us, (lists - lists0) * 1e6 / us, missed - missed0, vblanks_late - late0, worked_over,
                worked_longest / 1000.0, (int)(100.5 - 100.0 * (double)(idle_now[0] - idle0[0]) / us),
                (int)(100.5 - 100.0 * (double)(idle_now[1] - idle0[1]) / us),
                (int)(100.5 - 100.0 * (double)(idle_now[2] - idle0[2]) / us), longest / 1000.0,
                gpu_n ? (double)gpu_sum / gpu_n / 1000.0 : 0.0, gpu_max / 1000.0);
    }
    fixed_step();
}

void khr_power_awake(void)
{
    const int c = cpu, g = gpu;
    if (fixed > 0)
        return;
    if (use_cpu) {
        khr_power_use_clocks(use_cpu, use_gpu);
    } else if (c >= 0 && g >= 0) {
        cpu = gpu = -1;
        to_steps(c, g);
    }
}

void khr_power_idle(int on)
{
    if (clocks_fixed())
        return;
    idle = on;
    if (on)
        to_steps(0, 0);
    else if (use_cpu)
        khr_power_use_clocks(use_cpu, use_gpu);
    else
        start_steps();
}

/* KHR_TRACE_POWER's lines, kept until the program ends: a write to the card holds the game's thread up for some 20 ms, which
 * Auto would take for a slow game frame (it did: 444 MHz in a field that needs 333). */
static char traced[24576];
static size_t traced_size;

static void trace_write(void)
{
    fwrite(traced, 1, traced_size, stderr);
}

#define TRACE(...)                                                                                      \
    do {                                                                                                \
        const int n_ = snprintf(traced + traced_size, sizeof traced - traced_size, __VA_ARGS__);        \
        if (n_ > 0 && traced_size + (size_t)n_ < sizeof traced)                                         \
            traced_size += (size_t)n_;                                                                  \
    } while (0)

/* What Auto went by since the last report, the highest of each (the profile's report prints it). */
static double auto_load, auto_lower, auto_work;
static unsigned int auto_frame;

int khr_power_report(char *text, unsigned int size)
{
    const int n = snprintf(text, size, "Auto: load %.2f, at the step below %.2f, the game's work %.2f, a frame %u us", auto_load, auto_lower,
                           auto_work, auto_frame);
    auto_load = auto_lower = auto_work = 0;
    auto_frame = 0;
    return n;
}

typedef struct Governed {
    int calm;
    unsigned int hold, until; /* the step below: how long it is left alone since it last failed, till which look */
} Governed;

static void failed(Governed *g, unsigned int look)
{
    g->calm = 0;
    g->hold = g->hold ? (g->hold * 2 < HOLD_MOST ? g->hold * 2 : HOLD_MOST) : HOLD_FIRST;
    g->until = look + g->hold;
}

/* Performance has the GPU at its top already; where its Sharpest 3D is still too much (the Avatar Sector's floor of 99
 * Shadows: up to 46 pictures of 300 missed) and the sharpness is Auto, Sharp takes over for a while. A second with four
 * pictures missed while swaps wait for the GPU is one too many (a room that loads misses pictures too, but not for the GPU).
 * Sharpest is tried again after 10 s, then 20, up to 2 minutes; 30 s without such a second and the next wait is short again. */
#define EASE_LOOK 60
#define EASE_MISSED 4
#define EASE_FIRST 10
#define EASE_MOST 120
static void ease_sharpness(unsigned int missed)
{
    static unsigned int vblanks, before, waits, seconds, hold;
    if (sharp_forced >= 0 || khr_sharp_setting() != KHR_SHARP_AUTO || sharp_auto[khr_power_mode()] != KHR_SHARP_SCREEN) {
        sharp_eased = 0;
        vblanks = seconds = hold = waits = 0;
        before = missed;
        return;
    }
    waits += held_up >= 2;
    if (++vblanks < EASE_LOOK)
        return;
    seconds++;
    if (sharp_eased) {
        if (seconds >= hold)
            sharp_eased = 0, seconds = 0;
    } else if (missed - before >= EASE_MISSED && waits >= EASE_MISSED) {
        hold = !hold || seconds > 30 ? EASE_FIRST : hold * 2 < EASE_MOST ? hold * 2 : EASE_MOST;
        sharp_eased = 1;
        seconds = 0;
    }
    vblanks = waits = 0;
    before = missed;
}

void khr_power_vblank(unsigned int lists, unsigned int missed)
{
    static unsigned int count, missed_before, look, bad;
    static unsigned long long idle_before[3], at_before;
    static Governed on_cpu, on_gpu;
    static unsigned int gpu_before, gpu_failed[GPU_TOP + 1]; /* the GPU's time before the last step down; before the ones that failed */
    static unsigned int slow; /* looks in a row with a slow game frame */
    static int last_mode = -1, trace = -1;
    unsigned long long idle_now[3], now;
    double share = 0, all = 0, us, load, lower, work, budget;
    static unsigned int drawn_before, us_before;
    unsigned int frame, done, drawn;
    const int cpu_was = cpu, gpu_was = gpu;
    int c;
    if (clocks_fixed()) {
        fixed_vblank(lists, missed);
        return;
    }
    if (idle || khr_fast_clock()) /* (the fast clock of a scripted run's start: as fast as it can) */
        return;
    khr_battery_vblank(frames_drawn);
    if (use_cpu)
        return;
    if (khr_power_mode() != last_mode) {
        last_mode = khr_power_mode();
        memset(&on_cpu, 0, sizeof on_cpu);
        memset(&on_gpu, 0, sizeof on_gpu);
        count = bad = 0;
        at_before = 0;
        gpu_done = 0;
        memset(gpu_failed, 0, sizeof gpu_failed);
        start_steps();
    }
    ease_sharpness(missed);
    if (last_mode == KHR_POWER_PERFORMANCE || last_mode == KHR_POWER_BALANCED)
        return;
    if (trace < 0) {
        trace = getenv("KHR_TRACE_POWER") && atoi(getenv("KHR_TRACE_POWER"));
        if (trace)
            atexit(trace_write);
    }
    /* Battery saver draws every second VBlank and has the next one to finish in */
    budget = khr_power_native_rate() ? 30000.0 : 15500.0;
    if (missed != missed_before) {
        bad += khr_power_native_rate() ? 0 : missed - missed_before;
        missed_before = missed;
    }
    if (held_up >= 2 || bad >= 2) {
        /* at once (one missed picture is a hiccup: a load, the card) */
        if (trace && (gpu < GPU_TOP || cpu < CPU_TOP))
            TRACE("khrevita: power: up from CPU %d GPU %d: %s\n", cpu_steps[cpu], gpu_steps[gpu],
                    bad >= 2 ? "pictures missed" : "the GPU is behind");
        if (gpu < GPU_TOP) {
            failed(&on_gpu, look);
            gpu_failed[gpu] = gpu_before;
        }
        if (bad >= 2 && held_up < 2 && cpu < CPU_TOP) {
            failed(&on_cpu, look);
            to_steps(CPU_TOP, GPU_TOP);
        } else {
            to_steps(cpu, bad >= 2 ? GPU_TOP : gpu < GPU_TOP ? gpu + 1 : gpu);
        }
        held_up = bad = 0;
        gpu_done = 0;
    }
    if (++count < WINDOW)
        return;
    count = bad = 0;
    if (!khr_host_core_idle(idle_now))
        return;
    now = khr_host_counter();
    us = at_before ? (double)(now - at_before) * 1e6 / (double)khr_host_counter_hz() : 0;
    for (c = 0; c < 3 && us > 0; c++) {
        const double s = 1.0 - (double)(idle_now[c] - idle_before[c]) / us;
        share = s > share ? s : share;
        all += s / 3;
    }
    memcpy(idle_before, idle_now, sizeof idle_before);
    at_before = now;
    /* the average, not the longest: one frame in a window that waits for a helper or the card is no miss */
    drawn = frames_drawn - drawn_before;
    frame = drawn ? (frames_us - us_before) / drawn : 0;
    drawn_before += drawn;
    us_before = frames_us;
    done = gpu_done;
    look++;
    if (us <= 0)
        return;
    /* `lower`: the same at the CPU step below. A core's load grows less than the clock falls (the memory keeps its speed; 63 % at
     * 444 was 75 at 333), and the geometry engine's thread moves to the core with room: so the three together count too */
    load = share / FULL;
    lower = share * 1.25 / FULL;
    if (cpu > 0 && all * cpu_steps[cpu] / cpu_steps[cpu - 1] / 0.85 > lower)
        lower = all * cpu_steps[cpu] / cpu_steps[cpu - 1] / 0.85;
    /* the game's own frames: one past its two VBlanks is a hiccup (a room loaded, the card), two in a look, or one in
     * three looks of four, a CPU too slow; one near them leaves no room for a slower clock */
    slow = (slow << 1 | (worked_over > 0)) & 15;
    work = worked_longest * 0.95 / SLOT;
    if (worked_over > 1 || slow == 15 || slow == 14 || slow == 13 || slow == 11 || slow == 7)
        work = 1.05;
    else if (work > 1.0)
        work = 1.0;
    /* that time is the clock's, not the core's: with the cores this idle the game waited (a movie, whose film comes from the
     * card: 33 % at 444, 42 at 333, stretches past SLOT all the while), and a faster CPU would only cost battery. The
     * fights that need 444 have a core at 79 % and more at 333 */
    if (share < BUSY * cpu_steps[0] / cpu_steps[cpu])
        work = 0;
    if (work > load)
        load = work;
    if (cpu > 0 && work * cpu_steps[cpu] / cpu_steps[cpu - 1] > lower)
        lower = work * cpu_steps[cpu] / cpu_steps[cpu - 1];
    worked_longest = worked_over = 0;
    if (frame / (budget * 0.8) > load)
        load = frame / (budget * 0.8);
    if (cpu > 0 && frame / (budget * 0.8) * cpu_steps[cpu] / cpu_steps[cpu - 1] > lower)
        lower = frame / (budget * 0.8) * cpu_steps[cpu] / cpu_steps[cpu - 1];
    auto_load = load > auto_load ? load : auto_load;
    auto_lower = lower > auto_lower ? lower : auto_lower;
    auto_work = work > auto_work ? work : auto_work;
    auto_frame = frame > auto_frame ? frame : auto_frame;
    /* the CPU */
    if (load > 1.0 && cpu < CPU_TOP) {
        failed(&on_cpu, look);
        to_steps(cpu + 1, gpu);
    } else if (cpu == 0 || lower > 0.97) {
        on_cpu.calm = 0;
    } else if (++on_cpu.calm >= CALM && (int)(look - on_cpu.until) >= 0) {
        on_cpu.calm = 0;
        to_steps(cpu - 1, gpu);
    }
    /* the GPU: its time is asked for when a step down is due, and decides at the next look */
    gpu_done = 0;
    if (gpu == 0) {
        on_gpu.calm = 0;
    } else if (done) {
        /* part of the time goes with the memory's speed, not the GPU's clock (half the clock took a field's pictures from
         * 10.4 ms to 11.4), so the clocks' ratio would refuse steps that hold: a step is tried when there is room, and
         * one that failed again only after its time, or when the pictures are clearly cheaper than they were then */
        on_gpu.calm = 0;
        if (done < budget * 0.74 && ((int)(look - on_gpu.until) >= 0 || done < gpu_failed[gpu - 1] * 0.85)) {
            gpu_before = done;
            to_steps(cpu, gpu - 1);
        } else {
            on_gpu.calm = -3 * CALM; /* no room: asked again in eight seconds, not two */
        }
    } else if (++on_gpu.calm >= CALM) {
        probe = 1;
    }
    if (trace && (cpu != cpu_was || gpu != gpu_was || look % 20 == 0))
        TRACE("khrevita: power: CPU %d GPU %d -> %d %d; busiest core %d%%, a frame %u us, the game's longest %.0f %% of its time, GPU %u us a picture\n",
                cpu_steps[cpu_was], gpu_steps[gpu_was], cpu_steps[cpu], gpu_steps[gpu], (int)(share * 100 + 0.5), frame, work / 0.95 * 100, done);
}
