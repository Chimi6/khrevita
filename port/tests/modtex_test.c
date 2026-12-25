/* Tests of the mods' 3D textures from the file to the GPU: the decoder on its own thread (mods/khr_mods_tex.c) and the renderer that asks for
 * them (render/khr_gl3d.c), with more pictures than there is room for. A made-up pack, no game data. The host's way to
 * send a picture (khr_gl3d_mod_texture, the Vita's) is the test's own: it notes what each GL texture was given. Every case runs in a
 * process of its own, since the mods' state lasts as long as the program. Usage: modtex_test <scratch folder>. */
#include "../mods/mods_int.h"
#include "../render/khr_gl3d.h"
#include "../render/khr_render3d.h"

#include <GLES2/gl2.h>
#include <dirent.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* --- what the port would give --- */

int khr_headless(void) { return 1; }
unsigned long khr_frame_number(void) { return 0; }
unsigned long long khr_host_counter(void) { return 0; }
unsigned long long khr_host_counter_hz(void) { return 1; }
void khr_host_sleep_ms(unsigned int ms) { usleep(ms * 1000); }
int khr_setting_int(const char *key, int otherwise) { (void)key; return otherwise; }
void khr_setting_set_int(const char *key, int value) { (void)key, (void)value; }
const char *khr_setting(const char *key, const char *otherwise) { (void)key; return otherwise; }
int khr_host_geometry_thread(void (*fn)(void));
void *khr_host_sem(int initial);
void khr_host_sem_post(void *sem);
int khr_host_sem_wait(void *sem, unsigned int timeout_us);
int khr_host_geometry_thread(void (*fn)(void)) { (void)fn; return 0; }
void *khr_host_sem(int initial) { (void)initial; return NULL; }
void khr_host_sem_post(void *sem) { (void)sem; }
int khr_host_sem_wait(void *sem, unsigned int timeout_us) { (void)sem, (void)timeout_us; return 0; }

static unsigned int rom_read(void *dst, unsigned int at, unsigned int size)
{
    (void)at;
    memset(dst, 0, size);
    return size;
}

/* --- the pack --- */

#define SIDE 64    /* a texture's */
#define TIMES 4    /* a picture's: 256 x 256, 341 KiB with its smaller sizes, 85 without the largest */
#define PICTURES 48
static char root[300];
static uint8_t slots[4][0x20000], io[0x2000];
static KhrVramPages vram;

static uint32_t param(int n) /* TEXIMAGE_PARAM of the n-th: colours as they are (format 7) */
{
    return (uint32_t)(n * SIDE * SIDE * 2 / 8) | 3u << 20 | 3u << 23 | 7u << 26;
}

static void chunk(FILE *f, const char *type, const uint8_t *data, uint32_t size)
{
    const uint32_t crc = mods_crc(mods_crc(0, type, 4), data, size);
    const uint8_t head[4] = {(uint8_t)(size >> 24), (uint8_t)(size >> 16), (uint8_t)(size >> 8), (uint8_t)size};
    const uint8_t tail[4] = {(uint8_t)(crc >> 24), (uint8_t)(crc >> 16), (uint8_t)(crc >> 8), (uint8_t)crc};
    fwrite(head, 1, 4, f), fwrite(type, 1, 4, f), fwrite(data, 1, size, f), fwrite(tail, 1, 4, f);
}

/* The n-th picture, of one colour, which tells it from the others; its rows in blocks that are not compressed. */
#define RED 100
static void picture(const char *path, int n_th)
{
    enum { S = SIDE * TIMES, ROW = S * 4 + 1 };
    static uint8_t z[ROW * S + S * 5 + 16];
    const uint8_t head[13] = {0, 0, S >> 8, S & 255, 0, 0, S >> 8, S & 255, 8, 6, 0, 0, 0};
    uint32_t a = 1, b = 0, n = 0;
    int x, y;
    FILE *f = fopen(path, "wb");
    if (!f) {
        perror(path);
        _exit(3);
    }
    z[n++] = 0x78, z[n++] = 1;
    for (y = 0; y < S; y++) {
        z[n++] = y == S - 1;
        mods_put16(z + n, ROW), mods_put16(z + n + 2, ~(uint32_t)ROW), n += 4;
        for (x = 0; x < ROW; x++) {
            const uint8_t v = !x ? 0 : x % 4 == 1 ? (uint8_t)(RED + n_th) : 0xff;
            z[n++] = v;
            a = (a + v) % 65521;
            b = (b + a) % 65521;
        }
    }
    z[n++] = (uint8_t)(b >> 8), z[n++] = (uint8_t)b, z[n++] = (uint8_t)(a >> 8), z[n++] = (uint8_t)a;
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    chunk(f, "IHDR", head, 13), chunk(f, "IDAT", z, n), chunk(f, "IEND", z, 0);
    fclose(f);
}

static void empty(const char *path)
{
    const struct dirent *e;
    DIR *d = opendir(path);
    while (d && (e = readdir(d)) != NULL) {
        char p[900];
        struct stat st;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        snprintf(p, sizeof p, "%s/%s", path, e->d_name);
        if (lstat(p, &st) == 0 && S_ISDIR(st.st_mode)) {
            empty(p);
            rmdir(p);
        } else {
            unlink(p);
        }
    }
    if (d)
        closedir(d);
}

/* --- the GPU's side --- */

static int failed_here;
#define CHECK(c) ((c) ? (void)0 : (void)(failed_here++, printf("  line %d: %s\n", __LINE__, #c)))
static uint8_t given[4096]; /* the red of the picture each GL texture was given last */
static int sent, wrong, fail_smaller; /* pictures taken; ones that make no sense; the smaller ones find no memory */

static int host_texture(const void *data, unsigned int bytes, int form, int w, int h, int levels)
{
    unsigned int want = 0;
    GLint name = 0;
    int k;
    for (k = 0; k < levels; k++)
        want += (unsigned int)khr_mods_tex_level_bytes(form, w >> k, h >> k);
    if (levels < 1 || w <= SIDE || h != w || bytes != want || ((const uint8_t *)data)[0] < RED || ((const uint8_t *)data)[bytes - 1] != 0xff) {
        wrong++;
        return 0;
    }
    if (fail_smaller && w < SIDE * TIMES)
        return 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &name);
    given[name & 4095] = ((const uint8_t *)data)[0];
    sent++;
    return 1;
}

/* `count` pictures of the screen, each drawn with the textures `first` to `last`; between two a millisecond for the decoder. */
static int drawn;
static void draw(int first, int last, int count)
{
    static KhrG3dVertex v[PICTURES * 3];
    static KhrG3dPolygon p[PICTURES];
    static uint32_t serial;
    KhrG3dList list;
    int i, k;
    memset(&list, 0, sizeof list);
    list.widen = 1;
    list.polys = p;
    list.verts = v;
    for (i = first; i <= last; i++) {
        KhrG3dPolygon *q = &p[list.npolys++];
        memset(q, 0, sizeof *q);
        q->attr = 0x1f00c0;
        q->tex = param(i);
        q->first = list.nverts;
        q->count = 3;
        for (k = 0; k < 3; k++) {
            const KhrG3dVertex one = {k == 1 ? 8.0f : 0, k == 2 ? 8.0f : 0, 0, 1, 63, 63, 63, 0, 0, 1};
            v[list.nverts++] = one;
        }
    }
    while (count-- > 0) {
        list.serial = ++serial;
        khr_gl3d_prepare(&list, io, &vram);
        drawn = khr_gl3d_draw(&list, io, &vram, 1, NULL);
        usleep(1000);
    }
}

/* How many of the textures `first` to `last` have their mod's picture, after one more of the screen with them: GL says so, a mod's is smoothed, an original is not. */
static int shown(int first, int last)
{
    GLint name, filter;
    int n = 0;
    draw(first, last, 1);
    for (name = 1; name < 4096; name++)
        if (glIsTexture((GLuint)name)) {
            glBindTexture(GL_TEXTURE_2D, (GLuint)name);
            glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &filter);
            n += given[name] >= RED + first && given[name] <= RED + last &&
                 (filter == GL_LINEAR_MIPMAP_NEAREST || filter == GL_LINEAR_MIPMAP_LINEAR || filter == GL_NEAREST_MIPMAP_NEAREST);
        }
    return n;
}

/* Draws `first` to `last` until `want` of them or more have their picture (0: until none has, and nothing is in hand); how many have,
 * -1: something stays in hand.
 * Only what stands still ends it: nothing has changed for 20 seconds and 3,000 pictures (one without room is asked for again after
 * 960 at the latest). A busy computer makes it longer, not wrong. */
static int until(int first, int last, int want)
{
    time_t since = time(NULL);
    int n, before = -1, sent_before = -1, drawn_since = 0;
    for (;;) {
        n = shown(first, last);
        if (want ? n >= want : !n && !khr_mods_tex_in_hand())
            return n;
        if (n != before || sent != sent_before) {
            before = n, sent_before = sent;
            since = time(NULL), drawn_since = 0;
        }
        if (drawn_since > 3000 && time(NULL) - since > 20)
            return want || n ? n : -1;
        draw(first, last, 20);
        drawn_since += 21;
    }
}

static int start(const char *room, const char *ahead)
{
    int i, k;
    char path[600];
    memset(io, 0, sizeof io);
    io[0x60] = 1;
    for (i = 0; i < PICTURES; i++) {
        uint8_t *t = slots[0] + i * SIDE * SIDE * 2;
        for (k = 0; k < SIDE * SIDE; k++)
            mods_put16(t + k * 2, 0x8000u | (uint32_t)(i + 1));
    }
    for (i = 0; i < 32; i++)
        vram.page[KHR_AREA_TEX][i] = slots[0] + (uint32_t)i * KHR_VRAM_PAGE;
    for (i = 0; i < PICTURES; i++) {
        const KhrTexId id = khr_mods_tex_id(&vram, param(i), 0);
        snprintf(path, sizeof path, "%s/%c", root, 'A' + i % 2);
        mkdir(path, 0777);
        strcat(path, "/textures");
        mkdir(path, 0777);
        snprintf(path + strlen(path), 40, "/%08x_%08x.png", (unsigned)id.texels, (unsigned)id.palette);
        picture(path, i);
    }
    setenv("KHR_MODS", root, 1);
    setenv("KHR_MODS_THREADS", "1", 1);
    setenv("KHR_MOD_TEXTURES", "smooth", 1);
    setenv("KHR_MODS_TEX_MB", room, 1);
    setenv("KHR_MODS_AHEAD_MB", ahead, 1);
    khr_gl3d_mod_texture = host_texture;
    khr_mods_start(rom_read, 0x4000);
    if (!khr_gl_offscreen_current())
        return 0;
    draw(0, 0, 1);
    return drawn;
}

/* --- the cases --- */

/* 40 pictures of 341 KiB where 4 MiB may be used, and the decoder rests at 1 MiB: they all fit once each is smaller. */
static void all_smaller(void)
{
    const int n = until(0, 39, 40);
    printf("  %d of 40 shown, %d sent\n", n, sent);
    CHECK(n == 40 && !wrong);
}

/* So many that not all fit even so; then a room with others, which must not wait for what the first room left behind. */
static void next_room(void)
{
    int n = until(0, 39, 6);
    CHECK(n >= 6);
    draw(0, 39, 300); /* the decoder rests on account of those without room */
    n = until(40, 47, 8);
    printf("  %d of 8 shown\n", n);
    CHECK(n == 8 && !wrong);
}

/* No memory for any smaller one: what is shown stays, and nothing is ever sent without its last size. */
static void no_memory(void)
{
    fail_smaller = 1;
    CHECK(until(0, 39, 1) > 0);
    draw(0, 39, 3000);
    printf("  %d shown, %d sent, %d wrong\n", shown(0, 39), sent, wrong);
    CHECK(!wrong);
    CHECK(shown(0, 39) > 0);
    fail_smaller = 0;
}

/* The two mods switched by the game's thread while pictures are read, wait or are sent. */
static int switching = 1;
static void *game(void *arg)
{
    unsigned int seed = 7;
    (void)arg;
    while (__atomic_load_n(&switching, __ATOMIC_ACQUIRE)) {
        khr_mods_look();
        khr_mods_toggle((int)(rand_r(&seed) >> 8) & 1);
        khr_mods_apply();
        usleep(rand_r(&seed) % 30000);
    }
    return NULL;
}

static void switched(void)
{
    pthread_t t;
    int i;
    CHECK(khr_mods_count() == 2);
    CHECK(pthread_create(&t, NULL, game, NULL) == 0);
    for (i = 0; i < 150; i++)
        draw(i / 10 % 3 * 10, i / 10 % 3 * 10 + 19, 20);
    __atomic_store_n(&switching, 0, __ATOMIC_RELEASE);
    pthread_join(t, NULL);
    CHECK(!wrong);
    for (i = 0; i < 2; i++)
        if (khr_mods_on(i))
            khr_mods_toggle(i);
    khr_mods_apply();
    CHECK(until(0, 47, 0) == 0);
    for (i = 0; i < 2; i++)
        khr_mods_toggle(i);
    khr_mods_apply();
    i = until(0, 39, 40);
    printf("  %d of 40 shown once both are on again\n", i);
    CHECK(i == 40 && !wrong);
}

/* Two switches between which the textures are not drawn (another room): they are looked up again all the same. */
static void switched_unseen(void)
{
    int i, n;
    CHECK(until(0, 9, 10) == 10);
    for (i = 0; i < 2; i++) {
        khr_mods_toggle(i);
        khr_mods_apply();
        draw(20, 21, 2);
    }
    n = shown(0, 9);
    printf("  %d of 10 left with both mods off\n", n);
    CHECK(n == 0);
    for (i = 0; i < 2; i++) {
        khr_mods_toggle(i);
        khr_mods_apply();
        draw(20, 21, 2);
    }
    CHECK(until(0, 9, 10) == 10 && !wrong);
}

static int run(const char *name, void (*test)(void), const char *room, const char *ahead)
{
    char log[400];
    int status;
    pid_t child;
    empty(root);
    fflush(stdout);
    child = fork();
    if (child == 0) {
        snprintf(log, sizeof log, "%s/../%s.log", root, name);
        if (!freopen(log, "w", stderr))
            _exit(3);
        alarm(600);
        if (!start(room, ahead)) {
            printf("  no GL ES 2 here: not tried\n");
            fflush(stdout);
            _exit(0);
        }
        test();
        fflush(NULL);
        _exit(failed_here ? 1 : 0);
    }
    if (child < 0 || waitpid(child, &status, 0) != child)
        return 1;
    if (WIFSIGNALED(status))
        printf("  stopped by signal %d\n", WTERMSIG(status));
    return !WIFEXITED(status) || WEXITSTATUS(status) != 0;
}

int main(int argc, char **argv)
{
    static const struct {
        const char *name;
        void (*test)(void);
        const char *room, *ahead; /* MiB in GL, MiB ready */
    } tests[] = {{"all_smaller", all_smaller, "4", "1"}, {"next_room", next_room, "1", "1"}, {"no_memory", no_memory, "4", "64"}, {"switched", switched, "4", "1"}, {"switched_unseen", switched_unseen, "4", "1"}};
    char scratch[256];
    int i, bad = 0;
    snprintf(scratch, sizeof scratch, "%s/modtex_test_files", argc > 1 ? argv[1] : ".");
    mkdir(scratch, 0777);
    snprintf(root, sizeof root, "%s/mods", scratch);
    mkdir(root, 0777);
    for (i = 0; i < (int)(sizeof tests / sizeof *tests); i++) {
        const int f = run(tests[i].name, tests[i].test, tests[i].room, tests[i].ahead);
        printf("%s %s\n", f ? "FAIL" : "ok  ", tests[i].name);
        bad += f;
    }
    empty(root);
    return bad != 0;
}
