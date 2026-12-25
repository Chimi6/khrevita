/* What a dumped frame's textures cost the GPU's memory, by a model (docs/port/mods.md "Light textures"): the 3D of gx_N.bin and
 * state_N.bin (KHR_DUMP_STATE=1 KHR_DUMP_GX=8) at 960 x 544, each visible dot reading its texels through a small cache of 64-byte
 * lines, for a pack of 8 times the DS's size. Four ways: 32-bit texels in rows without smaller sizes (as mods' textures were), the
 * same with smaller sizes in the GPU's own order, and DXT5 and DXT1 so. Hidden dots of opaque polygons read nothing, as the
 * Vita's GPU leaves them out. A model: the real cache's size is not known; the ratio between the ways is what it says.
 *   texfetch [KiB of cache] < list      a line per frame: state_N.bin gx_N.bin */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../gfx/g3d.h"
#include "../gpu/texdecode.h"
#include "../mods/khr_mods.h"
#include "../mods/mods_int.h"

unsigned long long khr_host_counter(void);
unsigned long long khr_host_counter_hz(void);
unsigned long long khr_host_counter(void) { return 0; }
unsigned long long khr_host_counter_hz(void) { return 1; }
FILE *mods_open(const ModFile *f) { (void)f; return NULL; } /* (khr_mods_texmake.c is here for its order of texels) */
uint32_t mods_crc(uint32_t crc, const void *data, size_t size) { (void)data, (void)size; return crc; }

#define W 960
#define H 544
#define SETS 4 /* lines a place in the cache can hold */
static float depth[W * H];
static int front[W * H];
static int tile[4] = {0, 0, W - 1, H - 1}; /* the part of the screen being drawn: the Vita's GPU goes tile by tile */
static uint32_t *lines;
static uint32_t cache_sets;
static unsigned long tick, reads, misses;
static uint32_t *age;

static void touch(uint32_t line)
{
    uint32_t *set = lines + line % cache_sets * SETS, *when = age + line % cache_sets * SETS;
    int i, old = 0;
    reads++;
    tick++;
    for (i = 0; i < SETS; i++) {
        if (set[i] == line) {
            when[i] = (uint32_t)tick;
            return;
        }
        if (when[i] < when[old])
            old = i;
    }
    set[old] = line;
    when[old] = (uint32_t)tick;
    misses++;
}

static int wrap(int v, int n, int repeat, int flip)
{
    if (!repeat)
        return v < 0 ? 0 : v >= n ? n - 1 : v;
    if (flip && (v & n))
        return n - 1 - (v & (n - 1));
    return v & (n - 1);
}

enum { ROWS, MIPS, DXT5, DXT1, WAYS };

/* The four texels one dot reads: s, t in texels of the DS's, `size` how many of those a dot's side covers. */
static void sample(const KhrG3dPolygon *p, int way, float s, float t, float size)
{
    int w, h, k, times = 8, x, y, i;
    uint32_t base;
    khr_tex_size(p->tex, &w, &h);
    while (w * times > 1024 || h * times > 1024)
        times /= 2;
    base = (p->tex * 2654435761u) ^ (p->pltt * 0x85ebca6bu); /* a place in memory of its own */
    base &= 0xffffff00;
    w *= times;
    h *= times;
    s *= (float)times;
    t *= (float)times;
    if (way != ROWS) {
        size *= (float)times;
        while (size > 1.414f && w > 8 && h > 8) {
            base += (uint32_t)(w * h * 4) / 64;
            w /= 2, h /= 2, s /= 2, t /= 2, size /= 2;
        }
    }
    x = (int)floorf(s - 0.5f);
    y = (int)floorf(t - 0.5f);
    for (k = 0; k < 4; k++) {
        const int tx = wrap(x + (k & 1), w, (p->tex >> 16) & 1, (p->tex >> 18) & 1), ty = wrap(y + (k >> 1), h, (p->tex >> 17) & 1, (p->tex >> 19) & 1);
        if (way == ROWS || way == MIPS)
            i = (int)mods_tex_place(tx, ty, w, h, way == MIPS) / 16;
        else
            i = (int)mods_tex_place(tx / 4, ty / 4, (w + 3) / 4, (h + 3) / 4, 1) / (way == DXT5 ? 4 : 8);
        touch(base + (uint32_t)i);
    }
}

/* Over a polygon's dots: pass 0 finds what is in front, pass 1 reads. Fans of triangles, attributes over w. */
static unsigned long polygon(const KhrG3dList *l, int n, int way, int pass)
{
    const KhrG3dPolygon *p = &l->polys[n];
    const KhrG3dVertex *v = &l->verts[p->first];
    unsigned long dots = 0;
    int k, x, y;
    for (k = 1; k + 1 < p->count; k++) {
        const KhrG3dVertex *q[3] = {&v[0], &v[k], &v[k + 1]};
        float X[3], Y[3], area, a[3], dx[3], dy[3];
        int i, x0, x1, y0, y1;
        for (i = 0; i < 3; i++) {
            X[i] = q[i]->x * W / 256.0f;
            Y[i] = q[i]->y * H / 192.0f;
        }
        area = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0]);
        if (fabsf(area) < 1e-3f)
            continue;
        for (i = 0; i < 3; i++) {
            const int b = (i + 1) % 3, c = (i + 2) % 3;
            dx[i] = (Y[b] - Y[c]) / area;
            dy[i] = (X[c] - X[b]) / area;
        }
        x0 = (int)fmaxf(tile[0], floorf(fminf(X[0], fminf(X[1], X[2])))), x1 = (int)fminf(tile[2], ceilf(fmaxf(X[0], fmaxf(X[1], X[2]))));
        y0 = (int)fmaxf(tile[1], floorf(fminf(Y[0], fminf(Y[1], Y[2])))), y1 = (int)fminf(tile[3], ceilf(fmaxf(Y[0], fmaxf(Y[1], Y[2]))));
        for (y = y0; y <= y1; y++)
            for (x = x0; x <= x1; x++) {
                float z = 0, iw = 0, s = 0, t = 0, iwx = 0, iwy = 0, sx = 0, sy = 0, tx = 0, ty = 0;
                int in = 1;
                for (i = 0; i < 3; i++) {
                    a[i] = ((i == 0) ? 1.0f : 0.0f) + dx[i] * (x + 0.5f - X[0]) + dy[i] * (y + 0.5f - Y[0]);
                    in &= a[i] >= 0;
                    z += a[i] * q[i]->z;
                }
                if (!in)
                    continue;
                if (pass == 0) {
                    if (z < depth[y * W + x])
                        depth[y * W + x] = z, front[y * W + x] = n;
                    continue;
                }
                if (p->translucent ? z >= depth[y * W + x] : front[y * W + x] != n)
                    continue;
                dots++;
                for (i = 0; i < 3; i++) {
                    const float o = 1.0f / fmaxf(q[i]->w, 1.0f), so = q[i]->s / 16.0f * o, to = q[i]->t / 16.0f * o;
                    iw += a[i] * o, s += a[i] * so, t += a[i] * to;
                    iwx += dx[i] * o, iwy += dy[i] * o;
                    sx += dx[i] * so, sy += dy[i] * so, tx += dx[i] * to, ty += dy[i] * to;
                }
                s /= iw, t /= iw;
                sx = (sx - s * iwx) / iw, sy = (sy - s * iwy) / iw, tx = (tx - t * iwx) / iw, ty = (ty - t * iwy) / iw;
                sample(p, way, s, t, fmaxf(hypotf(sx, tx), hypotf(sy, ty)));
            }
    }
    return dots;
}

static const KhrG3dList *load_lists(const char *path)
{
    FILE *f = fopen(path, "rb");
    uint32_t *w, i, k, at = 2;
    long size;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    rewind(f);
    w = malloc((size_t)size);
    if (!w || fread(w, 1, (size_t)size, f) != (size_t)size)
        return NULL;
    fclose(f);
    khr_g3d_reset();
    for (i = 0; i < w[1]; i++) {
        const uint32_t count = w[at + 1];
        at += 2;
        for (k = 0; k < count; k += 1 + (uint32_t)khr_g3d_param_count(w[at + k]))
            khr_g3d_command(w[at + k], &w[at + k + 1]);
        at += count;
        khr_g3d_vblank();
    }
    free(w);
    return khr_g3d_shown();
}

int main(int argc, char **argv)
{
    static const char *const names[WAYS] = {"32 bits, rows", "32 bits, sizes", "DXT5, sizes", "DXT1, sizes"};
    const int kib = argc > 1 ? atoi(argv[1]) : 16;
    char state[1024], gx[1024];
    cache_sets = (uint32_t)kib * 1024 / 64 / SETS;
    lines = malloc(cache_sets * SETS * 4);
    age = malloc(cache_sets * SETS * 4);
    if (kib < 1 || !lines || !age)
        return 2;
    while (scanf("%1023s %1023s", state, gx) == 2) {
        const KhrG3dList *l = load_lists(gx);
        int way, i;
        if (!l) {
            fprintf(stderr, "texfetch: %s: not a list\n", gx);
            return 1;
        }
        for (i = 0; i < W * H; i++)
            depth[i] = 1e9f, front[i] = -1;
        for (i = 0; i < l->npolys; i++)
            if (!l->polys[i].translucent)
                polygon(l, i, 0, 0);
        printf("%s: %d polygons\n", gx, l->npolys);
        for (way = 0; way < WAYS; way++) {
            unsigned long dots = 0;
            memset(lines, 0xff, cache_sets * SETS * 4);
            memset(age, 0, cache_sets * SETS * 4);
            reads = misses = 0;
            for (tile[1] = 0; tile[1] < H; tile[1] += 32)
                for (tile[0] = 0; tile[0] < W; tile[0] += 32) {
                    tile[2] = tile[0] + 31;
                    tile[3] = tile[1] + 31;
                    for (i = 0; i < l->npolys; i++)
                        if ((l->polys[i].tex >> 26 & 7) != 0)
                            dots += polygon(l, i, way, 1);
                }
            tile[0] = tile[1] = 0;
            tile[2] = W - 1;
            tile[3] = H - 1;
            printf("  %-15s %7lu dots, %6lu KiB read from memory, %5.1f bytes a dot\n", names[way], dots, misses * 64 / 1024, dots ? (double)misses * 64 / (double)dots : 0);
        }
    }
    return 0;
}
