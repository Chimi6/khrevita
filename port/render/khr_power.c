/* Power modes (khr_power.h, docs/port/vita.md "Power modes"). Our own code.
 *
 * On the owner's Vita the system grants an application a CPU of 333 or 444 MHz (less is asked for in vain), a bus of
 * 222 and a GPU of 41 to 222: so there are two CPU steps and a few GPU ones, chosen apart. Performance is the top of
 * both, Balanced the lower CPU step with the full GPU. Auto and Battery saver follow the work. Every WINDOW VBlanks they
 * look at the busiest core's share, the longest frame (the CPU's work from its VBlank to the picture sent) and how long
 * after its VBlank the GPU was done with a picture (watched for once a window: khr_power_probe). A step down is taken
 * only when the figures, longer by the clocks' ratio, would still fit with room, for a while; near the limit it is a
 * step up at once, and missed pictures put both back to the top. A step that had to be taken back is not tried again for
 * a time that doubles each time, so that a scene on the edge does not swing. */
#include "khr_power.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "khr_runtime.h"

static const int cpu_steps[] = {333, 444};
static const int gpu_steps[] = {83, 111, 166, 222};
enum { CPU_TOP = 1, GPU_TOP = 3 };

static const char *const names[KHR_POWER_COUNT] = {"auto", "performance", "balanced", "saver"};
static const char *const titles[KHR_POWER_COUNT] = {"Auto", "Performance", "Balanced", "Battery saver"};

#define WINDOW 15        /* VBlanks a look (a quarter of a second) */
#define CALM 8           /* looks with room before a step down (2 s) */
#define FULL 0.92        /* a core's share that asks for more */
#define HOLD_FIRST 24    /* looks before a step that failed is tried again (6 s), doubled up to HOLD_MOST (4 min) */
#define HOLD_MOST 960

static int mode = -1, idle, fixed = -1;
static int cpu = -1, gpu = -1; /* the steps in force */
static volatile unsigned int longest, gpu_done; /* the window's longest frame; the GPU's time when it was watched */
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

int khr_power_native_rate(void)
{
    return khr_power_mode() == KHR_POWER_SAVER;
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
    to_steps(khr_power_mode() == KHR_POWER_BALANCED ? 0 : CPU_TOP, GPU_TOP); /* Auto comes down as the work allows */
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

static volatile unsigned int frames_drawn;

void khr_power_frame(unsigned int us)
{
    frames_drawn++;
    if (us > longest)
        longest = us;
}

/* Whether the drawing should watch the GPU this once and say (khr_power_gpu) how long it took. */
int khr_power_probe(void)
{
    const int now = probe;
    probe = 0;
    return now;
}

void khr_power_gpu(unsigned int us)
{
    gpu_done = us;
}

/* KHR_VITA_CLOCKS=<cpu>,<bus>,<gpu>,<xbar>[/<the next>...] (measuring): those, whatever the mode; several are each
 * kept for STEP VBlanks of the host clock, the last one to the end. After each a line sums it up: what the system
 * granted, the pictures and game frames a second, the cores, the longest frame, the GPU (tools/power_map.py). */
#define STEP 480
#define SETTLE 90 /* of each step, not counted */
static const char *fixed_next;

static void fixed_step(void)
{
    int c[4] = {444, 222, 222, 166};
    if (!fixed_next || sscanf(fixed_next, "%d,%d,%d,%d", &c[0], &c[1], &c[2], &c[3]) < 1)
        return;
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
    static unsigned int vblanks, lists0, missed0, drawn0, gpu_n, gpu_max;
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
    if (vblanks % 16 == 0)
        probe = 1;
    if (vblanks < STEP)
        return;
    vblanks = 0;
    now = khr_host_counter();
    if (khr_host_core_idle(idle_now)) {
        const double us = (double)(now - at0) * 1e6 / (double)khr_host_counter_hz();
        int granted[4] = {0, 0, 0, 0};
        khr_host_get_clocks(granted);
        fprintf(stderr, "khrevita: map CPU %d bus %d GPU %d xbar %d: %.1f pictures/s, %.1f game frames/s, missed %u; cores %d%% %d%% %d%%; "
                        "longest frame %.1f ms; GPU done %.1f ms, at most %.1f\n",
                granted[0], granted[1], granted[2], granted[3], (frames_drawn - drawn0) * 1e6 / us, (lists - lists0) * 1e6 / us,
                missed - missed0, (int)(100.5 - 100.0 * (double)(idle_now[0] - idle0[0]) / us),
                (int)(100.5 - 100.0 * (double)(idle_now[1] - idle0[1]) / us),
                (int)(100.5 - 100.0 * (double)(idle_now[2] - idle0[2]) / us), longest / 1000.0,
                gpu_n ? (double)gpu_sum / gpu_n / 1000.0 : 0.0, gpu_max / 1000.0);
    }
    fixed_step();
}

void khr_power_idle(int on)
{
    if (clocks_fixed())
        return;
    idle = on;
    if (on)
        to_steps(0, 0);
    else
        start_steps();
}

typedef struct Governed {
    int calm;
    unsigned int hold, until; /* the step below: how long it is left alone since it last failed, till which look */
} Governed;

/* The next step of one of the clocks: `load` is the share of the time there is that the work takes (1: all of it),
 * `down` the ratio of the step's clock to the one below, `up` pictures were missed. */
static int govern(Governed *g, int step, int top, double load, double down, unsigned int look, int up)
{
    if (up || load > 1.0) {
        g->calm = 0;
        if (step < top) {
            g->hold = g->hold ? (g->hold * 2 < HOLD_MOST ? g->hold * 2 : HOLD_MOST) : HOLD_FIRST;
            g->until = look + g->hold;
            return up ? top : step + 1;
        }
        return step;
    }
    if (step == 0 || load * down > 0.93) {
        g->calm = 0;
        return step;
    }
    if (++g->calm < CALM || (int)(look - g->until) < 0)
        return step;
    g->calm = 0;
    return step - 1;
}

void khr_power_vblank(unsigned int lists, unsigned int missed)
{
    static unsigned int count, lists_before, missed_before, look, bad;
    static unsigned long long idle_before[3], at_before;
    static Governed on_cpu, on_gpu;
    static int last_mode = -1, trace = -1;
    unsigned long long idle_now[3], now;
    double share = 0, us, load, budget;
    unsigned int frame, done;
    int c, up;
    if (clocks_fixed()) {
        fixed_vblank(lists, missed);
        return;
    }
    if (idle)
        return;
    if (khr_power_mode() != last_mode) {
        last_mode = khr_power_mode();
        memset(&on_cpu, 0, sizeof on_cpu);
        memset(&on_gpu, 0, sizeof on_gpu);
        count = bad = 0;
        at_before = 0;
        start_steps();
    }
    if (last_mode == KHR_POWER_PERFORMANCE || last_mode == KHR_POWER_BALANCED)
        return;
    /* missed pictures right away: two within a window (one is a hiccup: a load, the card). Not in Battery saver, which
     * draws every second VBlank and has the next one to finish in */
    if (missed != missed_before) {
        bad += khr_power_native_rate() ? 0 : missed - missed_before;
        missed_before = missed;
    }
    up = bad >= 2;
    if (++count < WINDOW && !up)
        return;
    if (!khr_host_core_idle(idle_now))
        return;
    now = khr_host_counter();
    us = at_before && count >= WINDOW / 2 ? (double)(now - at_before) * 1e6 / (double)khr_host_counter_hz() : 0;
    for (c = 0; c < 3 && us > 0; c++) {
        const double s = 1.0 - (double)(idle_now[c] - idle_before[c]) / us;
        share = s > share ? s : share;
    }
    memcpy(idle_before, idle_now, sizeof idle_before);
    at_before = now;
    count = bad = 0;
    frame = longest;
    done = gpu_done;
    longest = 0;
    probe = 1;
    look++;
    if (us <= 0 && !up)
        return;
    budget = khr_power_native_rate() ? 30000.0 : 15500.0; /* a picture is due each VBlank, or each second one */
    load = share / FULL;
    if (frame / budget > load)
        load = frame / budget;
    if (trace < 0)
        trace = getenv("KHR_TRACE_POWER") && atoi(getenv("KHR_TRACE_POWER"));
    if (trace)
        fprintf(stderr, "khrevita: power: CPU %d GPU %d; busiest core %d%%, longest frame %u us, GPU done at %u us, %s, 3D %u\n",
                cpu_steps[cpu], gpu_steps[gpu], (int)(share * 100 + 0.5), frame, done, up ? "missed" : "all shown",
                lists - lists_before);
    lists_before = lists;
    c = govern(&on_cpu, cpu, CPU_TOP, load, (double)cpu_steps[cpu] / cpu_steps[cpu ? cpu - 1 : 0], look, up);
    to_steps(c, govern(&on_gpu, gpu, GPU_TOP, done / budget, (double)gpu_steps[gpu] / gpu_steps[gpu ? gpu - 1 : 0], look, up));
}
