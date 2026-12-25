/* A mod's texture made ready for the GPU (docs/port/mods.md, "Light textures"): the smaller sizes a far surface is drawn
 * from (mipmaps), four or eight times fewer bytes where the eye cannot tell (DXT1, DXT5), the order the Vita's GPU reads
 * best, and a file of the result on the card, so that a PNG is decoded only once. Runs on the decoder's thread
 * (khr_mods_tex.c). Our own code. */
#include "mods_int.h"

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>

/* --- the smaller sizes --- */

int khr_mods_tex_level_bytes(int form, int w, int h)
{
    const int blocks = ((w + 3) / 4) * ((h + 3) / 4);
    return form == KHR_TEX_RGBA ? w * h * 4 : blocks * (form == KHR_TEX_DXT1 ? 8 : 16);
}

int mods_tex_levels(int w, int h, int least)
{
    int n = 1;
    while ((w > 1 || h > 1) && (w / 2 > 0 ? w / 2 : 1) >= least && (h / 2 > 0 ? h / 2 : 1) >= least) {
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
        n++;
    }
    return n;
}

/* The colour of see-through texels is their neighbours', so that smoothing does not draw a dark edge. */
static void edges(uint8_t *t, int w, int h)
{
    int x, y, i, j;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            uint8_t *p = t + (y * w + x) * 4;
            int r = 0, g = 0, b = 0, n = 0;
            if (p[3])
                continue;
            for (j = y - 1; j <= y + 1; j++)
                for (i = x - 1; i <= x + 1; i++) {
                    const uint8_t *q = t + (j * w + i) * 4;
                    if (i < 0 || j < 0 || i >= w || j >= h || !q[3])
                        continue;
                    r += q[0];
                    g += q[1];
                    b += q[2];
                    n++;
                }
            if (n) {
                p[0] = (uint8_t)(r / n);
                p[1] = (uint8_t)(g / n);
                p[2] = (uint8_t)(b / n);
            } else {
                p[0] = p[1] = p[2] = 0;
            }
        }
}

/* Half the size: each texel the mean of four, by their alphas, so that what cannot be seen colours nothing. */
static void half(const uint8_t *in, int w, int h, uint8_t *out)
{
    const int w2 = w > 1 ? w / 2 : 1, h2 = h > 1 ? h / 2 : 1, dx = w > 1 ? 4 : 0, dy = h > 1 ? w * 4 : 0;
    const int step = w > 1 ? 8 : 4;
    int x, y, k;
    for (y = 0; y < h2; y++) {
        const uint8_t *p = in + (h > 1 ? 2 * y : y) * w * 4;
        for (x = 0; x < w2; x++, p += step, out += 4) {
            const uint8_t *a = p, *b = p + dx, *c = p + dy, *d = p + dx + dy;
            const unsigned sum = a[3] + b[3] + c[3] + d[3];
            if (sum == 1020 || sum == 0)
                for (k = 0; k < 3; k++)
                    out[k] = (uint8_t)((a[k] + b[k] + c[k] + d[k] + 2) >> 2);
            else
                for (k = 0; k < 3; k++)
                    out[k] = (uint8_t)((a[k] * a[3] + b[k] * b[3] + c[k] * c[3] + d[k] * d[3] + sum / 2) / sum);
            out[3] = (uint8_t)((sum + 2) >> 2);
        }
    }
}

static int seen(const uint8_t *t, int n)
{
    int i, count = 0;
    for (i = 0; i < n; i++)
        count += t[i * 4 + 3] != 0;
    return count;
}

/* A texture whose format knows only on and off stays so in every size (its polygons are drawn without blending), and as
 * much of it stays on: a fence or a leaf would thin out with distance otherwise. */
static void on_or_off(uint8_t *t, int n, int part, int whole)
{
    const int want = (int)((int64_t)n * part / whole);
    int histogram[256] = {0}, i, least = 256, count = 0;
    for (i = 0; i < n; i++)
        histogram[t[i * 4 + 3]]++;
    do /* (what is nearly solid stays, whatever the count) */
        count += histogram[--least];
    while (least > 1 && (count < want || least > 224));
    for (i = 0; i < n; i++)
        t[i * 4 + 3] = t[i * 4 + 3] >= least ? 255 : 0;
}

/* --- DXT blocks --- */

typedef struct Fit {
    uint16_t c0, c1;
    uint32_t index;
    int error; /* squares summed, over what can be seen */
} Fit;
static uint8_t one5[256][2], one6[256][2]; /* the two ends whose value a third of the way is nearest to a colour's */

static int wide5(int v) { return v << 3 | v >> 2; }
static int wide6(int v) { return v << 2 | v >> 4; }

static void one_tables(void)
{
    int v, a, b;
    if (one5[255][0])
        return;
    for (v = 0; v < 256; v++) {
        int best = 1 << 20;
        for (a = 0; a < 32; a++)
            for (b = 0; b < 32; b++) { /* (ends far apart count a little against: GPUs differ in how they mix) */
                const int d = abs((2 * wide5(a) + wide5(b)) / 3 - v) * 64 + abs(wide5(a) - wide5(b));
                if (d < best)
                    best = d, one5[v][0] = (uint8_t)a, one5[v][1] = (uint8_t)b;
            }
        best = 1 << 20;
        for (a = 0; a < 64; a++)
            for (b = 0; b < 64; b++) {
                const int d = abs((2 * wide6(a) + wide6(b)) / 3 - v) * 64 + abs(wide6(a) - wide6(b));
                if (d < best)
                    best = d, one6[v][0] = (uint8_t)a, one6[v][1] = (uint8_t)b;
            }
    }
}

static void palette(uint16_t c0, uint16_t c1, int p[4][3])
{
    int k;
    p[0][0] = wide5(c0 >> 11), p[0][1] = wide6(c0 >> 5 & 63), p[0][2] = wide5(c0 & 31);
    p[1][0] = wide5(c1 >> 11), p[1][1] = wide6(c1 >> 5 & 63), p[1][2] = wide5(c1 & 31);
    for (k = 0; k < 3; k++) {
        p[2][k] = (2 * p[0][k] + p[1][k]) / 3;
        p[3][k] = (p[0][k] + 2 * p[1][k]) / 3;
    }
}

/* The four colours between two ends: each texel's nearest, and what is lost. */
static void nearest(const uint8_t *t, uint16_t c0, uint16_t c1, Fit *f)
{
    int p[4][3], i, j;
    if (c0 < c1) { /* (the other order means three colours and a hole) */
        const uint16_t c = c0;
        c0 = c1;
        c1 = c;
    }
    f->c0 = c0;
    f->c1 = c1;
    f->index = 0;
    f->error = 0;
    palette(c0, c1, p);
    for (i = 0; i < 16; i++, t += 4) {
        int best = 1 << 30, at = 0;
        for (j = 0; j < (c0 == c1 ? 1 : 4); j++) {
            const int r = t[0] - p[j][0], g = t[1] - p[j][1], b = t[2] - p[j][2], d = r * r + g * g + b * b;
            if (d < best)
                best = d, at = j;
        }
        f->index |= (uint32_t)at << (2 * i);
        if (t[3])
            f->error += best;
    }
}

static int clamp(float v, int most)
{
    const int i = (int)(v * (float)most / 255.0f + 0.5f);
    return v <= 0 ? 0 : i > most ? most : i;
}

static uint16_t pack(const float *c)
{
    return (uint16_t)(clamp(c[0], 31) << 11 | clamp(c[1], 63) << 5 | clamp(c[2], 31));
}

/* A block's colours: along the line they spread on most, then the ends moved to where the texels' choice wants them. */
static void colours(const uint8_t *t, uint8_t *out, int *error)
{
    float mean[3] = {0}, cov[6] = {0}, axis[3], lo = 1e9f, hi = -1e9f, a[3], b[3];
    int i, k, n = 0, low[3] = {255, 255, 255}, high[3] = {0, 0, 0};
    Fit best, f;
    for (i = 0; i < 16; i++)
        if (t[i * 4 + 3]) {
            for (k = 0; k < 3; k++) {
                const int v = t[i * 4 + k];
                mean[k] += (float)v;
                low[k] = v < low[k] ? v : low[k];
                high[k] = v > high[k] ? v : high[k];
            }
            n++;
        }
    if (n == 0) { /* nothing to be seen, but its neighbours are smoothed into it */
        for (i = 0; i < 16; i++)
            for (k = 0; k < 3; k++)
                mean[k] += (float)t[i * 4 + k] / 16.0f;
        best.c0 = best.c1 = pack(mean);
        best.index = 0;
        best.error = 0;
    } else if (low[0] == high[0] && low[1] == high[1] && low[2] == high[2]) {
        best.c0 = (uint16_t)(one5[low[0]][0] << 11 | one6[low[1]][0] << 5 | one5[low[2]][0]);
        best.c1 = (uint16_t)(one5[low[0]][1] << 11 | one6[low[1]][1] << 5 | one5[low[2]][1]);
        nearest(t, best.c0, best.c1, &best);
    } else {
        for (k = 0; k < 3; k++)
            mean[k] /= (float)n;
        for (i = 0; i < 16; i++)
            if (t[i * 4 + 3]) {
                const float r = t[i * 4] - mean[0], g = t[i * 4 + 1] - mean[1], bl = t[i * 4 + 2] - mean[2];
                cov[0] += r * r, cov[1] += r * g, cov[2] += r * bl, cov[3] += g * g, cov[4] += g * bl, cov[5] += bl * bl;
            }
        /* start from the longest row: never at right angles to the answer */
        if (cov[0] >= cov[3] && cov[0] >= cov[5])
            axis[0] = cov[0], axis[1] = cov[1], axis[2] = cov[2];
        else if (cov[3] >= cov[5])
            axis[0] = cov[1], axis[1] = cov[3], axis[2] = cov[4];
        else
            axis[0] = cov[2], axis[1] = cov[4], axis[2] = cov[5];
        for (i = 0; i < 4; i++) {
            const float r = axis[0] * cov[0] + axis[1] * cov[1] + axis[2] * cov[2];
            const float g = axis[0] * cov[1] + axis[1] * cov[3] + axis[2] * cov[4];
            const float bl = axis[0] * cov[2] + axis[1] * cov[4] + axis[2] * cov[5];
            float most = r < 0 ? -r : r;
            most = (g < 0 ? -g : g) > most ? (g < 0 ? -g : g) : most;
            most = (bl < 0 ? -bl : bl) > most ? (bl < 0 ? -bl : bl) : most;
            if (most < 1e-6f)
                break;
            axis[0] = r / most, axis[1] = g / most, axis[2] = bl / most;
        }
        for (i = 0; i < 16; i++)
            if (t[i * 4 + 3]) {
                const float d = (t[i * 4] - mean[0]) * axis[0] + (t[i * 4 + 1] - mean[1]) * axis[1] + (t[i * 4 + 2] - mean[2]) * axis[2];
                lo = d < lo ? d : lo;
                hi = d > hi ? d : hi;
            }
        {
            const float len = axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2];
            for (k = 0; k < 3; k++) {
                a[k] = mean[k] + (len > 0 ? axis[k] * hi / len : 0);
                b[k] = mean[k] + (len > 0 ? axis[k] * lo / len : 0);
            }
        }
        nearest(t, pack(a), pack(b), &best);
        for (n = 0; n < 2 && best.error > 0; n++) { /* least squares for the ends, the choice kept */
            static const float part[4] = {1.0f, 0.0f, 2.0f / 3.0f, 1.0f / 3.0f};
            float aa = 0, ab = 0, bb = 0, x[3] = {0}, y[3] = {0}, det;
            for (i = 0; i < 16; i++)
                if (t[i * 4 + 3]) {
                    const float p = part[best.index >> (2 * i) & 3], q = 1.0f - p;
                    aa += p * p, ab += p * q, bb += q * q;
                    for (k = 0; k < 3; k++)
                        x[k] += p * t[i * 4 + k], y[k] += q * t[i * 4 + k];
                }
            det = aa * bb - ab * ab;
            if (det < 1e-3f)
                break;
            for (k = 0; k < 3; k++) {
                a[k] = (x[k] * bb - y[k] * ab) / det;
                b[k] = (y[k] * aa - x[k] * ab) / det;
            }
            nearest(t, pack(a), pack(b), &f);
            if (f.error >= best.error)
                break;
            best = f;
        }
    }
    mods_put16(out, best.c0);
    mods_put16(out + 2, best.c1);
    mods_put32(out + 4, best.index);
    *error = best.error;
}

/* A block's alphas: eight steps between its ends, or six and exactly nothing and all. */
static void alphas(const uint8_t *t, uint8_t *out)
{
    int lo = 255, hi = 0, lo6 = 255, hi6 = 0, i, j, mode, best_error = 1 << 30;
    for (i = 0; i < 16; i++) {
        const int a = t[i * 4 + 3];
        lo = a < lo ? a : lo;
        hi = a > hi ? a : hi;
        if (a != 0 && a != 255) {
            lo6 = a < lo6 ? a : lo6;
            hi6 = a > hi6 ? a : hi6;
        }
    }
    memset(out, 0, 8);
    out[0] = (uint8_t)hi;
    out[1] = (uint8_t)lo;
    if (lo == hi)
        return;
    if (lo6 > hi6)
        lo6 = hi6 = 0; /* only nothing and all */
    for (mode = 0; mode < 2 && best_error > 0; mode++) {
        int v[8], error = 0;
        uint64_t bits = 0;
        v[0] = mode ? lo6 : hi;
        v[1] = mode ? hi6 : lo;
        if (mode) {
            for (i = 1; i < 5; i++)
                v[i + 1] = ((5 - i) * v[0] + i * v[1]) / 5;
            v[6] = 0;
            v[7] = 255;
        } else {
            for (i = 1; i < 7; i++)
                v[i + 1] = ((7 - i) * v[0] + i * v[1]) / 7;
        }
        for (i = 0; i < 16; i++) {
            const int a = t[i * 4 + 3];
            int best = 1 << 20, at = 0;
            for (j = 0; j < 8; j++) {
                const int d = (a - v[j]) * (a - v[j]);
                if (d < best)
                    best = d, at = j;
            }
            error += best;
            bits |= (uint64_t)at << (3 * i);
        }
        if (error < best_error) {
            best_error = error;
            out[0] = (uint8_t)v[0];
            out[1] = (uint8_t)v[1];
            for (i = 0; i < 6; i++)
                out[2 + i] = (uint8_t)(bits >> (8 * i));
        }
    }
}

/* Every second bit: a place along one side of a square whose texels lie in the order of a Z. */
static uint32_t spread(uint32_t x)
{
    x = (x | x << 8) & 0x00ff00ff;
    x = (x | x << 4) & 0x0f0f0f0f;
    x = (x | x << 2) & 0x33333333;
    return (x | x << 1) & 0x55555555;
}

/* Where the texel or block x, y of w x h (powers of two) lies in the Vita GPU's order: squares of the shorter side one
 * after the other, y before x in each. */
uint32_t mods_tex_place(int x, int y, int w, int h, int swizzled)
{
    const uint32_t side = (uint32_t)(w < h ? w : h);
    if (!swizzled)
        return (uint32_t)(y * w + x);
    return ((uint32_t)x / side + (uint32_t)y / side) * side * side + (spread((uint32_t)x % side) << 1 | spread((uint32_t)y % side));
}

/* One size into the form it goes to the GPU in. The blocks a player could see the difference in are counted. */
static int store(const uint8_t *in, int w, int h, int form, int swizzled, uint8_t *out)
{
    const int cell = form == KHR_TEX_RGBA ? 1 : 4, bytes = form == KHR_TEX_DXT5 ? 16 : form == KHR_TEX_DXT1 ? 8 : 4;
    const int across = (w + cell - 1) / cell, down = (h + cell - 1) / cell;
    int x, y, i, j, bad = 0;
    if (form == KHR_TEX_RGBA && !swizzled) {
        memcpy(out, in, (size_t)(w * h) * 4);
        return 0;
    }
    for (y = 0; y < down; y++)
        for (x = 0; x < across; x++) {
            uint8_t *to = out + mods_tex_place(x, y, across, down, swizzled) * (uint32_t)bytes, block[64];
            int error;
            if (form == KHR_TEX_RGBA) {
                memcpy(to, in + (y * w + x) * 4, 4);
                continue;
            }
            for (j = 0; j < 4; j++) /* (a size of 1 or 2: its texels again) */
                for (i = 0; i < 4; i++)
                    memcpy(block + (j * 4 + i) * 4, in + (((y * 4 + j) % h) * w + (x * 4 + i) % w) * 4, 4);
            if (form == KHR_TEX_DXT5) {
                alphas(block, to);
                to += 8;
            }
            colours(block, to, &error);
            bad += error > MODS_TEX_SEEN;
        }
    return bad;
}

/* --- the whole texture --- */

uint8_t *mods_tex_make(KhrModPicture *p, uint8_t *rgba, int how, int alpha, int times)
{
    uint8_t *level[12] = {NULL}, *out = NULL;
    const int w = p->w, h = p->h, n = w * h, swizzled = (how & KHR_TEX_SWIZZLED) != 0;
    const int levels = how & KHR_TEX_MIPS && times > 1 ? mods_tex_levels(w, h, how & KHR_TEX_SWIZZLED ? 8 : 1) : 1;
    int i, k, form = KHR_TEX_RGBA, a = w, b = h, on;
    uint32_t bytes;
    /* its own alphas decide how its batches are drawn (khr_gl3d.c, batch_parts), in the shader's steps of 63: 249 and more is the
     * DS's 31, 6 and less its 0; smoothing makes alphas between two texels */
    p->solid = 1;
    p->full = p->partial = 0;
    for (i = 0; i < n; i++) {
        const int v = alpha ? rgba[i * 4 + 3] : rgba[i * 4 + 3] >= 128 ? 255 : 0; /* (a format that only knows on and off) */
        rgba[i * 4 + 3] = (uint8_t)v;
        p->solid &= v == 255;
        p->full |= v >= 249;
        p->partial |= v > 6 && v < 249;
    }
    if (!p->solid)
        edges(rgba, w, h);
    if (times > 1 && !p->solid)
        p->partial = 1;
    p->form = KHR_TEX_RGBA;
    p->levels = 1;
    p->swizzled = 0;
    p->bytes = (uint32_t)n * 4;
    if (times <= 1 || !(how & (KHR_TEX_MIPS | KHR_TEX_SMALLER | KHR_TEX_SWIZZLED)))
        return rgba; /* as it is */
    level[0] = rgba;
    on = p->solid || alpha ? 0 : seen(rgba, n);
    for (k = 1; k < levels; k++) {
        const int a2 = a > 1 ? a / 2 : 1, b2 = b > 1 ? b / 2 : 1;
        if (!(level[k] = malloc((size_t)(a2 * b2) * 4)))
            goto done;
        half(level[k - 1], a, b, level[k]);
        a = a2;
        b = b2;
    }
    if (!p->solid) /* (after all were made: each from the soft alphas of the one before) */
        for (k = 1, a = w, b = h; k < levels; k++) {
            a = a > 1 ? a / 2 : 1;
            b = b > 1 ? b / 2 : 1;
            if (!alpha)
                on_or_off(level[k], a * b, on, n);
            edges(level[k], a, b);
        }
    if (how & KHR_TEX_SMALLER)
        form = p->solid ? KHR_TEX_DXT1 : KHR_TEX_DXT5;
    one_tables();
    for (;;) {
        uint32_t at = 0;
        int bad = 0;
        for (k = 0, a = w, b = h, bytes = 0; k < levels; k++, a = a > 1 ? a / 2 : 1, b = b > 1 ? b / 2 : 1)
            bytes += (uint32_t)khr_mods_tex_level_bytes(form, a, b);
        if (!(out = malloc(bytes)))
            goto done;
        for (k = 0, a = w, b = h; k < levels; k++, a = a > 1 ? a / 2 : 1, b = b > 1 ? b / 2 : 1) {
            const int off = store(level[k], a, b, form, swizzled, out + at);
            at += (uint32_t)khr_mods_tex_level_bytes(form, a, b);
            if (k == 0 && (bad = off) > n / 16 / MODS_TEX_BAD)
                break;
        }
        if (form == KHR_TEX_RGBA || bad <= n / 16 / MODS_TEX_BAD)
            break;
        free(out); /* it would show: all its colours, then */
        form = KHR_TEX_RGBA;
    }
    p->form = form;
    p->levels = levels;
    p->swizzled = swizzled;
    p->bytes = bytes;
done:
    for (k = 1; k < 12; k++)
        free(level[k]);
    if (out)
        free(rgba);
    return out ? out : rgba; /* (no memory left: as it is) */
}

/* --- the files on the card --- */

#define VERSION 1
#define HEAD 48
static char folder[256];
static int64_t kept = -1; /* bytes in the folder; -1: not looked at yet */

void mods_tex_cache(const char *path)
{
    snprintf(folder, sizeof folder, "%s", path ? path : "");
}

static uint64_t hash(uint64_t h, const uint8_t *p, size_t n) /* FNV-1a */
{
    while (n--)
        h = (h ^ *p++) * 0x100000001b3ull;
    return h;
}

/* What a PNG shows, without decoding it: every byte before its picture data (size, palette, transparent colour) and the
 * last ones, among them the checksums of its unpacked rows and of the last part. 0: it cannot be read. */
static uint64_t fingerprint(const ModFile *file)
{
    uint8_t b[4096];
    FILE *f = mods_open(file);
    uint64_t h = 0xcbf29ce484222325ull;
    size_t n = f ? fread(b, 1, sizeof b, f) : 0, at = 8;
    if (n < 64 || memcmp(b, "\x89PNG\r\n\x1a\n", 8)) {
        if (f)
            fclose(f);
        return 0;
    }
    while (at + 8 <= n && memcmp(b + at + 4, "IDAT", 4)) { /* a length, a name, that many bytes, a checksum */
        const uint32_t size = (uint32_t)b[at] << 24 | (uint32_t)b[at + 1] << 16 | (uint32_t)b[at + 2] << 8 | b[at + 3];
        at = size < sizeof b ? at + 12 + size : sizeof b;
    }
    if (at + 8 <= n) {
        h = hash(h, b, at);
        n = fseek(f, -64L, SEEK_END) == 0 ? fread(b, 1, 64, f) : 0;
        h = hash(h, b, n);
    } else { /* a long description in front: all of it */
        do
            h = hash(h, b, n);
        while ((n = fread(b, 1, sizeof b, f)) > 0);
        n = 64;
    }
    fclose(f);
    mods_put32(b, file->size);
    return n == 64 ? hash(h, b, 4) : 0;
}

static void place(char *path, size_t size, uint64_t key, const char *end)
{
    snprintf(path, size, "%s/%08x%08x.%s", folder, (unsigned)(key >> 32), (unsigned)key, end);
}

uint64_t mods_tex_key(const ModFile *file, int width, int height, int alpha, int how)
{
    uint8_t b[8] = {VERSION, (uint8_t)how, (uint8_t)alpha, 0};
    uint64_t key = folder[0] ? fingerprint(file) : 0;
    mods_put16(b + 4, (uint32_t)width);
    mods_put16(b + 6, (uint32_t)height);
    return key ? hash(key, b, 8) : 0;
}

uint8_t *mods_tex_load(uint64_t key, KhrModPicture *p)
{
    char path[300];
    uint8_t head[HEAD], *data = NULL;
    uint32_t bytes = 0;
    int k, a, b, good;
    FILE *f;
    place(path, sizeof path, key, "tex");
    if (!(f = fopen(path, "rb")))
        return NULL;
    good = fread(head, 1, HEAD, f) == HEAD && !memcmp(head, "KHTX", 4) && mods_u32(head + 4) == VERSION && mods_u32(head + 44) == mods_crc(0, head, 44);
    if (good) {
        p->form = head[8];
        p->levels = head[9];
        p->swizzled = head[10];
        p->solid = head[11] & 1;
        p->full = head[11] >> 1 & 1;
        p->partial = head[11] >> 2 & 1;
        p->w = (int)mods_u16(head + 12);
        p->h = (int)mods_u16(head + 14);
        p->bytes = mods_u32(head + 16);
        good = p->form <= KHR_TEX_DXT5 && p->levels >= 1 && p->levels <= 12 && p->w > 0 && p->h > 0 && p->w <= 1024 && p->h <= 1024;
        for (k = 0, a = p->w, b = p->h; good && k < p->levels; k++, a = a > 1 ? a / 2 : 1, b = b > 1 ? b / 2 : 1)
            bytes += (uint32_t)khr_mods_tex_level_bytes(p->form, a, b);
        good = good && bytes == p->bytes && (data = malloc(bytes)) != NULL && fread(data, 1, bytes, f) == bytes && mods_crc(0, data, bytes) == mods_u32(head + 20);
    }
    fclose(f);
    if (!good) {
        free(data);
        remove(path); /* cut short or damaged: it is made anew */
        return NULL;
    }
    return data;
}

typedef struct Old {
    char name[24];
    int64_t time;
    uint32_t size;
} Old;

static int by_time(const void *a, const void *b)
{
    const Old *x = a, *y = b;
    return x->time < y->time ? -1 : x->time > y->time;
}

/* How full the folder is; `most` or more: the oldest files go until it is three quarters of that. */
static void tidy(int64_t most)
{
    DIR *d = opendir(folder);
    struct dirent *e;
    Old *list = NULL;
    int count = 0, room = 0, i;
    kept = 0;
    while (d && (e = readdir(d)) != NULL) {
        char path[300];
        struct stat st;
        const size_t n = strlen(e->d_name);
        if (n != 20 || (strcmp(e->d_name + 16, ".tex") && strcmp(e->d_name + 16, ".new")))
            continue; /* none of ours */
        snprintf(path, sizeof path, "%s/%.20s", folder, e->d_name);
        if (stat(path, &st) != 0)
            continue;
        if (count == room) {
            Old *more = realloc(list, sizeof *list * (size_t)(room = room ? room * 2 : 256));
            if (!more)
                break;
            list = more;
        }
        snprintf(list[count].name, sizeof list[count].name, "%.20s", e->d_name);
        list[count].time = strcmp(e->d_name + 16, ".new") ? (int64_t)st.st_mtime : 0; /* one never finished goes first */
        list[count].size = (uint32_t)st.st_size;
        kept += list[count++].size;
    }
    if (d)
        closedir(d);
    if (kept >= most && count) {
        qsort(list, (size_t)count, sizeof *list, by_time);
        for (i = 0; i < count && kept > most / 4 * 3; i++) {
            char path[300];
            snprintf(path, sizeof path, "%s/%s", folder, list[i].name);
            if (remove(path) == 0)
                kept -= list[i].size;
        }
    }
    free(list);
}

void mods_tex_save(uint64_t key, const KhrModPicture *p, const uint8_t *data)
{
    char path[300], final[300];
    uint8_t head[HEAD] = {0};
    const char *env = getenv("KHR_MODS_CACHE_MB");
    const int64_t most = (int64_t)(env ? atoi(env) : MODS_TEX_CACHE_MB) << 20;
    uint32_t at, n;
    int good;
    FILE *f;
    if (!folder[0] || most <= 0)
        return;
    if (kept < 0) {
        mkdir(folder, 0777);
        tidy(most);
    }
    if (kept + p->bytes + HEAD > most)
        tidy(most - p->bytes - HEAD);
    memcpy(head, "KHTX", 4);
    mods_put32(head + 4, VERSION);
    head[8] = (uint8_t)p->form;
    head[9] = (uint8_t)p->levels;
    head[10] = (uint8_t)p->swizzled;
    head[11] = (uint8_t)(p->solid | p->full << 1 | p->partial << 2);
    mods_put16(head + 12, (uint32_t)p->w);
    mods_put16(head + 14, (uint32_t)p->h);
    mods_put32(head + 16, p->bytes);
    mods_put32(head + 20, mods_crc(0, data, p->bytes));
    mods_put32(head + 44, mods_crc(0, head, 44));
    place(path, sizeof path, key, "new");
    place(final, sizeof final, key, "tex");
    if (!(f = fopen(path, "wb"))) {
        fprintf(stderr, "khrevita: mods: nothing can be kept in %s\n", folder);
        folder[0] = 0;
        return;
    }
    good = fwrite(head, 1, HEAD, f) == HEAD;
    for (at = 0; good && at < p->bytes; at += n) { /* in parts: the game's own reads of the card come between */
        n = p->bytes - at < 65536 ? p->bytes - at : 65536;
        good = fwrite(data + at, 1, n, f) == n;
    }
    good = fclose(f) == 0 && good;
    if (good) {
        remove(final); /* (the Vita's rename replaces nothing) */
        good = rename(path, final) == 0;
    }
    if (good) {
        kept += p->bytes + HEAD;
    } else { /* the card is full: play on without */
        remove(path);
        fprintf(stderr, "khrevita: mods: no room to keep textures in %s\n", folder);
        folder[0] = 0;
    }
}
