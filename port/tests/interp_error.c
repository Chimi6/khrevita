/* How far off the picture between two lists is (gfx/g3d_interp.h), with the camera's way worked out from the polygons (KHR_INTERP_CAMERA=0) and
 * with the cameras the lists hold, measured on recorded command streams (KHR_G3D_RECORD) wherever the camera turns by half a degree or more:
 *   interp_error [--list] [--moves] <recording>...
 * (--list: each polygon off by more than 2 pixels; --moves: also where the camera only moves)
 * Of three lists in a row the first and the third are interpolated, and the vertices compared with the second, which the game made. The game's
 * camera does not move evenly, so a polygon exactly halfway is off as well: that error is the least there can be, and what stands is compared with
 * its place exactly halfway too, seen by a camera with half the motion. Then the same for two lists in a row, as the game is played.
 * What stands is a polygon with one of the same material and texels at the same place of the world in the other lists; what moves is told by being
 * the only one like it in all three. A polygon's error is its worst corner's in the view, in pixels of a picture 544 high.
 * The recordings hold game data: they stay in build/. Our own code. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../gfx/g3d_bench.h"
#include "../gfx/g3d_interp.h"

typedef struct List3 {
    KhrG3dList l;
    double *world;            /* for each vertex before clipping: its place in the world */
    double clip[KHR_G3D_CAMERAS][16];
    int ok[KHR_G3D_CAMERAS], main;
    uint32_t *sig;            /* for each polygon: its material, texels and corners' number */
    int32_t *heads, *next;    /* chained by it */
    int verts, polys;
} List3;

#define CHAINS 4096
#define BINS 200000 /* of 1/100 pixel */

typedef struct Errors {
    double sum;
    long n, off, bin[BINS + 1], as_is;
} Errors;

static List3 three[3];
static KhrG3dInterp work[2];
/* against the list left out: what stands (worked out, known, placed exactly halfway), what moves; what stands against exactly halfway */
enum { STANDS, MOVES = 3, EVEN = 5, KINDS = 7 };
static Errors over[KINDS], played[KINDS], all_over[KINDS], all_played[KINDS];
static double ms[2];
static long pictures, cuts, unknown;
static int print_lists, any_way;

static int invert(const double *a, double *out)
{
    double w[4][8];
    int r, c, k;
    for (r = 0; r < 4; r++)
        for (c = 0; c < 8; c++)
            w[r][c] = c < 4 ? a[4 * r + c] : c - 4 == r;
    for (c = 0; c < 4; c++) {
        int best = c;
        for (r = c; r < 4; r++)
            if (fabs(w[r][c]) > fabs(w[best][c]))
                best = r;
        if (fabs(w[best][c]) < 1e-9)
            return 0;
        for (k = 0; k < 8; k++) {
            const double t = w[c][k];
            w[c][k] = w[best][k];
            w[best][k] = t;
        }
        for (r = 0; r < 4; r++) {
            const double f = w[r][c] / w[c][c];
            for (k = 0; k < 8 && r != c; k++)
                w[r][k] -= f * w[c][k];
        }
    }
    for (r = 0; r < 4; r++)
        for (c = 0; c < 4; c++)
            out[4 * r + c] = w[r][4 + c] / w[r][r];
    return 1;
}

static void row_times(const double *v, const double *m, double *out)
{
    int c;
    for (c = 0; c < 4; c++)
        out[c] = v[0] * m[c] + v[1] * m[4 + c] + v[2] * m[8 + c] + v[3] * m[12 + c];
}

static void prepare(List3 *t)
{
    const KhrG3dList *l = &t->l;
    double back[KHR_G3D_CAMERAS][16];
    int count[KHR_G3D_CAMERAS] = {0};
    int i, k, r, c;
    if (t->verts < l->npre_verts) {
        t->verts = l->npre_verts * 2;
        t->world = realloc(t->world, sizeof(double) * 4 * t->verts);
    }
    if (t->polys < l->npre) {
        t->polys = l->npre * 2;
        t->sig = realloc(t->sig, sizeof(uint32_t) * t->polys);
        t->next = realloc(t->next, sizeof(int32_t) * t->polys);
    }
    if (!t->heads)
        t->heads = malloc(sizeof(int32_t) * CHAINS);
    memset(t->heads, 0, sizeof(int32_t) * CHAINS);
    for (i = 0; i < l->ncameras; i++) {
        double view[16], proj[16];
        for (r = 0; r < 4; r++)
            for (c = 0; c < 4; c++) {
                view[4 * r + c] = c < 3 ? l->cameras[i].view[3 * r + c] / 4096.0 : r == 3;
                proj[4 * r + c] = l->cameras[i].proj[4 * r + c] / 4096.0;
            }
        for (r = 0; r < 4; r++)
            row_times(&view[4 * r], proj, &t->clip[i][4 * r]);
        t->ok[i] = invert(t->clip[i], back[i]) && l->cameras[i].proj[11] != 0;
    }
    for (i = l->npre - 1; i >= 0; i--) {
        const KhrG3dPolygon *p = &l->pre[i];
        const int cam = KHR_G3D_CAMERA_OF(p);
        uint32_t h = l->pre_info[i].occurrence + (uint32_t)p->count;
        for (k = 0; k < p->count; k++) {
            const int32_t *w = l->pre_verts[p->first + k].word;
            const double v[4] = {w[0] / 4096.0, w[1] / 4096.0, w[2] / 4096.0, w[3] / 4096.0};
            h = (h ^ (uint32_t)w[7]) * 16777619u;
            h = (h ^ (uint32_t)w[8]) * 16777619u;
            if (cam >= 0 && t->ok[cam])
                row_times(v, back[cam], &t->world[4 * (p->first + k)]);
        }
        if (cam >= 0)
            count[cam]++;
        t->sig[i] = h;
        t->next[i] = t->heads[h % CHAINS];
        t->heads[h % CHAINS] = i + 1;
    }
    t->main = -1;
    for (i = 0; i < l->ncameras; i++)
        if (t->ok[i] && (t->main < 0 || count[i] > count[t->main]))
            t->main = i;
}

static double room_at(const List3 *t, int v)
{
    return 0.01 + 0.0015 * fabs(t->l.pre_verts[v].word[3] / 4096.0);
}

/* How many polygons of `t` are like its polygon `i`. */
static int alike_in(const List3 *t, int i)
{
    int j, n = 0;
    for (j = t->heads[t->sig[i] % CHAINS]; j > 0; j = t->next[j - 1])
        n += t->sig[j - 1] == t->sig[i];
    return n;
}

/* The polygon of `t` like polygon `i` of `of`: at the same place of the world (`stands`), or the only one like it, or -1; how near the nearest
 * is that is like it. */
static int find(const List3 *t, const List3 *of, int i, int *stands, double *near)
{
    int j, one = -1, n = 0;
    *stands = 0;
    *near = 1e9;
    for (j = t->heads[of->sig[i] % CHAINS]; j > 0; j = t->next[j - 1]) {
        const int cam = KHR_G3D_CAMERA_OF(&t->l.pre[j - 1]);
        double far = 0;
        int k, there = 1;
        if (t->sig[j - 1] != of->sig[i] || cam < 0 || !t->ok[cam])
            continue;
        n++;
        one = j - 1;
        for (k = 0; k < of->l.pre[i].count; k++) {
            const double *a = &t->world[4 * (t->l.pre[j - 1].first + k)], *b = &of->world[4 * (of->l.pre[i].first + k)];
            const double d = fmax(fabs(a[0] - b[0]), fmax(fabs(a[1] - b[1]), fabs(a[2] - b[2])));
            there &= d < room_at(of, of->l.pre[i].first + k);
            far = fmax(far, d);
        }
        *near = fmin(*near, far);
        if (there) {
            *stands = 1;
            return j - 1;
        }
    }
    return n == 1 ? one : -1;
}

static int seen(const double *v, double widen)
{
    return v[3] > 0.05 && fabs(v[0]) <= widen * v[3] && fabs(v[1]) <= v[3];
}

static double apart(const double *a, const double *b)
{
    if (b[3] <= 0.0)
        return 2000.0;
    return hypot((a[0] / a[3] - b[0] / b[3]) * 362.67, (a[1] / a[3] - b[1] / b[3]) * 272.0);
}

static void add(Errors *e, double d, int as_is)
{
    const long at = (long)(d * 100.0);
    e->sum += d < 2000.0 ? d : 2000.0;
    e->n++;
    e->off += d > 2.0;
    e->as_is += as_is;
    e->bin[at < BINS ? at : BINS]++;
}

static double percentile(const Errors *e, double share)
{
    long i, n = 0;
    for (i = 0; i <= BINS; i++)
        if ((n += e->bin[i]) >= (long)(e->n * share + 0.999999))
            break;
    return i / 100.0;
}

static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}

static void vertex_of(const KhrG3dPreVertex *v, double *out)
{
    int k;
    for (k = 0; k < 4; k++)
        out[k] = v->word[k] / 4096.0;
}

/* The square root of a matrix (Denman and Beavers' steps): of a camera's motion, the motion that done twice is it. 0: none found. */
static int square_root(const double *m, double *out)
{
    double y[16], z[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    int n, k;
    memcpy(y, m, sizeof y);
    for (n = 0; n < 30; n++) {
        double yi[16], zi[16];
        if (!invert(y, yi) || !invert(z, zi))
            return 0;
        for (k = 0; k < 16; k++) {
            y[k] = (y[k] + zi[k]) / 2;
            z[k] = (z[k] + yi[k]) / 2;
        }
    }
    memcpy(out, y, sizeof y);
    return 1;
}

/* From the world to the clip space of the camera halfway between `a` and `b`; 0: there is none. */
static int halfway(const KhrG3dCamera *a, const KhrG3dCamera *b, double *out)
{
    double va[16], vb[16], p[16], no[16], motion[16], half[16], mid[16];
    int r, c;
    for (r = 0; r < 4; r++)
        for (c = 0; c < 4; c++) {
            va[4 * r + c] = c < 3 ? a->view[3 * r + c] / 4096.0 : r == 3;
            vb[4 * r + c] = c < 3 ? b->view[3 * r + c] / 4096.0 : r == 3;
            p[4 * r + c] = (a->proj[4 * r + c] + b->proj[4 * r + c]) / 8192.0;
        }
    if (!invert(vb, no))
        return 0;
    for (r = 0; r < 4; r++)
        row_times(&no[4 * r], va, &motion[4 * r]);
    if (!square_root(motion, half))
        return 0;
    for (r = 0; r < 4; r++)
        row_times(&vb[4 * r], half, &mid[4 * r]);
    for (r = 0; r < 4; r++)
        row_times(&mid[4 * r], p, &out[4 * r]);
    return 1;
}

/* How far the camera went between two lists: its turn in degrees and its eye's way. */
static void step(const KhrG3dCamera *a, const KhrG3dCamera *b, double *turn, double *way)
{
    double trace = 0, d2 = 0;
    int r, k;
    for (k = 0; k < 9; k++)
        trace += (double)a->view[k] * b->view[k] / (4096.0 * 4096.0);
    for (r = 0; r < 3; r++) {
        double ea = 0, eb = 0;
        for (k = 0; k < 3; k++) {
            ea -= (double)a->view[9 + k] * a->view[3 * r + k] / (4096.0 * 4096.0);
            eb -= (double)b->view[9 + k] * b->view[3 * r + k] / (4096.0 * 4096.0);
        }
        d2 += (ea - eb) * (ea - eb);
    }
    *turn = acos(fmax(-1.0, fmin(1.0, (trace - 1) / 2))) * 57.29578;
    *way = sqrt(d2);
}

/* The picture halfway between `a` and `c`. With `b`, the list between them, its error against that one; as the game is played there is none, and
 * the error of what stands against halfway is taken, `next` telling whether what came into the view stands. */
static void measure(const List3 *a, const List3 *b, const List3 *c, const List3 *next, Errors *to)
{
    static double mid_clip[KHR_G3D_CAMERAS][KHR_G3D_CAMERAS][16];
    signed char mid_there[KHR_G3D_CAMERAS][KHR_G3D_CAMERAS];
    const List3 *look = b ? b : next;
    double turn, way;
    int i, k, m;
    if (a->main < 0 || c->main < 0 || look->main < 0)
        return;
    step(&a->l.cameras[a->main], &c->l.cameras[c->main], &turn, &way);
    if (turn < 0.5 && !(any_way && way > 0.02))
        return;
    if (turn > 60.0 || way > 5.0) {
        cuts++;
        return;
    }
    memset(mid_there, 0, sizeof mid_there);
    for (m = 0; m < 2; m++) {
        const double t0 = now_ms();
        khr_g3d_interp_cameras = m;
        khr_g3d_between_plan(&work[m], &a->l, &c->l);
        ms[m] += now_ms() - t0;
    }
    pictures++;
    for (i = 0; i < c->l.npre; i++) {
        const KhrG3dPolygon *p = &c->l.pre[i];
        const int cam = KHR_G3D_CAMERA_OF(p);
        double worst[3] = {0, 0, 0}, worst_even[2] = {0, 0}, near_a, near_b;
        int in_a, in_b, stands_a, stands_b, stands, of, any = 0, any_even = 0, how[2];
        KhrG3dPreVertex mid[2][4];
        if (cam < 0 || !c->ok[cam] || p->count > 4)
            continue;
        in_a = find(a, c, i, &stands_a, &near_a);
        in_b = find(look, c, i, &stands_b, &near_b);
        /* what stood nowhere in the first list has just come into the view, unless one like it was near: then it moves */
        stands = stands_a ? (!b || stands_b) : stands_b && near_a > 3.0;
        if (!stands && (!b || in_a < 0 || in_b < 0 || alike_in(c, i) != 1)) {
            unknown++;
            continue;
        }
        of = stands_a ? KHR_G3D_CAMERA_OF(&a->l.pre[in_a]) : a->main;
        if (stands && !mid_there[cam][of])
            mid_there[cam][of] = halfway(&a->l.cameras[of], &c->l.cameras[cam], mid_clip[cam][of]) ? 1 : -1;
        for (m = 0; m < 2; m++)
            how[m] = khr_g3d_between_vertices(&work[m], &a->l, &c->l, i, mid[m]);
        for (k = 0; k < p->count; k++) {
            double truth[4], even[4], got[4], d;
            if (b) {
                vertex_of(&b->l.pre_verts[b->l.pre[in_b].first + k], truth);
                if (seen(truth, b->l.widen)) {
                    any = 1;
                    for (m = 0; m < 2; m++) {
                        vertex_of(&mid[m][k], got);
                        d = apart(truth, got);
                        worst[m] = d > worst[m] ? d : worst[m];
                    }
                }
            }
            if (!stands || mid_there[cam][of] != 1)
                continue;
            row_times(&c->world[4 * (p->first + k)], mid_clip[cam][of], even);
            if (b && seen(truth, b->l.widen)) {
                d = apart(truth, even);
                worst[2] = d > worst[2] ? d : worst[2];
            }
            if (!seen(even, c->l.widen))
                continue;
            any_even = 1;
            for (m = 0; m < 2; m++) {
                vertex_of(&mid[m][k], got);
                d = apart(even, got);
                worst_even[m] = d > worst_even[m] ? d : worst_even[m];
            }
        }
        for (m = 0; m < 2; m++) {
            if (any)
                add(&to[stands ? STANDS + m : MOVES + m], worst[m], how[m] == 0);
            if (any_even)
                add(&to[EVEN + m], worst_even[m], how[m] == 0);
        }
        if (any && stands)
            add(&to[STANDS + 2], worst[2], 0);
        if (print_lists && any_even && (worst_even[1] > 2.0 || print_lists > 1) && worst_even[0] + worst_even[1] > 2.0)
            printf("  %s %u turn %.1f way %.2f polygon %d material %08x model %d%s: %.1f, before %.1f; how %d, partner %d (camera %d)\n",
                   b ? "over" : "list", (unsigned)c->l.serial, turn, way, i, (unsigned)c->l.pre_info[i].occurrence, (int)KHR_G3D_MODEL_OF(p),
                   stands_a ? "" : " new", worst_even[1], worst_even[0], how[1], (int)work[1].match[i], (int)work[1].camera);
    }
}

static void each(const KhrG3dList *shown, void *arg)
{
    List3 was = three[0];
    (void)arg;
    three[0] = three[1];
    three[1] = three[2];
    three[2] = was;
    khr_g3d_list_copy(&three[2].l, shown);
    prepare(&three[2]);
    if (three[0].l.serial != 0 && three[0].l.serial + 2 == shown->serial) {
        measure(&three[0], &three[1], &three[2], NULL, over);
        measure(&three[0], NULL, &three[1], &three[2], played);
    }
}

static void put(const char *what, const Errors *e)
{
    if (e->n)
        printf("  %-36s %8ld polygons  mean %7.3f  99%% %7.2f  over 2 pixels %7ld (%.3f%%)  as it is %ld\n", what, e->n, e->sum / e->n,
               percentile(e, 0.99), e->off, 100.0 * e->off / e->n, e->as_is);
}

static void report(Errors *o, Errors *p)
{
    puts(" over a list left out, against that list:");
    put("standing, worked out", &o[STANDS]);
    put("standing, the cameras known", &o[STANDS + 1]);
    put("standing, exactly halfway", &o[STANDS + 2]);
    put("moving, worked out", &o[MOVES]);
    put("moving, the cameras known", &o[MOVES + 1]);
    puts(" the same, what stands against exactly halfway:");
    put("worked out", &o[EVEN]);
    put("the cameras known", &o[EVEN + 1]);
    puts(" as played, what stands against exactly halfway:");
    put("worked out", &p[EVEN]);
    put("the cameras known", &p[EVEN + 1]);
}

static void sum_up(Errors *all, Errors *one)
{
    int k, i;
    for (k = 0; k < KINDS; k++) {
        all[k].sum += one[k].sum;
        all[k].n += one[k].n;
        all[k].off += one[k].off;
        all[k].as_is += one[k].as_is;
        for (i = 0; i <= BINS; i++)
            all[k].bin[i] += one[k].bin[i];
    }
    memset(one, 0, sizeof *one * KINDS);
}

int main(int argc, char **argv)
{
    int i, files = 0;
    for (i = 1; i < argc; i++) {
        uint32_t size;
        void *data;
        if (strcmp(argv[i], "--list") == 0) {
            print_lists++;
            continue;
        }
        if (strcmp(argv[i], "--moves") == 0) {
            any_way = 1;
            continue;
        }
        data = khr_g3d_bench_load(argv[i], &size);
        if (!data) {
            fprintf(stderr, "interp_error: cannot read %s\n", argv[i]);
            return 2;
        }
        three[0].l.serial = three[1].l.serial = three[2].l.serial = 0;
        if (khr_g3d_replay(data, size, each, NULL) < 0) {
            fprintf(stderr, "interp_error: %s is not a recording this build replays\n", argv[i]);
            return 2;
        }
        free(data);
        printf("%s\n", argv[i]);
        report(over, played);
        sum_up(all_over, over);
        sum_up(all_played, played);
        files++;
    }
    if (files == 0) {
        fprintf(stderr, "usage: interp_error [--list] [--moves] <recording>...\n");
        return 2;
    }
    printf("all: %ld pictures (%ld cuts left out, %ld polygons without a known place)\n", pictures, cuts, unknown);
    report(all_over, all_played);
    printf(" plan %.3f ms, worked out %.3f\n", ms[1] / pictures, ms[0] / pictures);
    return 0;
}
