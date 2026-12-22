/* The geometry engine on a recorded command stream (gfx/g3d.h, khr_g3d_record): the lists it builds,
 * hashed, with NEON and in plain C, and the time each takes. Our own code. Used by port/tests/g3d_replay.c
 * (Linux, armhf under qemu) and by the Vita's KHR_G3D_BENCH (host/vita/main.c). */
#include "g3d_bench.h"
#include "g3d_interp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Hashes {
    uint32_t *serial, *hash;
    int n, capacity;
    void (*each)(const KhrG3dList *shown, void *arg);
    void *arg;
} Hashes;

static void collect(const KhrG3dList *shown, void *arg)
{
    Hashes *h = (Hashes *)arg;
    if (h->n == h->capacity) {
        const int cap = h->capacity ? h->capacity * 2 : 256;
        uint32_t *s = (uint32_t *)realloc(h->serial, sizeof(uint32_t) * (size_t)cap);
        uint32_t *v = s ? (uint32_t *)realloc(h->hash, sizeof(uint32_t) * (size_t)cap) : NULL;
        if (s)
            h->serial = s;
        if (!v)
            return;
        h->hash = v;
        h->capacity = cap;
    }
    h->serial[h->n] = shown->serial;
    h->hash[h->n] = khr_g3d_list_hash(shown);
    h->n++;
}

static void call_each(const KhrG3dList *shown, void *arg)
{
    const Hashes *h = (const Hashes *)arg;
    h->each(shown, h->arg);
}

/* The picture halfway between each two lists in a row (the renderer's 60 fps), hashed and timed. */
typedef struct Between {
    KhrG3dInterp work;
    KhrG3dList older, out;
    uint32_t hash;
    int n;
    double (*now_ms)(void);
    double ms;
} Between;

static void between_each(const KhrG3dList *shown, void *arg)
{
    Between *b = (Between *)arg;
    if (b->older.serial != 0 && b->older.serial + 1 == shown->serial) {
        const double t0 = b->now_ms ? b->now_ms() : 0;
        khr_g3d_interpolate(&b->work, &b->older, shown, 0.5f, &b->out);
        if (b->now_ms)
            b->ms += b->now_ms() - t0;
        b->hash = (b->hash ^ khr_g3d_list_hash(&b->out)) * 16777619u;
        b->n++;
    }
    khr_g3d_list_copy(&b->older, shown);
}

void *khr_g3d_bench_load(const char *path, uint32_t *size)
{
    FILE *f = fopen(path, "rb");
    long n;
    void *data;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    data = n > 0 ? malloc((size_t)n) : NULL;
    if (data && fread(data, 1, (size_t)n, f) != (size_t)n) {
        free(data);
        data = NULL;
    }
    fclose(f);
    *size = (uint32_t)n;
    return data;
}

int khr_g3d_bench(const void *data, uint32_t size, int reps, double (*now_ms)(void), FILE *out,
                  void (*each)(const KhrG3dList *shown, void *arg), void *arg)
{
    Hashes mode[2];
    int m, vblanks = 0, differ = 0, i, r;
    const int saved = khr_g3d_neon;
    memset(mode, 0, sizeof mode);
    for (m = 0; m < 2; m++) {
        khr_g3d_neon = m;
        vblanks = khr_g3d_replay(data, size, collect, &mode[m]);
        if (vblanks < 0) {
            fprintf(out, "g3d bench: not a recording this build replays\n");
            khr_g3d_neon = saved;
            return -1;
        }
    }
    if (mode[0].n != mode[1].n)
        differ = 1;
    for (i = 0; i < mode[0].n && i < mode[1].n; i++)
        if (mode[0].hash[i] != mode[1].hash[i] || mode[0].serial[i] != mode[1].serial[i]) {
            if (differ < 8)
                fprintf(out, "g3d bench: list %u differs: C %08x, NEON %08x\n", mode[0].serial[i], mode[0].hash[i],
                        mode[1].hash[i]);
            differ++;
        }
    {
        uint32_t all = 2166136261u;
        for (i = 0; i < mode[0].n; i++)
            all = (all ^ mode[0].hash[i]) * 16777619u;
        fprintf(out, "g3d bench: %d VBlanks, %d lists, all lists' hash %08x; NEON %s\n", vblanks, mode[0].n, all,
                differ ? "DIFFERS from C" : "the same as C");
    }
    if (now_ms && reps > 0) {
        for (m = 0; m < 2; m++) {
            double best = 1e30;
            khr_g3d_neon = m;
            for (r = 0; r < reps; r++) {
                const double t0 = now_ms();
                khr_g3d_replay(data, size, NULL, NULL);
                {
                    const double t = now_ms() - t0;
                    if (t < best)
                        best = t;
                }
            }
            fprintf(out, "g3d bench: %s: %.3f ms per VBlank (best of %d)\n", m ? "NEON" : "C",
                    best / (vblanks ? vblanks : 1), reps);
        }
    }
    khr_g3d_neon = saved;
    {
        Between b;
        memset(&b, 0, sizeof b);
        b.now_ms = now_ms;
        b.hash = 2166136261u;
        khr_g3d_replay(data, size, between_each, &b);
        fprintf(out, "g3d bench: %d pictures between two lists, hash %08x", b.n, b.hash);
        if (now_ms && b.n)
            fprintf(out, ", %.3f ms each", b.ms / b.n);
        fprintf(out, "\n");
        khr_g3d_interp_free(&b.work);
        khr_g3d_list_free(&b.older);
        khr_g3d_list_free(&b.out);
    }
    if (each) {
        Hashes h;
        memset(&h, 0, sizeof h);
        h.each = each;
        h.arg = arg;
        khr_g3d_replay(data, size, call_each, &h);
    }
    for (m = 0; m < 2; m++) {
        free(mode[m].serial);
        free(mode[m].hash);
    }
    return differ ? 1 : 0;
}
