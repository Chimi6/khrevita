/* Frame cost counters (khr_prof.h). Our own code. */
#include "khr_prof.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "khr_runtime.h"

static const char *const names[KHR_PROF_N] = {"wait", "3d", "2d", "present", "interp", "sync", "idle", "inputs", "handoff", "ahead", "geometry", "geometry wait", "(2d upload", "2d sprites", "2d layers", "2d a", "2d b", "compare", "3d textures", "3d vertices", "3d submit", "swap", "interp finish)"};
static const char *const count_names[KHR_COUNT_N] = {"upload_kib", "verts", "banded", "texhash_kib", "compared_kib", "unmarked", "passes", "composed", "polls", "skipped", "between", "lists", "moved", "kept", "polys", "batches", "layer_kpx", "compose_kpx", "flat_kpx", "ground_kpx", "laid_kpx", "blended_kpx", "grounds"};
static unsigned long long counts[KHR_COUNT_N];
static int enabled = -1;
static unsigned long long started[KHR_PROF_N], spent[KHR_PROF_N];
static unsigned long long window_start;
static unsigned long displayed, ticks;
static void (*extra)(void);
static void (*writer)(const char *text);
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

static void (*sound_line)(char *line, unsigned int size);

void khr_prof_sound_line(void (*fn)(char *line, unsigned int size))
{
    sound_line = fn;
}

void khr_prof_report_hook(void (*fn)(void))
{
    extra = fn;
}

void khr_prof_report_writer(void (*fn)(const char *text))
{
    writer = fn;
}

void khr_prof_note(const char *text)
{
    if (!khr_prof_on())
        return;
    if (writer)
        writer(text);
    else
        fputs(text, stderr);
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

unsigned long long khr_prof_counted(int what)
{
    return counts[what];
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
    /* per displayed frame, in ms; "logic" is what is left: the game's code and the runtime. Written into one
     * buffer and handed to the host's writer when there is one (the Vita: written by a thread of its own, so
     * that the card's writes and the memory report never hold up the drawing), else to stderr at once. */
    {
        char text[2560];
        size_t at = 0;
#define PUT(...) (at += (size_t)snprintf(text + at, at < sizeof text ? sizeof text - at : 0, __VA_ARGS__))
        ms = 1000.0 / hz / (double)displayed;
        PUT("khrevita: prof %lu frames %lu vblanks in %.2f s (%.1f fps): ms/frame wall %.2f", displayed, ticks,
            (double)wall / hz, (double)displayed * hz / (double)wall, (double)wall * ms);
        for (i = 0; i < KHR_PROF_N; i++) {
            PUT(" %s %.2f", names[i], (double)spent[i] * ms);
            if (i < KHR_PROF_NESTED && !(threaded && (i == KHR_PROF_WAIT || i == KHR_PROF_SYNC || i == KHR_PROF_HANDOFF || i == KHR_PROF_AHEAD || i == KHR_PROF_GEOMETRY || i == KHR_PROF_GEOMETRY_WAIT)))
                other += spent[i];
        }
        PUT(" logic %.2f", ((double)wall - (double)other) * ms);
        if (threaded && ticks) /* the game thread per VBlank: neither waiting for VBlank nor for the render thread */
            PUT(" game/vblank %.2f",
                ((double)wall - (double)spent[KHR_PROF_WAIT] - (double)spent[KHR_PROF_HANDOFF] -
                 (double)spent[KHR_PROF_GEOMETRY_WAIT]) * 1000.0 / hz / (double)ticks);
        PUT(" |");
        for (i = 0; i < KHR_COUNT_N; i++) {
            PUT(" %s %lu", count_names[i], (unsigned long)(i == KHR_COUNT_UNMARKED || i == KHR_COUNT_GROUNDS || (i >= KHR_COUNT_SKIPPED && i <= KHR_COUNT_KEPT) ? counts[i] : i >= KHR_COUNT_PASSES && i < KHR_COUNT_POLLS ? counts[i] * 100 / displayed : counts[i] / displayed / (strstr(count_names[i], "kib") ? 1024 : strstr(count_names[i], "kpx") ? 1000 : 1)));
            counts[i] = 0;
        }
        PUT("\n");
        if (sound_line) { /* the sound's line for the same window (runtime/khr_sound.c) */
            char line[512];
            sound_line(line, sizeof line);
            PUT("khrevita: %s\n", line);
        }
#undef PUT
        if (writer) {
            writer(text);
        } else {
            fputs(text, stderr);
            if (extra)
                extra();
        }
    }
    window_start = now;
    for (i = 0; i < KHR_PROF_N; i++)
        spent[i] = 0;
    displayed = ticks = 0;
}
