/* The film that is playing (ov022's MobiClip player): its state for a hang report, and a slow machine to test it on.
 *
 * Every loop that plays a film calls runMovieSlotState_020a8730 again and again, which is patched to call khr_movie_step.
 * When no film frame has been decoded for 5 s there, the player's fields, the alarm queue and the threads go to
 * the log, once for each stop.
 *
 * KHR_MOVIE_SLOW=<us>: on the host clock each film frame takes this much longer to decode, with delivery points in it, as a
 * slow machine's decoding and file reading have (docs/port/vita.md, "A film that stood still"). */
#include "khr_runtime.h"

#include <stdio.h>
#include <stdlib.h>

#include "khr_hw.h"

/* the player's frame timer (runMovieSlotState_020a8730's MobiClipFrameTimer) */
struct film {
    void *stream;
    unsigned char alarm[0x2c];
    unsigned int start[2];
    unsigned char state, front, primed, main_screen;
    unsigned int pad3c;
    unsigned int decoded, consumed, presented;
};
_Static_assert(__builtin_offsetof(struct film, state) == 0x38 && __builtin_offsetof(struct film, decoded) == 0x40,
               "the player's frame timer");

extern struct { unsigned short used, pad; void *head, *tail; } data_02056ea4; /* the OS alarm queue */
extern unsigned int khr_cpsr;

static void describe(const char *what, void *address)
{
    fprintf(stderr, "khrevita:   %s %p\n", what, address);
}

static void report(const struct film *f)
{
    fprintf(stderr, "khrevita: film stands still: state %u, decoded %u, consumed %u, presented %u, primed %u; alarm %p handler %p, "
            "queue %p-%p; IME %u IE %08x IF %08x cpsr %02x\n", f->state, f->decoded, f->consumed, f->presented, f->primed,
            (const void *)f->alarm, *(void *const *)f->alarm, data_02056ea4.head, data_02056ea4.tail,
            *(volatile unsigned int *)(khr_hw_io + 0x208), *(volatile unsigned int *)(khr_hw_io + 0x210),
            *(volatile unsigned int *)(khr_hw_io + 0x214), khr_cpsr);
    khr_alarm_report();
    khr_threads_report(describe);
}

static unsigned long film_at;
static int film_on;
static volatile unsigned int film_pictures;

unsigned int khr_movie_pictures(void)
{
    return film_pictures;
}

int khr_movie_shown(void)
{
    return film_on && khr_frame_number() - film_at < 12; /* (between two parts of a film no step comes for a moment) */
}

void khr_movie_step(const void *timer)
{
    static const struct film *last;
    static unsigned int decoded;
    static double still, looked;
    static unsigned int counted;
    static int told, slow = -1;
    const struct film *f = timer;
    double now, passed;
    static int noted;
    if (!f)
        return;
    film_at = khr_frame_number();
    film_on = f->state >= 1 && f->state < 5;
    if (f->decoded > counted)
        film_pictures += f->decoded - counted;
    counted = f->decoded;
    if (f->state == 1) {
        noted = 0;
        fprintf(stderr, "khrevita: film starts at frame %lu\n", khr_frame_number());
    } else if (f->state == 5 && !noted) {
        noted = 1;
        fprintf(stderr, "khrevita: film ends at frame %lu: %u pictures decoded, %u used, %u shown\n", khr_frame_number(),
                f->decoded, f->consumed, f->presented);
    }
    if (khr_fast_clock())
        return;
    if (slow < 0)
        slow = getenv("KHR_MOVIE_SLOW") ? atoi(getenv("KHR_MOVIE_SLOW")) : 0;
    now = khr_seconds();
    passed = now - looked < 0.1 ? now - looked : 0.1; /* (a stop of the whole game is not the film's) */
    looked = now;
    if (f != last || f->decoded != decoded) {
        const int decode = f == last && f->decoded != decoded;
        last = f;
        decoded = f->decoded;
        still = 0;
        told = 0;
        if (decode && slow)
            while ((khr_seconds() - now) * 1e6 < slow)
                khr_irq_poll();
    } else if (!told && (still += passed) > 5) {
        told = 1;
        report(f);
    }
}
