/* The geometry engine on a thread of its own (g3d_queue.h). Our own code.
 *
 * One writer (the game's thread) and one reader (the engine's) over a ring of words. An operation is a header (its kind
 * and its number of words) and its words, in one piece. The writer publishes what it wrote in batches, and wakes a
 * sleeping reader only for a fair amount of work or for something that is waited for: every wake is a system call. */
#include "g3d_queue.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../runtime/khr_prof.h"
#include "../runtime/khr_runtime.h"
#include "g3d.h"

#define RING 0x20000u /* words (512 KiB): several lists of the largest scenes; a power of two */
#define RUN 1024u     /* the most words of one operation */
#define BATCH 256u    /* unpublished words that are published */
#define WAKE 1536u    /* words waiting that wake the reader */

enum { OP_PAD, OP_WORDS, OP_PORT, OP_STATUS };
#define HEAD(kind, n) ((uint32_t)(kind) << 24 | (n))

static uint32_t *ring;
/* positions count up for ever; the word of position p is ring[p % RING] */
static uint32_t head __attribute__((aligned(64)));  /* published by the writer */
static uint32_t need;                               /* the reader is not to sleep before it got here */
static uint32_t tail __attribute__((aligned(64)));  /* run by the reader */
static uint32_t swaps_done;                         /* SwapBuffers it has run */
static int asleep, waited_for;                      /* the reader sleeps; the writer waits for the reader */
static uint32_t at __attribute__((aligned(64)));    /* the writer's own: written so far */
static uint32_t run_at;                             /* the header of the words being gathered (0 with run_open 0) */
static int run_open;
static void *sem_work, *sem_done;
static int on, check;
unsigned long khr_g3dq_checked, khr_g3dq_differed;

#define LOAD(v) __atomic_load_n(&(v), __ATOMIC_ACQUIRE)
#define STORE(v, x) __atomic_store_n(&(v), (x), __ATOMIC_RELEASE)
#define FENCE() __atomic_thread_fence(__ATOMIC_SEQ_CST)

/* --- The engine's thread --- */

static void reader(void)
{
    uint32_t t = 0;
    khr_prof_begin(KHR_PROF_GEOMETRY);
    for (;;) {
        const uint32_t h = LOAD(head);
        while (t != h) {
            const uint32_t *op = &ring[t % RING];
            const uint32_t n = op[0] & 0xffffff;
            uint32_t swaps;
            switch (op[0] >> 24) {
            case OP_WORDS: khr_g3d_words(op + 1, n); break;
            case OP_PORT: khr_g3d_port(op[1], op[2]); break;
            case OP_STATUS: khr_g3d_status_written(op[1]); break;
            default: break;
            }
            t += 1 + n;
            swaps = khr_g3d_swap_count();
            STORE(swaps_done, swaps);
            STORE(tail, t);
            FENCE();
            if (LOAD(waited_for))
                khr_host_sem_post(sem_done);
        }
        STORE(asleep, 1);
        FENCE();
        if ((int32_t)(LOAD(need) - t) > 0 || LOAD(head) - t >= WAKE) {
            STORE(asleep, 0);
            continue;
        }
        khr_prof_end(KHR_PROF_GEOMETRY);
        khr_host_sem_wait(sem_work, 0);
        khr_prof_begin(KHR_PROF_GEOMETRY);
        STORE(asleep, 0);
    }
}

/* --- The game's thread --- */

static void publish(int urgent)
{
    run_open = 0;
    if (urgent)
        STORE(need, at);
    STORE(head, at);
    FENCE();
    if (LOAD(asleep) && (urgent || at - LOAD(tail) >= WAKE)) {
        STORE(asleep, 0);
        khr_host_sem_post(sem_work);
    }
}

/* Sleeps until `reached` says so. */
static void wait_for(int (*reached)(uint32_t), uint32_t what)
{
    if (reached(what))
        return;
    khr_prof_begin(KHR_PROF_GEOMETRY_WAIT);
    STORE(waited_for, 1);
    FENCE();
    while (!reached(what))
        khr_host_sem_wait(sem_done, 1000);
    STORE(waited_for, 0);
    khr_prof_end(KHR_PROF_GEOMETRY_WAIT);
}

static int tail_reached(uint32_t p)
{
    return (int32_t)(LOAD(tail) - p) >= 0;
}

static int swaps_reached(uint32_t n)
{
    return (int32_t)(LOAD(swaps_done) - n) >= 0;
}

/* Room for `n` words in one piece; the place of the first. */
static uint32_t *room(uint32_t n)
{
    const uint32_t left = RING - at % RING;
    if (left < n) { /* the ring's end: an operation is not broken over it */
        if (at + left - LOAD(tail) > RING) {
            publish(1);
            wait_for(tail_reached, at + left - RING);
        }
        ring[at % RING] = HEAD(OP_PAD, left - 1);
        at += left;
        run_open = 0;
    }
    if (at + n - LOAD(tail) > RING) {
        publish(1);
        wait_for(tail_reached, at + n - RING);
    }
    return &ring[at % RING];
}

void khr_g3dq_words(const uint32_t *words, uint32_t count)
{
    uint32_t swaps;
    if (!on) {
        khr_g3d_words(words, count);
        return;
    }
    swaps = khr_g3d_shadow_swaps();
    khr_g3d_shadow_words(words, count);
    if (count == 1 && run_open && at % RING != 0 && at + 1 - LOAD(tail) <= RING) {
        /* one more word (the game's stores to GXFIFO come singly) */
        ring[at % RING] = words[0];
        at++;
        if ((++ring[run_at % RING] & 0xffffff) == RUN)
            run_open = 0;
    } else {
        while (count > 0) {
            const uint32_t n = count < RUN ? count : RUN;
            uint32_t *op = room(1 + n);
            op[0] = HEAD(OP_WORDS, n);
            memcpy(op + 1, words, 4 * n);
            run_at = at;
            run_open = n < RUN;
            at += 1 + n;
            words += n;
            count -= n;
        }
    }
    if (swaps != khr_g3d_shadow_swaps())
        publish(1); /* a list closed: the engine goes on to its end */
    else if (at - head >= BATCH)
        publish(0);
}

void khr_g3dq_port(uint32_t offset, uint32_t value)
{
    uint32_t swaps, *op;
    if (!on) {
        khr_g3d_port(offset, value);
        return;
    }
    swaps = khr_g3d_shadow_swaps();
    khr_g3d_shadow_port(offset, value);
    op = room(3);
    op[0] = HEAD(OP_PORT, 2);
    op[1] = offset;
    op[2] = value;
    at += 3;
    run_open = 0;
    if (swaps != khr_g3d_shadow_swaps())
        publish(1);
    else if (at - head >= BATCH)
        publish(0);
}

void khr_g3dq_status_written(uint32_t value)
{
    uint32_t *op;
    if (!on) {
        khr_g3d_status_written(value);
        return;
    }
    khr_g3d_shadow_status_written(value);
    op = room(2);
    op[0] = HEAD(OP_STATUS, 1);
    op[1] = value;
    at += 2;
    run_open = 0;
}

void khr_g3dq_finish(void)
{
    if (!on)
        return;
    publish(1);
    wait_for(tail_reached, at);
}

uint32_t khr_g3dq_read(uint32_t offset)
{
    uint32_t value;
    if (!on)
        return khr_g3d_read(offset);
    if (offset == 0x604) {
        khr_g3dq_finish();
        return khr_g3d_read(offset);
    }
    value = khr_g3d_shadow_read(offset);
    if (check) {
        uint32_t engine;
        khr_g3dq_finish();
        engine = khr_g3d_read(offset);
        khr_g3dq_checked++;
        if (engine != value && khr_g3dq_differed++ < 16)
            fprintf(stderr, "khrevita: geometry thread: register 0x%x reads 0x%08x, the engine has 0x%08x\n",
                    (unsigned)offset, (unsigned)value, (unsigned)engine);
    }
    return value;
}

int khr_g3dq_vblank(void)
{
    if (on) {
        if (khr_g3d_recording()) {
            khr_g3dq_finish(); /* the recording has the VBlank among the commands */
        } else if (!swaps_reached(khr_g3d_shadow_swaps())) {
            publish(1);
            wait_for(swaps_reached, khr_g3d_shadow_swaps());
        }
    }
    return khr_g3d_vblank();
}

int khr_g3dq_start(void)
{
    const char *env = getenv("KHR_GEOMETRY_THREAD");
#ifdef __vita__
    const char *otherwise = "1";
#else
    const char *otherwise = "0";
#endif
    if (on)
        return 1;
    if (!env || !*env)
        env = otherwise;
    check = !strcmp(env, "check");
    if ((!check && atoi(env) == 0) || getenv("KHR_TRACE_GX")) /* (the trace asks who sent a command) */
        return 0;
    ring = (uint32_t *)malloc(RING * sizeof *ring);
    sem_work = khr_host_sem(0);
    sem_done = khr_host_sem(0);
    if (!ring || !sem_work || !sem_done)
        return 0;
    swaps_done = khr_g3d_swap_count();
    khr_g3d_shadow_start();
    FENCE();
    if (!khr_host_geometry_thread(reader))
        return 0;
    on = 1;
    fprintf(stderr, "khrevita: the geometry engine on its own thread%s\n", check ? ", every read checked" : "");
    return 1;
}
