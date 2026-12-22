/* The geometry commands behind a dumped frame, for the oracle (docs/port/oracle.md): KHR_DUMP_GX=K.
 *
 * Every command goes into a ring of the last lists sent; with each dumped frame `gx_<N>.bin` is written: the 3D list
 * shown and the K-1 before it (they leave the matrices, lights and materials the shown one starts from). With
 * KHR_DUMP_STATE's registers and memory it is all a DS needs to draw the same frame again.
 * File, 32-bit words: "KGX1", the number of lists; then per list its serial, its word count and its words, each
 * command as a word (one command, not packed) followed by its parameters, as GXFIFO takes them. */
#include "khr_runtime.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "../gfx/g3d.h"

#define RING 32

typedef struct {
    uint32_t serial, count, capacity, *words;
} List;

static List ring[RING];

static void put(List *l, uint32_t w)
{
    if (l->count == l->capacity) {
        l->capacity = l->capacity ? l->capacity * 2 : 4096;
        l->words = realloc(l->words, l->capacity * sizeof *l->words);
        if (l->words == NULL) {
            fprintf(stderr, "khrevita: KHR_DUMP_GX: out of memory\n");
            exit(1);
        }
    }
    l->words[l->count++] = w;
}

static void record(unsigned command, const uint32_t *params, int count, uint32_t swaps)
{
    const uint32_t serial = swaps + 1; /* SwapBuffers itself comes before the count goes up */
    List *l = &ring[serial % RING];
    int i;
    if (l->serial != serial) {
        l->serial = serial;
        l->count = 0;
    }
    put(l, command);
    for (i = 0; i < count; i++)
        put(l, params[i]);
}

/* How many lists KHR_DUMP_GX asks for (0: off). */
static int lists(void)
{
    const char *env = getenv("KHR_DUMP_GX");
    const int n = env ? atoi(env) : 0;
    return n < 0 ? 0 : n > RING - 4 ? RING - 4 : n;
}

/* Before the game's first command. */
__attribute__((constructor)) static void start(void)
{
    if (lists() > 0)
        khr_g3d_trace = record;
}

void khr_gxdump_write(const char *dir, unsigned long frame)
{
    const KhrG3dList *shown = khr_g3d_shown();
    const int want = lists();
    uint32_t head[2] = {0x3158474bu, 0}, s, first;
    char path[320];
    FILE *f;
    if (want == 0 || shown == NULL || shown->serial == 0)
        return;
    snprintf(path, sizeof path, "%s/gx_%05lu.bin", dir, frame);
    if ((f = fopen(path, "wb")) == NULL)
        return;
    first = shown->serial >= (uint32_t)want ? shown->serial - want + 1 : 1;
    for (s = first; s <= shown->serial; s++)
        head[1] += ring[s % RING].serial == s;
    fwrite(head, 4, 2, f);
    for (s = first; s <= shown->serial; s++) {
        const List *l = &ring[s % RING];
        if (l->serial != s)
            continue;
        fwrite(&l->serial, 4, 1, f);
        fwrite(&l->count, 4, 1, f);
        fwrite(l->words, 4, l->count, f);
    }
    fclose(f);
}
