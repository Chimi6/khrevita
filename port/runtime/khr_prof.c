/* Frame cost counters (khr_prof.h). Our own code. */
#include "khr_prof.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "khr_runtime.h"

static const char *const names[KHR_PROF_N] = {"wait", "3d", "2d", "present", "interp", "sync", "idle", "inputs", "handoff", "(2d upload", "2d sprites", "compare", "3d textures", "3d vertices", "3d submit", "swap", "interp finish)"};
static const char *const count_names[KHR_COUNT_N] = {"upload_kib", "verts", "banded", "texhash_kib", "compared_kib", "unmarked", "passes", "composed", "polls", "skipped", "between", "lists", "polys", "batches"};
static unsigned long long counts[KHR_COUNT_N];
static int enabled = -1;
static unsigned long long started[KHR_PROF_N], spent[KHR_PROF_N];
static unsigned long long window_start;
static unsigned long displayed, ticks;
static void (*extra)(void);
static int threaded;

void khr_prof_threaded(int on)
{
    threaded = on;
}

int khr_prof_on(void)
{
    if (enabled < 0) {
        const char *env = getenv("KHR_PROF");
        enabled = env && *env && atoi(env) != 0;
    }
    return enabled;
}

void khr_prof_report_hook(void (*fn)(void))
{
    extra = fn;
}

void khr_prof_begin(int what)
{
    if (khr_prof_on())
        started[what] = khr_host_counter();
}

void khr_prof_end(int what)
{
    if (khr_prof_on())
        spent[what] += khr_host_counter() - started[what];
}

void khr_prof_count(int what, unsigned long n)
{
    counts[what] += n;
}

void khr_prof_ticks(unsigned long count)
{
    ticks += count;
}

void khr_prof_frame(void)
{
    unsigned long long now, wall, other = 0;
    double hz, ms;
    int i;
    if (!khr_prof_on())
        return;
    now = khr_host_counter();
    if (!window_start) {
        window_start = now;
        for (i = 0; i < KHR_PROF_N; i++)
            spent[i] = 0;
        for (i = 0; i < KHR_COUNT_N; i++)
            counts[i] = 0;
        displayed = ticks = 0;
        return;
    }
    displayed++;
    wall = now - window_start;
    hz = (double)khr_host_counter_hz();
    if ((double)wall < 5.0 * hz)
        return;
    /* per displayed frame, in ms; "logic" is what is left: the game's code and the runtime */
    ms = 1000.0 / hz / (double)displayed;
    fprintf(stderr, "khrevita: prof %lu frames %lu vblanks in %.2f s (%.1f fps): ms/frame wall %.2f", displayed,
            ticks, (double)wall / hz, (double)displayed * hz / (double)wall, (double)wall * ms);
    for (i = 0; i < KHR_PROF_N; i++) {
        fprintf(stderr, " %s %.2f", names[i], (double)spent[i] * ms);
        if (i < KHR_PROF_NESTED && !(threaded && (i == KHR_PROF_WAIT || i == KHR_PROF_SYNC || i == KHR_PROF_HANDOFF)))
            other += spent[i];
    }
    fprintf(stderr, " logic %.2f", ((double)wall - (double)other) * ms);
    if (threaded && ticks) /* the game thread per VBlank: neither waiting for VBlank nor for the render thread */
        fprintf(stderr, " game/vblank %.2f",
                ((double)wall - (double)spent[KHR_PROF_WAIT] - (double)spent[KHR_PROF_HANDOFF]) * 1000.0 / hz / (double)ticks);
    fputs(" |", stderr);
    for (i = 0; i < KHR_COUNT_N; i++) {
        fprintf(stderr, " %s %lu", count_names[i], (unsigned long)(i == KHR_COUNT_UNMARKED || (i >= KHR_COUNT_SKIPPED && i <= KHR_COUNT_LISTS) ? counts[i] : i >= KHR_COUNT_PASSES && i < KHR_COUNT_POLLS ? counts[i] * 100 / displayed : counts[i] / displayed / (strstr(count_names[i], "kib") ? 1024 : 1)));
        counts[i] = 0;
    }
    fputc('\n', stderr);
    if (extra)
        extra();
    window_start = now;
    for (i = 0; i < KHR_PROF_N; i++)
        spent[i] = 0;
    displayed = ticks = 0;
}
