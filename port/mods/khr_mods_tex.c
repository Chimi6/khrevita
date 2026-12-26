/* 3D textures from mods: textures/<any folders>/<any name>-<texels>_<palette>.png, or -<texels>.png for whatever
 * palette (docs/mods.md). The index is made at the start and when the mods that are on change: the drawing side takes the
 * new one before its next list, and a picture stays where it is in memory for the decoder's sake. A picture is read and decoded on a thread of its own when the
 * game first draws the texture it replaces (the original shows until it is ready), and let go of once the GL renderer
 * has it (render/khr_gl3d.c keeps a bounded number of bytes there). Headless runs decode at once, so that their
 * pictures do not depend on the thread. Our own code. */
#include "mods_int.h"

#include "khr_runtime.h"
#include "../gpu/texdecode.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#else
#include <pthread.h>
#endif

#define MAX_SIDE 1024
#define MAX_TIMES 8 /* a replacement is 1, 2, 4 or 8 times the original's size */

int khr_mods_tex;

/* What two threads read and write: a value put with PUT is seen by GET together with everything written before it. */
#define GET(x) __atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define PUT(x, v) __atomic_store_n(&(x), v, __ATOMIC_RELEASE)

typedef struct Picture {
    uint32_t texels, palette;
    int any; /* whatever palette */
    const ModFile *file;
    int wanted; /* its mod is on */
    int state;  /* below */
    int width, height, alpha; /* the original's, as asked */
    unsigned int last; /* khr_mods_tex_frame when last asked for */
    KhrModPicture made; /* its data: ours to free */
} Picture;
enum { IDLE, ASKED, READY, BAD, TAKEN };
static Picture **pictures; /* every one there ever was, by number; a longer list takes the place of a full one */
static int picture_count, picture_room, threaded;
typedef struct Index {
    int count;
    int n[]; /* in order of the names */
} Index;
static Index *index_now;            /* the drawing side's */
static Index *index_next;  /* put there by the game's thread, taken by the drawing side */
static const char *dump;
int khr_mods_tex_how;
const char *khr_mods_tex_folder;
unsigned int khr_mods_tex_frame;
static int trace; /* KHR_TRACE_MODS: a line for each picture made ready */
static int in_hand; /* bytes of pictures ready or handed out, not yet let go */
/* Pictures ready ahead of their sending, at most; and after how many frames without a question one is not wanted any more
 * (the room was left): neither is what a room of large textures left behind to fill the memory. */
#ifdef __vita__
#define AHEAD (12 << 20)
#else
#define AHEAD (256 << 20)
#endif
#define STALE 120
static int ahead = AHEAD; /* (KHR_MODS_AHEAD_MB: another most, for tests) */

/* --- names and checksums --- */

KhrTexId khr_mods_tex_id(const KhrVramPages *vram, uint32_t param, uint32_t pltt)
{
    static const uint8_t bits[8] = {0, 8, 2, 4, 8, 2, 8, 16};
    const unsigned format = (param >> 26) & 7;
    const uint32_t base = (param & 0xffff) * 8;
    int width, height;
    uint32_t i, size, n = 0;
    uint8_t buffer[512], used[256] = {0};
    KhrTexId id = {0, 0};
    const uint8_t head[4] = {(uint8_t)format, (uint8_t)((param >> 20) & 7), (uint8_t)((param >> 23) & 7),
                             (uint8_t)(format >= 2 && format <= 4 ? (param >> 29) & 1 : 0)};
    khr_tex_size(param, &width, &height);
    size = (uint32_t)(width * height) * bits[format] / 8;
    id.texels = mods_crc(0, head, 4);
    for (i = 0; i < size; i++) {
        const uint8_t v = khr_tex8(vram, base + i);
        buffer[n++] = v;
        switch (format) {
        case 1: used[v & 31] = 1; break;
        case 2: used[v & 3] = used[v >> 2 & 3] = used[v >> 4 & 3] = used[v >> 6] = 1; break;
        case 3: used[v & 15] = used[v >> 4] = 1; break;
        case 4: used[v] = 1; break;
        case 6: used[v & 7] = 1; break;
        }
        if (n == sizeof buffer || i + 1 == size) {
            id.texels = mods_crc(id.texels, buffer, n);
            n = 0;
        }
    }
    if (format == 5) {
        const uint32_t slot1 = 0x20000 + ((base & 0x1ffff) / 2) + ((base >= 0x40000) ? 0x10000 : 0);
        for (i = 0; i < size / 4; i++) {
            const uint32_t texels = khr_tex16(vram, base + i * 4) | (uint32_t)khr_tex16(vram, base + i * 4 + 2) << 16;
            const uint16_t info = khr_tex16(vram, slot1 + i * 2);
            const uint32_t pa = pltt * 16 + (info & 0x3fff) * 4;
            const unsigned mode = info >> 14;
            unsigned mask = 0, k;
            uint8_t b[2];
            mods_put16(b, info);
            id.texels = mods_crc(id.texels, b, 2);
            for (k = 0; k < 32; k += 2)
                mask |= 1u << (texels >> k & 3);
            if (mode == 0)
                mask &= 7;
            else if (mode == 1)
                mask = (mask & 3) | (mask & 4 ? 3 : 0);
            else if (mode == 3)
                mask = (mask & 3) | (mask & 12 ? 3 : 0);
            for (k = 0; k < 4; k++)
                if (mask >> k & 1) {
                    mods_put16(b, khr_pal16(vram, pa + k * 2) & 0x7fff);
                    id.palette = mods_crc(id.palette, b, 2);
                }
        }
    } else if (format != 0 && format != 7) {
        const uint32_t pal = pltt * (format == 2 ? 8 : 16);
        for (i = head[3]; i < 256; i++)
            if (used[i]) {
                uint8_t b[2];
                mods_put16(b, khr_pal16(vram, pal + i * 2) & 0x7fff);
                id.palette = mods_crc(id.palette, b, 2);
            }
    }
    return id;
}

/* Eight hexadecimal digits at s. */
static int number(const char *s, uint32_t *v)
{
    int i;
    *v = 0;
    for (i = 0; i < 8; i++) {
        const int c = s[i], d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0)
            return 0;
        *v = *v << 4 | (uint32_t)d;
    }
    return 1;
}

static int separate(const char *name, const char *at)
{
    return at == name || at[-1] == '-' || at[-1] == '_' || at[-1] == ' ';
}

static int named(const char *path, Picture *p)
{
    const char *slash = strrchr(path, '/'), *name = slash ? slash + 1 : path, *end = strrchr(name, '.');
    if (!end || strcasecmp(end, ".png"))
        return 0;
    if (end - name >= 17 && end[-9] == '_' && separate(name, end - 17) && number(end - 17, &p->texels) && number(end - 8, &p->palette))
        return 1;
    p->any = 1;
    p->palette = 0;
    return end - name >= 8 && separate(name, end - 8) && number(end - 8, &p->texels);
}

static int by_id(const void *a, const void *b)
{
    const Picture *x = pictures[*(const int *)a], *y = pictures[*(const int *)b];
    if (x->texels != y->texels)
        return x->texels < y->texels ? -1 : 1;
    if (x->any != y->any)
        return x->any - y->any;
    if (x->palette != y->palette)
        return x->palette < y->palette ? -1 : 1;
    return mods_by_load(x->file, y->file);
}

static int find(uint32_t texels, uint32_t palette, int any)
{
    const int count = index_now ? index_now->count : 0;
    int lo = 0, hi = count;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        const Picture *p = GET(pictures)[index_now->n[mid]];
        const int less = p->texels != texels ? p->texels < texels : p->any != any ? p->any < any : p->palette < palette;
        if (less)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo < count) {
        const Picture *p = GET(pictures)[index_now->n[lo]];
        if (p->texels == texels && p->any == any && p->palette == palette)
            return index_now->n[lo];
    }
    return -1;
}

/* A decoded picture belongs to whoever changes READY: the drawing side to TAKEN, or the decoder back to ASKED when its mod is
 * off by then. Each frees only what it changed. */
static void let_go(Picture *p)
{
    __sync_fetch_and_sub(&in_hand, p->made.data ? (int)p->made.bytes : 0);
    free((void *)p->made.data);
    p->made.data = NULL;
    PUT(p->state, IDLE);
}

static int take(Picture *p)
{
    return __sync_bool_compare_and_swap(&p->state, READY, TAKEN);
}

int khr_mods_tex_changed(void)
{
    Index *next = GET(index_next);
    int i;
    if (!next || !__sync_bool_compare_and_swap(&index_next, next, NULL))
        return 0;
    /* every picture, not the last index's alone: after two switches between two frames one that is ready may be in neither index */
    for (i = 0; i < GET(picture_count); i++) {
        Picture *p = GET(pictures)[i];
        if (!GET(p->wanted) && (GET(p->state) == TAKEN || take(p)))
            let_go(p);
    }
    free(index_now);
    index_now = next;
    return 1;
}

unsigned int khr_mods_tex_in_hand(void)
{
    return (unsigned int)GET(in_hand);
}

int khr_mods_tex_crowded(void)
{
    return GET(in_hand) > ahead;
}

int khr_mods_tex_find(KhrTexId id)
{
    const int n = find(id.texels, id.palette, 0);
    return n >= 0 ? n : find(id.texels, 0, 1);
}

int khr_mods_tex_has(uint32_t texels)
{
    int i;
    for (i = 0; i < picture_count; i++)
        if (pictures[i]->texels == texels && pictures[i]->wanted)
            return 1;
    return dump != NULL;
}

/* --- decoding --- */

static int stale(const Picture *p)
{
    const unsigned int last = GET(p->last); /* before the count: the other way round one asked for just now could look old */
    return threaded && GET(khr_mods_tex_frame) - last > STALE;
}

static void decode(Picture *p)
{
    const int how = GET(khr_mods_tex_how);
    KhrModPicture made = {0};
    uint8_t *data = NULL;
    uint64_t key = 0;
    const unsigned long long began = trace ? khr_host_counter() : 0;
    int w = 0, h = 0, times, read;
    if (!GET(p->wanted) || stale(p)) { /* switched off, or its room left, since it was asked for */
        PUT(p->state, IDLE);
        return;
    }
    if (how && (key = mods_tex_key(p->file, p->width, p->height, p->alpha, how)) != 0)
        data = mods_tex_load(key, &made);
    read = data != NULL;
    if (!data && (data = mods_png(p->file, &w, &h)) != NULL) {
        times = w / p->width;
        if (w != times * p->width || h != times * p->height || times < 1 || times > MAX_TIMES || (times & (times - 1)) ||
            w > MAX_SIDE || h > MAX_SIDE) {
            mods_log(p->file, "is %d x %d; the original is %d x %d, a replacement 1, 2, 4 or 8 times that and at most %d a side: the original is used",
                     w, h, p->width, p->height, MAX_SIDE);
            free(data);
            data = NULL;
        } else {
            made.w = w;
            made.h = h;
            data = mods_tex_make(&made, data, how, p->alpha, times);
            if (key && times > 1)
                mods_tex_save(key, &made, data);
        }
    }
    if (trace && data)
        mods_log(p->file, "%d x %d, %d sizes, %s, %u KiB, %s in %u ms", made.w, made.h, made.levels,
                 made.form == KHR_TEX_RGBA ? "32 bits" : made.form == KHR_TEX_DXT1 ? "DXT1" : "DXT5", (unsigned)made.bytes / 1024,
                 read ? "read" : "made", (unsigned)((khr_host_counter() - began) * 1000 / khr_host_counter_hz()));
    made.data = data;
    p->made = made;
    __sync_fetch_and_add(&in_hand, data ? (int)made.bytes : 0);
    PUT(p->state, data ? READY : BAD);
    __sync_synchronize(); /* before `wanted` is read: its switching off looks at them the other way round */
    if (!GET(p->wanted) && __sync_bool_compare_and_swap(&p->state, READY, ASKED))
        let_go(p);
}

/* Before the next picture: as long as many are ready and not yet sent, those no one waits for go, and the thread rests. */
static void make_room(void)
{
    while (GET(in_hand) > ahead) {
        const int count = GET(picture_count); /* before the list: the other way round it could be an older, shorter one */
        Picture **list = GET(pictures);
        int i, before = GET(in_hand);
        for (i = 0; i < count; i++)
            if (GET(list[i]->state) == READY && stale(list[i]) && __sync_bool_compare_and_swap(&list[i]->state, READY, ASKED))
                let_go(list[i]);
        if (GET(in_hand) == before)
            khr_host_sleep_ms(10);
    }
}

/* The thread: one picture at a time, asleep when none is asked for. */
#define QUEUE 512
static Picture *queue[QUEUE];
static unsigned int asked, taken;
#ifdef __vita__
static void *wake;
static int decoder(SceSize size, void *arg)
{
    (void)size;
    (void)arg;
    for (;;) {
        while (taken != GET(asked)) { /* the entry is read after `asked`, and before its place is given back */
            Picture *p = queue[taken % QUEUE];
            PUT(taken, taken + 1);
            make_room();
            decode(p);
        }
        khr_host_sem_wait(wake, 0);
    }
    return 0;
}

static int start_thread(void)
{
    SceUID t;
    /* below every other thread: it runs in the time they leave */
    if (!(wake = khr_host_sem(0)))
        return 0;
    t = sceKernelCreateThread("khr mod textures", decoder, 0x10000100 + 30, 128 * 1024, 0, 0, NULL);
    return t >= 0 && sceKernelStartThread(t, 0, NULL) >= 0;
}

static void ask(Picture *p)
{
    queue[asked % QUEUE] = p;
    PUT(asked, asked + 1);
    khr_host_sem_post(wake);
}
#else
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static void *decoder(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&lock);
    for (;;) {
        Picture *p;
        while (taken == asked)
            pthread_cond_wait(&wake, &lock);
        p = queue[taken % QUEUE];
        PUT(taken, taken + 1);
        pthread_mutex_unlock(&lock);
        make_room();
        decode(p);
        pthread_mutex_lock(&lock);
    }
    return NULL;
}

static int start_thread(void)
{
    pthread_t t;
    return pthread_create(&t, NULL, decoder, NULL) == 0;
}

static void ask(Picture *p)
{
    pthread_mutex_lock(&lock);
    queue[asked++ % QUEUE] = p;
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
}
#endif

const KhrModPicture *khr_mods_tex_get(int n, int width, int height, int alpha, int *state)
{
    Picture *p = GET(pictures)[n];
    *state = 0;
    PUT(p->last, khr_mods_tex_frame);
    if (GET(p->state) == IDLE) {
        if (threaded && asked - GET(taken) >= QUEUE)
            return NULL;
        p->width = width;
        p->height = height;
        p->alpha = alpha;
        PUT(p->state, ASKED);
        if (threaded)
            ask(p);
        else
            decode(p);
    }
    if (!take(p)) {
        const int now = GET(p->state); /* looked at once: a switch of mods may make a bad one be tried again */
        if (now == BAD)
            *state = -1;
        if (now != TAKEN)
            return NULL;
    }
    *state = 1;
    return &p->made;
}

void khr_mods_tex_done(int n)
{
    let_go(GET(pictures)[n]);
}

void khr_mods_tex_forget(int n)
{
    Picture *p = GET(pictures)[n];
    if (GET(p->state) == TAKEN)
        let_go(p);
}

/* --- the dump --- */

static void chunk(FILE *f, const char *type, const uint8_t *data, uint32_t size)
{
    uint8_t b[4];
    uint32_t crc = mods_crc(mods_crc(0, type, 4), data, size);
    int i;
    for (i = 0; i < 4; i++)
        b[i] = (uint8_t)(size >> (24 - 8 * i));
    fwrite(b, 1, 4, f);
    fwrite(type, 1, 4, f);
    fwrite(data, 1, size, f);
    for (i = 0; i < 4; i++)
        b[i] = (uint8_t)(crc >> (24 - 8 * i));
    fwrite(b, 1, 4, f);
}

void khr_mods_tex_seen(KhrTexId id, const uint8_t *rgba, int width, int height)
{
    char path[400];
    struct stat st;
    const uint32_t row = (uint32_t)width * 4 + 1, size = row * (uint32_t)height;
    uint8_t head[13] = {0}, *z, *p;
    uint32_t a = 1, b = 0, i, at = 0;
    FILE *f;
    int y;
    if (!dump)
        return;
    snprintf(path, sizeof path, "%s/%08x_%08x.png", dump, (unsigned)id.texels, (unsigned)id.palette);
    if (stat(path, &st) == 0 || !(z = malloc(size + size / 65535 * 5 + 16)))
        return;
    /* the rows, each with its filter byte, in stored (not compressed) blocks */
    p = z;
    *p++ = 0x78;
    *p++ = 1;
    for (y = 0; y < height; y++) {
        const uint8_t *in = rgba + y * width * 4;
        for (i = 0; i < row; i++, at++) {
            const uint8_t v = i ? in[i - 1] : 0;
            if (at % 65535 == 0) {
                const uint32_t n = size - at < 65535 ? size - at : 65535;
                *p++ = size - at <= 65535;
                mods_put16(p, n);
                mods_put16(p + 2, ~n);
                p += 4;
            }
            *p++ = v;
            a = (a + v) % 65521;
            b = (b + a) % 65521;
        }
    }
    *p++ = (uint8_t)(b >> 8);
    *p++ = (uint8_t)b;
    *p++ = (uint8_t)(a >> 8);
    *p++ = (uint8_t)a;
    if ((f = fopen(path, "wb")) != NULL) {
        for (i = 0; i < 4; i++) {
            head[i] = (uint8_t)((uint32_t)width >> (24 - 8 * i));
            head[4 + i] = (uint8_t)((uint32_t)height >> (24 - 8 * i));
        }
        head[8] = 8;
        head[9] = 6;
        fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
        chunk(f, "IHDR", head, 13);
        chunk(f, "IDAT", z, (uint32_t)(p - z));
        chunk(f, "IEND", head, 0);
        fclose(f);
    }
    free(z);
}

/* A mod's pictures join the list, the first time it is on. */
static void add_mod(Mod *m)
{
    int i;
    for (i = 0; i < m->file_count; i++) {
        const char *in = mods_in(&m->files[i], "textures");
        Picture *p;
        if (!in)
            continue;
        if (!(p = calloc(1, sizeof *p)))
            return;
        if (!named(in, p)) {
            mods_log(&m->files[i], "a texture's name ends in its number (...-1a2b3c4d_5e6f7a8b.png): not used");
            free(p);
            continue;
        }
        p->file = &m->files[i];
        if (picture_count == picture_room) {
            const int room = picture_room ? picture_room * 2 : 64;
            Picture **grown = calloc((size_t)room, sizeof *grown);
            if (!grown) {
                free(p);
                return;
            }
            if (picture_count)
                memcpy(grown, pictures, (size_t)picture_count * sizeof *grown);
            PUT(pictures, grown); /* (the old list is not freed: the drawing side may be reading it) */
            picture_room = room;
        }
        pictures[picture_count] = p;
        PUT(picture_count, picture_count + 1);
    }
}

void mods_tex_update(void)
{
    const char *render = getenv("KHR_RENDER3D");
    static int started;
    Index *next, *old;
    int i, k, n = 0;
    if (!started) {
        dump = getenv("KHR_TEX_DUMP");
        trace = getenv("KHR_TRACE_MODS") && atoi(getenv("KHR_TRACE_MODS"));
        if (dump && !*dump)
            dump = NULL;
        if (getenv("KHR_MODS_AHEAD_MB") && atoi(getenv("KHR_MODS_AHEAD_MB")) > 0 && atoi(getenv("KHR_MODS_AHEAD_MB")) < 1024)
            ahead = atoi(getenv("KHR_MODS_AHEAD_MB")) << 20;
        PUT(khr_mods_tex, dump != NULL);
        mods_tex_cache(getenv("KHR_MODS_CACHE") ? getenv("KHR_MODS_CACHE") : khr_mods_tex_folder);
    }
    started = 1;
    for (i = 0; i < mods_count; i++) {
        Mod *m = mods_list[i];
        if (mods_used(m) && (m->kinds & MODS_TEXTURES & ~m->listed)) {
            m->listed |= MODS_TEXTURES;
            add_mod(m);
        }
    }
    if (!picture_count || !(next = malloc(sizeof *next + (size_t)picture_count * sizeof next->n[0])))
        return;
    for (i = 0; i < picture_count; i++) {
        const int wanted = mods_used(pictures[i]->file->mod);
        if (wanted && !pictures[i]->wanted) /* what could not be read before is tried once more */
            __sync_bool_compare_and_swap(&pictures[i]->state, BAD, IDLE);
        PUT(pictures[i]->wanted, wanted);
        if (wanted)
            next->n[n++] = i;
    }
    qsort(next->n, (size_t)n, sizeof next->n[0], by_id);
    for (i = k = 0; i < n; i++) { /* of the same texture's the last stays */
        const Picture *p = k ? pictures[next->n[k - 1]] : NULL, *q = pictures[next->n[i]];
        if (p && p->texels == q->texels && p->any == q->any && p->palette == q->palette) {
            mods_log(q->file, "is used instead of [%s]'s", p->file->mod->folder);
            k--;
        }
        next->n[k++] = next->n[i];
    }
    next->count = k;
    if (!khr_mods_tex || !threaded)
        threaded = mods_threads() && start_thread();
    fprintf(stderr, "khrevita: mods: %d textures\n", next->count);
    if (render && (!strcmp(render, "soft") || !strcmp(render, "check")))
        fprintf(stderr, "khrevita: mods: the software 3D (KHR_RENDER3D=%s) draws the game's own textures, not the mods'\n", render);
    __sync_synchronize();
    do
        old = GET(index_next);
    while (!__sync_bool_compare_and_swap(&index_next, old, next));
    free(old); /* one the drawing side never took */
    PUT(khr_mods_tex, 1); /* from now on: what was replaced must be looked up to be put back */
}
