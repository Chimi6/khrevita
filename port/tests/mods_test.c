/* Tests of port/mods: a small made-up card (its own file table, a container, compressed files, a sound archive's
 * names) and mods folders written for each case, good and bad. Every case runs in a process of its own, since the
 * mods' state lasts as long as the program. No game data. Usage: mods_test <scratch folder>. */
#include "../mods/mods_int.h"

#include <dirent.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* --- what the port would give --- */

static const char *off_mod; /* turned off in the settings */
int khr_headless(void) { return 1; }
unsigned long khr_frame_number(void) { return 0; }
unsigned long long khr_host_counter(void) { return 0; }
unsigned long long khr_host_counter_hz(void) { return 1; }
void khr_host_sleep_ms(unsigned int ms) { (void)ms; }
static char saved[100];
int khr_setting_int(const char *key, int otherwise)
{
    return off_mod && !strncmp(key, "mod:", 4) && !strcmp(key + 4, off_mod) ? 0 : otherwise;
}
void khr_setting_set_int(const char *key, int value) { snprintf(saved, sizeof saved, "%s=%d", key, value); }

/* --- the card --- */

static uint8_t rom[0x40000];
static uint32_t rom_end = 0x4000;
static unsigned int rom_read(void *dst, unsigned int at, unsigned int size)
{
    memset(dst, 0xff, size);
    if (at < sizeof rom)
        memcpy(dst, rom + at, at + size <= sizeof rom ? size : sizeof rom - at);
    return size;
}
static unsigned int card_read(void *dst, unsigned int at, unsigned int size) /* as khr_card_read */
{
    if (khr_mods_rom && khr_mods_rom_read(dst, at, size))
        return size;
    return rom_read(dst, at, size);
}

enum { FAT = 0x200, FNT = 0x400, FILES = 4 }; /* a/pack.p2, a/z.z, b/plain, sd/sound_data.sdat */
static uint8_t plain[300], unpacked[100], raw_entry[64], btx[0x40], list[64];
static uint32_t list_size;

static uint32_t add(int id, const uint8_t *data, uint32_t size)
{
    const uint32_t at = rom_end;
    memcpy(rom + at, data, size);
    mods_put32(rom + FAT + id * 8, at);
    mods_put32(rom + FAT + id * 8 + 4, at + size);
    rom_end = (rom_end + size + 0x1ff) & ~0x1ffu;
    return at;
}

/* plain bytes as an LZ stream, with one repeat of 16 at the start when the data has it */
static uint32_t lz(const uint8_t *in, uint32_t n, uint8_t *out)
{
    uint32_t o = 4, i;
    mods_put32(out, 0x10 | n << 8);
    for (i = 0; i < n; i++) {
        if (i % 8 == 0)
            out[o++] = 0;
        out[o++] = in[i];
    }
    return o;
}

static uint32_t list_text(uint8_t *out, const char *const *texts, int n)
{
    uint32_t at = 8;
    int i;
    mods_put32(out, 8);
    mods_put32(out + 4, (uint32_t)n);
    for (i = 0; i < n; i++) {
        const uint32_t len = (uint32_t)strlen(texts[i]);
        uint32_t k;
        mods_put32(out + at, len * 2 + 6);
        for (k = 0; k <= len; k++)
            mods_put16(out + at + 4 + k * 2, (uint8_t)texts[i][k]);
        at += len * 2 + 6;
    }
    return at;
}

static void make_card(void)
{
    static const char *const texts[] = {"One", "Second\ntext", "3"};
    static const uint8_t fnt[] = {
        /* root: 3 folders; a (files 0-1), b (2), sd (3) */
        32, 0, 0, 0, 0, 0, 4, 0,   45, 0, 0, 0, 0, 0, 0, 0xf0,   57, 0, 0, 0, 2, 0, 0, 0xf0,   64, 0, 0, 0, 3, 0, 0, 0xf0,
        /* 32 */ 0x81, 'a', 1, 0xf0, 0x81, 'b', 2, 0xf0, 0x82, 's', 'd', 3, 0xf0, /* the 0 below */
        /* 45: filled in */
    };
    uint8_t table[128] = {0}, pack[0x800] = {0}, sdat[0x140] = {0}, z[256];
    uint32_t i, at, n;
    for (i = 0; i < sizeof plain; i++)
        plain[i] = (uint8_t)(i * 7);
    for (i = 0; i < sizeof unpacked; i++)
        unpacked[i] = (uint8_t)(200 - i);
    for (i = 0; i < sizeof raw_entry; i++)
        raw_entry[i] = (uint8_t)(i + 1);
    memcpy(btx, "BTX0\xff\xfe\1\0", 8);
    mods_put32(btx + 8, sizeof btx);
    mods_put16(btx + 12, 16);
    mods_put16(btx + 14, 1);
    list_size = list_text(list, texts, 3);
    /* names */
    memcpy(table, fnt, sizeof fnt);
    mods_put32(table + 8, 46);
    memcpy(table + 46, "\7pack.p2\3z.z\0", 13);
    mods_put32(table + 16, 59);
    memcpy(table + 59, "\5plain\0", 7);
    mods_put32(table + 24, 66);
    memcpy(table + 66, "\17sound_data.sdat\0", 17);
    memcpy(rom + FNT, table, 90);
    mods_put32(rom + 0x40, FNT);
    mods_put32(rom + 0x44, 83);
    mods_put32(rom + 0x48, FAT);
    mods_put32(rom + 0x4c, FILES * 8);
    /* the container: 0 a compressed list of texts, 1 plain bytes, 2 a texture file */
    memcpy(pack, "P2\3\0", 4);
    mods_put32(pack + 12, 0x200);
    n = lz(list, list_size, z);
    memcpy(pack + 0x200, z, n);
    mods_put32(pack + 0x18, n | 0x80000000u);
    mods_put16(pack + 0x12, 1);
    memcpy(pack + 0x400, raw_entry, sizeof raw_entry);
    mods_put32(pack + 0x1c, sizeof raw_entry);
    mods_put16(pack + 0x14, 2);
    memcpy(pack + 0x600, btx, sizeof btx);
    mods_put32(pack + 0x20, sizeof btx);
    add(0, pack, 0x640);
    n = lz(unpacked, sizeof unpacked, z);
    add(1, z, n);
    add(2, plain, sizeof plain);
    /* a sound archive with names only: seq "tune", seqarc "BOX" with "click" */
    memcpy(sdat, "SDAT", 4);
    mods_put32(sdat + 0x10, 0x40);
    mods_put32(sdat + 0x14, 0x100);
    at = 0x40;
    memcpy(sdat + at, "SYMB", 4);
    mods_put32(sdat + at + 8, 0x40);
    mods_put32(sdat + at + 0xc, 0x50);
    mods_put32(sdat + at + 0x24, 0x70);
    mods_put32(sdat + at + 0x40, 1), mods_put32(sdat + at + 0x44, 0x80), memcpy(sdat + at + 0x80, "tune", 5);
    mods_put32(sdat + at + 0x50, 1), mods_put32(sdat + at + 0x54, 0x88), mods_put32(sdat + at + 0x58, 0x60);
    memcpy(sdat + at + 0x88, "BOX", 4);
    mods_put32(sdat + at + 0x60, 1), mods_put32(sdat + at + 0x64, 0x90), memcpy(sdat + at + 0x90, "click", 6);
    add(3, sdat, sizeof sdat);
}

/* the game's way to a file and to a container's entry */
static uint32_t file_at(int id, uint32_t *size)
{
    uint8_t e[8];
    card_read(e, FAT + (unsigned)id * 8, 8);
    *size = mods_u32(e + 4) - mods_u32(e);
    return mods_u32(e);
}

static uint8_t *file(int id, uint32_t *size)
{
    const uint32_t at = file_at(id, size);
    uint8_t *d = malloc(*size + 1);
    card_read(d, at, *size);
    return d;
}

static uint8_t *entry(int id, int n, uint32_t *size) /* decoded */
{
    uint32_t whole, len;
    uint8_t *d = file(id, &whole), *part, *out;
    const uint32_t count = mods_u16(d + 2) & 0x1ff;
    const uint32_t word = mods_u32(d + 0x10 + (count + 1) / 2 * 4 + (uint32_t)n * 4);
    const uint32_t at = mods_u32(d + 12) + (mods_u16(d + 0x10 + n * 2) << 9);
    len = word & 0x7fffffff;
    part = malloc(len + 1);
    if (at + len > whole)
        return NULL;
    /* in pieces of 512 and odd ones, as the loader reads */
    for (uint32_t k = 0, step = 512; k < len; k += step, step = step == 512 ? 77 : 512) {
        if (step > len - k)
            step = len - k;
        card_read(part + k, mods_u32(rom) * 0 + file_at(id, &whole) + at + k, step);
        if (step < 77 && k + step >= len)
            break;
    }
    free(d);
    if (!(word >> 31)) {
        *size = len;
        return part;
    }
    const long made = mods_lz(part, len, NULL, 0xffffffff);
    if (made <= 0)
        return NULL;
    out = malloc((size_t)made + 1);
    mods_lz(part, len, out, (uint32_t)made);
    *size = (uint32_t)made;
    return out;
}

/* --- the mods folder --- */

static char root[300];

static void put_file(const char *path, const void *data, size_t size)
{
    char p[700], *s;
    FILE *f;
    snprintf(p, sizeof p, "%s/%s", root, path);
    for (s = p + strlen(root) + 1; (s = strchr(s, '/')) != NULL; s++) {
        *s = 0;
        mkdir(p, 0777);
        *s = '/';
    }
    f = fopen(p, "wb");
    if (!f || fwrite(data, 1, size, f) != size) {
        perror(p);
        _exit(3);
    }
    fclose(f);
}
#define put_text(path, text) put_file(path, text, strlen(text))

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

static int failed_here;
#define CHECK(c) ((c) ? (void)0 : (void)(failed_here++, printf("  line %d: %s\n", __LINE__, #c)))

static void begin(void)
{
    khr_mods_start(rom_read, sizeof rom);
    khr_mods_tex_changed(); /* as the drawing side does before each list */
}

static int is_original(int id, const uint8_t *want, uint32_t size)
{
    uint32_t n;
    uint8_t *d = file(id, &n);
    return n == size && !memcmp(d, want, size);
}

/* --- the cases --- */

static void no_mods(void)
{
    begin();
    CHECK(!khr_mods_rom && !khr_mods_tex && !khr_mods_sound && khr_mods_count() == 0 && !khr_mods_restart());
    CHECK(is_original(2, plain, sizeof plain));
}

static void whole_file(void)
{
    uint8_t big[5000];
    uint32_t n;
    uint8_t *d;
    memset(big, 0x5a, sizeof big);
    big[4999] = 1;
    put_file("Big/files/b/plain", big, sizeof big);
    put_file("Big/files/A/Z.z", big, sizeof big); /* any case */
    begin();
    CHECK(khr_mods_rom);
    CHECK(is_original(2, big, sizeof big));
    d = file(1, &n);
    CHECK(mods_lz(d, n, NULL, 0xffffffff) == 5000);
}

static void entries(void)
{
    uint8_t big[3000], small[70];
    uint32_t n;
    uint8_t *d;
    memset(big, 9, sizeof big);
    memcpy(big, btx, 16);
    mods_put32(big + 8, sizeof big);
    memset(small, 3, sizeof small);
    put_file("E/files/a/pack.p2#2.nsbtx", big, sizeof big);
    put_file("E/files/a/pack.p2#1", small, sizeof small);
    begin();
    d = entry(0, 2, &n);
    CHECK(d && n == sizeof big && !memcmp(d, big, n));
    d = entry(0, 1, &n);
    CHECK(d && n == sizeof small && !memcmp(d, small, n));
    d = entry(0, 0, &n);
    CHECK(d && n == list_size && !memcmp(d, list, n));
    CHECK(is_original(2, plain, sizeof plain));
}

static void conflict(void)
{
    uint8_t a[300], b[300], c[300];
    memset(a, 1, 300), memset(b, 2, 300), memset(c, 3, 300);
    put_text("A/mod.ini", "name = First\norder = 10\n");
    put_file("A/files/b/plain", a, 300);
    put_text("B/mod.ini", "name = Second\norder = 5\n");
    put_file("B/files/b/plain", b, 300);
    put_file("C/files/b/plain", c, 300);
    begin();
    CHECK(khr_mods_count() == 3);
    CHECK(!strcmp(khr_mods_name(2), "First")); /* the highest order comes last and wins */
    CHECK(is_original(2, a, 300));
}

static void conflict_same_order(void)
{
    uint8_t a[300], b[300];
    memset(a, 1, 300), memset(b, 2, 300);
    put_file("a/files/b/plain", a, 300);
    put_file("B/files/b/plain", b, 300);
    begin();
    CHECK(is_original(2, b, 300)); /* by name: the later wins */
}

static void turned_off(void)
{
    uint8_t a[300];
    memset(a, 1, 300);
    put_file("A/files/b/plain", a, 300);
    off_mod = "A";
    begin();
    CHECK(khr_mods_count() == 1 && !khr_mods_on(0) && !khr_mods_when(0));
    CHECK(is_original(2, plain, sizeof plain));
    khr_mods_toggle(0);
    CHECK(khr_mods_on(0) && khr_mods_when(0) && !strcmp(saved, "mod:A=1"));
    khr_mods_toggle(0);
    CHECK(!khr_mods_when(0) && !strcmp(saved, "mod:A=0"));
}

static void broken_manifest(void)
{
    uint8_t junk[900], a[300];
    memset(a, 1, 300);
    memset(junk, 0xee, sizeof junk);
    put_file("A/mod.ini", junk, sizeof junk);
    put_file("A/files/b/plain", a, 300);
    put_text("B/mod.ini", "\xef\xbb\xbfname=\norder = 12x\nno equals\n=\n[section]\nauthor = \x01\x02\n");
    put_text("C/mod.ini", "");
    begin();
    CHECK(khr_mods_count() == 3 && !strcmp(khr_mods_name(0), "A") && !strcmp(khr_mods_name(1), "B"));
    CHECK(is_original(2, a, 300));
}

static void wrong_sizes(void)
{
    static uint8_t huge[1024 * 1024 + 400];
    uint32_t n;
    uint8_t *d;
    put_file("A/files/b/plain", huge, sizeof huge); /* too large */
    put_file("A/files/a/z.z", "", 0);               /* empty */
    put_file("A/files/a/pack.p2#1", huge, 10);      /* shorter, and of no known format */
    put_file("A/files/a/pack.p2#2", btx, 20);       /* cut short: its header says more */
    begin();
    CHECK(is_original(2, plain, sizeof plain));
    d = entry(0, 1, &n);
    CHECK(d && n == sizeof raw_entry && !memcmp(d, raw_entry, n));
    d = entry(0, 2, &n);
    CHECK(d && n == sizeof btx && !memcmp(d, btx, n));
    d = file(1, &n);
    CHECK(mods_lz(d, n, NULL, 0xffffffff) == sizeof unpacked);
}

static void wrong_kind(void)
{
    uint8_t other[0x60] = "BMD0", bad[0x640];
    uint32_t n, whole;
    uint8_t *d;
    memset(bad, 0xff, sizeof bad);
    memcpy(bad, "P2\3\0", 4);
    put_file("A/files/a/pack.p2", bad, sizeof bad); /* a container whose table points outside it */
    put_file("A/files/a/pack.p2#2", other, sizeof other);
    begin();
    d = entry(0, 2, &n);
    CHECK(d && n == sizeof btx && !memcmp(d, btx, n));
    d = file(0, &whole);
    CHECK(whole == 0x640 && d[0x18] != 0xff);
}

static void missing(void)
{
    put_text("A/files/a/nothing.bin", "x");
    put_text("A/files/a/pack.p2#7", "x");
    put_text("A/files/a/pack.p2#x", "x");
    put_text("A/files/b/plain#0", "x");
    put_text("A/text/a/none.txt", "0 = x\n");
    put_text("A/text/a/pack.p2#0.doc", "0 = x\n");
    put_text("A/graphics/a/pack.p2#0/1.png", "x");
    put_text("A/other/file", "x");
    put_text("A/sounds/seq/none.wav", "x");
    put_text("A/textures/noname.png", "x");
    begin();
    CHECK(!khr_mods_tex && !khr_mods_sound);
    CHECK(is_original(2, plain, sizeof plain));
}

static void outside(void)
{
    char to[700], link[700];
    uint8_t a[300];
    memset(a, 1, 300);
    /* a file beside the mods folder, and links to it and to its folder from inside a mod */
    put_file("../outside_plain", a, 300);
    put_text("A/files/b/x", "x");
    snprintf(to, sizeof to, "%s/../outside_plain", root);
    snprintf(link, sizeof link, "%s/A/files/b/plain", root);
    CHECK(symlink(to, link) == 0);
    snprintf(link, sizeof link, "%s/A/textures", root);
    CHECK(symlink("/", link) == 0);
    put_text("B/files/..#0", "x");
    put_text("B/files/b/..\\..\\plain", "x");
    begin();
    CHECK(!khr_mods_tex);
    CHECK(is_original(2, plain, sizeof plain));
    snprintf(to, sizeof to, "%s/../outside_plain", root);
    unlink(to);
}

static void odd_names(void)
{
    uint8_t a[300];
    int i, found = 0;
    memset(a, 1, 300);
    put_file("Sora %s%n \xe3\x82\xbd\xe3\x83\xa9 #1/files/b/plain", a, 300);
    put_text("a=b/mod.ini", "name = x\n");
    put_text("tab\there/mod.ini", "name = x\n");
    put_text("0123456789012345678901234567890123456789012345678901234567890123456789/mod.ini", "name = x\n");
    put_text(".hidden/mod.ini", "name = x\n");
    begin();
    for (i = 0; i < khr_mods_count(); i++)
        found += strstr(khr_mods_name(i), "%n") != NULL;
    CHECK(khr_mods_count() == 1 && found == 1);
    CHECK(is_original(2, a, 300));
}

static void text(void)
{
    static const char *const want[] = {"Uno", "Two \\{ \n", "3"};
    uint8_t made[200];
    uint32_t n, size = list_text(made, want, 3);
    uint8_t *d;
    put_text("A/mod.ini", "order = 1");
    put_text("A/text/a/pack.p2#0.txt", "\xef\xbb\xbf# a comment\r\n0 = Uno\r\n1 = First try\r\n\r\n7 = there is none\r\nno equals\r\n");
    put_text("B/mod.ini", "order = 2");
    put_text("B/text/a/pack.p2#0.txt",
             "1 = Two \\\\\\{ \\n\n2 = longer than thirty-two characters and than all the texts there\n2 = {zz}\n2 = \xff\xfe\n2 = \\q\n");
    begin();
    d = entry(0, 0, &n);
    CHECK(d && n == size && !memcmp(d, made, n));
}

static void text_nowhere(void)
{
    uint32_t n;
    uint8_t *d;
    put_text("A/text/a/pack.p2#1.txt", "0 = x\n"); /* no text in there */
    put_text("A/text/a/pack.p2.txt", "0 = x\n");
    begin();
    d = entry(0, 1, &n);
    CHECK(d && n == sizeof raw_entry && !memcmp(d, raw_entry, n));
}

static void compressed_already(void)
{
    uint8_t z[200], w[100];
    uint32_t n, size;
    uint8_t *d;
    memset(w, 0x42, sizeof w);
    size = lz(w, sizeof w, z);
    put_file("A/files/a/z.z", z, size);
    begin();
    d = file(1, &n);
    CHECK(n == size && !memcmp(d, z, n));
}

/* a PNG of one colour, stored; damaged at `bad` when not 0 */
static size_t png(uint8_t *out, int side, size_t bad)
{
    static uint8_t rows[70 * (70 * 4 + 1)], z[sizeof rows + 32];
    const uint32_t size = (uint32_t)(side * (side * 4 + 1));
    uint32_t a = 1, b = 0, i, n = 0, parts;
    uint8_t *p = out;
    const char *names[] = {"IHDR", "IDAT", "IEND"};
    memset(rows, 0, sizeof rows);
    for (i = 0; i < size; i++) {
        rows[i] = i % (uint32_t)(side * 4 + 1) ? 0x80 : 0;
        a = (a + rows[i]) % 65521;
        b = (b + a) % 65521;
    }
    z[n++] = 0x78, z[n++] = 1, z[n++] = 1;
    mods_put16(z + n, size), mods_put16(z + n + 2, ~size), n += 4;
    memcpy(z + n, rows, size), n += size;
    z[n++] = (uint8_t)(b >> 8), z[n++] = (uint8_t)b, z[n++] = (uint8_t)(a >> 8), z[n++] = (uint8_t)a;
    memcpy(p, "\x89PNG\r\n\x1a\n", 8), p += 8;
    for (parts = 0; parts < 3; parts++) {
        const uint8_t head[13] = {0, 0, 0, (uint8_t)side, 0, 0, 0, (uint8_t)side, 8, 6, 0, 0, 0};
        const uint32_t len = parts == 0 ? 13 : parts == 1 ? n : 0;
        const uint32_t crc = mods_crc(mods_crc(0, names[parts], 4), parts == 0 ? head : z, len);
        for (i = 0; i < 4; i++)
            p[i] = (uint8_t)(len >> (24 - 8 * i));
        memcpy(p + 4, names[parts], 4);
        memcpy(p + 8, parts == 0 ? head : z, len);
        for (i = 0; i < 4; i++)
            p[8 + len + i] = (uint8_t)(crc >> (24 - 8 * i));
        p += 12 + len;
    }
    if (bad)
        out[bad] ^= 0x55;
    return (size_t)(p - out);
}

static int texture_state(uint32_t texels, uint32_t palette)
{
    const KhrTexId id = {texels, palette};
    const int n = khr_mods_tex_find(id);
    int state = -2;
    if (n >= 0 && khr_mods_tex_get(n, 16, 16, 0, &state))
        khr_mods_tex_done(n);
    return state;
}

static void textures(void)
{
    static uint8_t p[40000];
    size_t n = png(p, 32, 0);
    put_file("A/textures/some/where/wall-00000001_0000000a.png", p, n);
    put_file("A/textures/00000002.png", p, n); /* any palette */
    n = png(p, 48, 0);
    put_file("A/textures/x-00000003_00000000.png", p, n); /* three times the size */
    n = png(p, 32, 19); /* its width */
    put_file("A/textures/x-00000004_00000000.png", p, n);
    n = png(p, 32, 100);
    put_file("A/textures/x-00000005_00000000.png", p, n / 2); /* cut short */
    put_file("A/textures/x-00000006_00000000.png", "not a picture", 13);
    put_file("A/textures/x-00000007_00000000.png", "", 0);
    begin();
    CHECK(khr_mods_tex);
    CHECK(texture_state(1, 10) == 1 && texture_state(1, 10) == 1); /* twice: it is decoded anew */
    CHECK(texture_state(1, 11) == -2);
    CHECK(texture_state(2, 77) == 1);
    CHECK(texture_state(3, 0) == -1);
    CHECK(texture_state(4, 0) == -1);
    CHECK(texture_state(5, 0) == -1);
    CHECK(texture_state(6, 0) == -1);
    CHECK(texture_state(7, 0) == -1);
}

/* --- textures made ready for the GPU (khr_mods_texmake.c) --- */

/* One texel of what was made, as the GPU reads it. */
static void texel(const KhrModPicture *p, const uint8_t *level, int w, int h, int x, int y, int out[4])
{
    const uint8_t *b;
    int c[4][3], k, i = (y & 3) * 4 + (x & 3), at;
    if (p->form == KHR_TEX_RGBA) {
        b = level + mods_tex_place(x, y, w, h, p->swizzled) * 4;
        for (k = 0; k < 4; k++)
            out[k] = b[k];
        return;
    }
    b = level + mods_tex_place(x / 4, y / 4, (w + 3) / 4, (h + 3) / 4, p->swizzled) * (p->form == KHR_TEX_DXT5 ? 16 : 8);
    out[3] = 255;
    if (p->form == KHR_TEX_DXT5) {
        const int a0 = b[0], a1 = b[1];
        uint64_t bits = 0;
        for (k = 0; k < 6; k++)
            bits |= (uint64_t)b[2 + k] << (8 * k);
        at = (int)(bits >> (3 * i) & 7);
        out[3] = at == 0 ? a0 : at == 1 ? a1 : a0 > a1 ? ((8 - at) * a0 + (at - 1) * a1) / 7 : at < 6 ? ((6 - at) * a0 + (at - 1) * a1) / 5 : at == 6 ? 0 : 255;
        b += 8;
    }
    for (k = 0; k < 2; k++) {
        const int v = (int)mods_u16(b + 2 * k), r = v >> 11, g = v >> 5 & 63, bl = v & 31;
        c[k][0] = r << 3 | r >> 2, c[k][1] = g << 2 | g >> 4, c[k][2] = bl << 3 | bl >> 2;
    }
    CHECK(mods_u16(b) > mods_u16(b + 2) || (mods_u16(b) == mods_u16(b + 2) && mods_u32(b + 4) == 0)); /* never the form with a hole */
    for (k = 0; k < 3; k++)
        c[2][k] = (2 * c[0][k] + c[1][k]) / 3, c[3][k] = (c[0][k] + 2 * c[1][k]) / 3;
    at = (int)(mods_u32(b + 4) >> (2 * i) & 3);
    for (k = 0; k < 3; k++)
        out[k] = c[at][k];
}

enum { SMOOTH, FLAT, CUT_OUT, SOFT, NOISE };
static uint8_t *drawn(int kind, int w, int h)
{
    uint8_t *t = malloc((size_t)(w * h) * 4), *p = t;
    int x, y;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++, p += 4) {
            const int in = (x % 32 - 16) * (x % 32 - 16) + (y % 32 - 16) * (y % 32 - 16) < 144;
            p[0] = (uint8_t)(kind == FLAT ? 200 : kind == NOISE ? rand() : 40 + x * 160 / w);
            p[1] = (uint8_t)(kind == FLAT ? 90 : kind == NOISE ? rand() : 60 + y * 120 / h);
            p[2] = (uint8_t)(kind == FLAT ? 17 : kind == NOISE ? rand() : 120);
            p[3] = (uint8_t)(kind == CUT_OUT ? (in ? 255 : 0) : kind == SOFT ? x * 255 / (w - 1) : 255);
        }
    return t;
}

static void make(int kind, int w, int h, int how, int alpha, int form)
{
    uint8_t *want = drawn(kind, w, h), *in, *data;
    const uint8_t *level;
    KhrModPicture p = {0};
    int x, y, k, i, a = w, b = h;
    in = malloc((size_t)(w * h) * 4);
    memcpy(in, want, (size_t)(w * h) * 4);
    p.w = w;
    p.h = h;
    level = data = mods_tex_make(&p, in, how, alpha, 8);
    CHECK(p.form == form && p.levels == mods_tex_levels(w, h, how & KHR_TEX_SWIZZLED ? 8 : 1));
    CHECK(p.solid == (kind != CUT_OUT && kind != SOFT) && p.full);
    for (k = 0; k < p.levels; k++) {
        double sum = 0;
        int on = 0, most = 0;
        for (y = 0; y < b; y++)
            for (x = 0; x < a; x++) {
                int got[4];
                const uint8_t *o = want + ((y * h / b) * w + x * w / a) * 4;
                texel(&p, level, a, b, x, y, got);
                on += got[3] >= 128;
                if (kind == CUT_OUT)
                    CHECK(got[3] == 0 || got[3] == 255);
                if (kind != NOISE && !(kind == CUT_OUT && !got[3]) && !(kind == SOFT && got[3] < 8))
                    for (i = 0; i < 3; i++) {
                        const int d = abs(got[i] - o[i]);
                        most = d > most ? d : most;
                        sum += d * d;
                    }
                if (k == 0)
                    CHECK(abs(got[3] - o[3]) <= (kind == SOFT ? 4 : 0));
                if (k == 0 && form == KHR_TEX_RGBA)
                    CHECK(!memcmp((uint8_t[4]){(uint8_t)got[0], (uint8_t)got[1], (uint8_t)got[2], (uint8_t)got[3]}, o, 4));
            }
        CHECK(kind != FLAT || most <= 3); /* one colour stays one */
        CHECK(k > 1 || sum / (a * b * 3) < 20); /* (a small size's texel is the mean of many: its place is off) */
        if (kind == CUT_OUT && a >= 32 && b >= 32) /* as much of it stays */
            CHECK(abs(on * 1000 / (a * b) - 430) < 60);
        level += khr_mods_tex_level_bytes(p.form, a, b);
        a = a > 1 ? a / 2 : 1;
        b = b > 1 ? b / 2 : 1;
    }
    CHECK(level == data + p.bytes);
    free(data);
    free(want);
}

static void textures_made(void)
{
    static const int sizes[][2] = {{64, 64}, {256, 64}, {64, 512}, {128, 128}};
    static uint8_t seen[64 * 256];
    size_t i;
    int x, y, s;
    for (i = 0; i < sizeof sizes / sizeof *sizes; i++)
        for (s = 0; s < 2; s++) {
            const int w = sizes[i][0], h = sizes[i][1], how = KHR_TEX_MIPS | KHR_TEX_SMALLER | (s ? KHR_TEX_SWIZZLED : 0);
            make(SMOOTH, w, h, how, 0, KHR_TEX_DXT1);
            make(FLAT, w, h, how, 0, KHR_TEX_DXT1);
            make(CUT_OUT, w, h, how, 0, KHR_TEX_DXT5);
            make(SOFT, w, h, how, 1, KHR_TEX_DXT5);
            make(NOISE, w, h, how, 0, KHR_TEX_RGBA); /* (it would show) */
            make(SMOOTH, w, h, how & ~KHR_TEX_SMALLER, 0, KHR_TEX_RGBA);
        }
    /* the Vita's order: every place once, y before x, square after square */
    for (y = 0; y < 64; y++)
        for (x = 0; x < 256; x++)
            seen[mods_tex_place(x, y, 256, 64, 1)]++;
    for (i = 0; i < sizeof seen; i++)
        CHECK(seen[i] == 1);
    CHECK(mods_tex_place(0, 1, 8, 8, 1) == 1 && mods_tex_place(1, 0, 8, 8, 1) == 2 && mods_tex_place(8, 0, 16, 8, 1) == 64);
}

static int cache_files(const char *path, char *one, size_t size)
{
    DIR *d = opendir(path);
    struct dirent *e;
    int n = 0;
    while (d && (e = readdir(d)) != NULL)
        if (strstr(e->d_name, ".tex")) {
            snprintf(one, size, "%s/%s", path, e->d_name);
            n++;
        }
    if (d)
        closedir(d);
    return n;
}

static uint32_t made_crc(void)
{
    const int n = khr_mods_tex_find((KhrTexId){1, 0});
    const KhrModPicture *p;
    uint32_t crc = 0;
    int state;
    if (n >= 0 && (p = khr_mods_tex_get(n, 16, 16, 0, &state)) != NULL) {
        crc = mods_crc((uint32_t)p->form, p->data, p->bytes);
        khr_mods_tex_done(n);
    }
    return crc;
}

static void textures_kept(void)
{
    static uint8_t p[80000];
    char folder[320], one[600];
    uint32_t first;
    struct stat st;
    FILE *f;
    size_t n = png(p, 64, 0);
    snprintf(folder, sizeof folder, "%s/../kept", root);
    while (cache_files(folder, one, sizeof one)) /* another run's */
        remove(one);
    setenv("KHR_MODS_CACHE", folder, 1);
    khr_mods_tex_how = KHR_TEX_MIPS | KHR_TEX_SMALLER | KHR_TEX_SWIZZLED;
    put_file("A/textures/00000001.png", p, n);
    begin();
    first = made_crc();
    CHECK(first != 0 && cache_files(folder, one, sizeof one) == 1);
    CHECK(made_crc() == first && cache_files(folder, one, sizeof one) == 1); /* read back */
    f = fopen(one, "r+b"); /* damaged: made anew */
    fseek(f, 100, SEEK_SET);
    fputc(0x5a, f);
    fputc(0xa5, f);
    fclose(f);
    CHECK(made_crc() == first && made_crc() == first);
    CHECK(truncate(one, 70) == 0);
    CHECK(made_crc() == first && stat(one, &st) == 0 && st.st_size > 1000);
    p[n - 17] ^= 1; /* (the file's end: another picture of the same length; this one is damaged, which the name does not know) */
    put_file("A/textures/00000001.png", p, n);
    made_crc();
    p[n - 17] ^= 1;
    put_file("A/textures/00000001.png", p, n);
    CHECK(made_crc() == first);
    setenv("KHR_MODS_CACHE_MB", "0", 1); /* nothing more is kept */
    while (cache_files(folder, one, sizeof one))
        remove(one);
    CHECK(made_crc() == first && !cache_files(folder, one, sizeof one));
    rmdir(folder);
}

static size_t wav(uint8_t *out, uint32_t frames, int bits)
{
    const uint32_t bytes = frames * (uint32_t)bits / 8;
    uint32_t i;
    memcpy(out, "RIFF\0\0\0\0WAVEfmt ", 16);
    mods_put32(out + 4, 36 + bytes);
    mods_put32(out + 16, 16);
    mods_put16(out + 20, 1), mods_put16(out + 22, 1);
    mods_put32(out + 24, 48000), mods_put32(out + 28, 96000);
    mods_put16(out + 32, 2), mods_put16(out + 34, (uint32_t)bits);
    memcpy(out + 36, "data", 4);
    mods_put32(out + 40, bytes);
    for (i = 0; i < bytes; i++)
        out[44 + i] = i & 1 ? 0x10 : 0;
    return 44 + bytes;
}

static void sounds_play(void)
{
    static uint8_t w[600000];
    static float l[512], r[512];
    int n, i, k;
    float top = 0;
    put_file("A/sounds/seq/tune.wav", w, wav(w, 200000, 16)); /* read as it plays */
    put_file("A/sounds/seqarc/box/CLICK.wav", w, wav(w, 700, 16));
    begin();
    CHECK(khr_mods_sound);
    n = khr_mods_sound_find(KHR_MODS_SEQ, 0, 0);
    CHECK(n >= 0 && khr_mods_sound_drive(0, n, 1, 1, 0, 0, 1.0f) == 1);
    for (i = 0; i < 600; i++) { /* 307,200 frames: past its end, where music starts over */
        memset(l, 0, sizeof l), memset(r, 0, sizeof r);
        khr_mods_sound_mix(l, r, 512, 48000);
        for (k = 0; k < 512; k++)
            CHECK(l[k] == r[k] && l[k] > 0.12f && l[k] < 0.13f);
        if (failed_here)
            return;
    }
    khr_mods_sound_drive(0, -1, 1, 0, 1, 0, 1.0f); /* the game stops it */
    memset(l, 0, sizeof l);
    khr_mods_sound_mix(l, r, 512, 48000);
    CHECK(l[0] == 0 && l[511] == 0);
    n = khr_mods_sound_find(KHR_MODS_SEQARC, 0, 0);
    CHECK(n >= 0 && khr_mods_sound_drive(1, n, 1, 1, 0, 0, 1.0f) == 1);
    khr_mods_sound_drive(1, -1, 1, 0, 0, 0, 1.0f); /* the original ends by itself: the file plays on to its end */
    for (i = 0; i < 2; i++) {
        memset(l, 0, sizeof l);
        khr_mods_sound_mix(l, r, 512, 48000);
        for (k = 0; k < 512; k++)
            top = l[k] > top ? l[k] : top;
    }
    CHECK(top > 0.12f && l[100] > 0.12f && l[300] == 0);
}

/* The same with the threads that decode beside the game. */
static void threads(void)
{
    static uint8_t p[40000], w[600000];
    static float l[512], r[512];
    const KhrTexId id = {1, 10};
    const KhrModPicture *made = NULL;
    int i, k, n, state = 0, heard = 0;
    setenv("KHR_MODS_THREADS", "1", 1);
    put_file("A/textures/wall-00000001_0000000a.png", p, png(p, 32, 0));
    put_file("A/sounds/seq/tune.wav", w, wav(w, 200000, 16));
    begin();
    n = khr_mods_tex_find(id);
    for (i = 0; i < 2000 && !(made = khr_mods_tex_get(n, 16, 16, 0, &state)) && !state; i++)
        usleep(1000);
    CHECK(state == 1 && made && made->w == 32);
    khr_mods_tex_done(n);
    for (i = 0; i < 2000 && (n = khr_mods_sound_find(KHR_MODS_SEQ, 0, 0)) < 0; i++)
        usleep(1000);
    CHECK(n >= 0);
    for (k = 1; k < 40; k++) { /* started again and again, as notes of a menu are */
        khr_mods_sound_drive(0, n, (unsigned)k, 1, 0, 0, 1.0f);
        for (i = 0; i < k; i++) {
            memset(l, 0, sizeof l), memset(r, 0, sizeof r);
            khr_mods_sound_mix(l, r, 512, 48000);
            heard += l[511] > 0.12f;
            usleep(300);
        }
    }
    CHECK(heard > 300); /* of 780 blocks */
}

static void sounds_bad(void)
{
    static uint8_t w[2000];
    size_t n = wav(w, 700, 16);
    mods_put16(w + 34, 12);
    put_file("A/sounds/seq/tune.wav", w, n);
    put_file("A/sounds/seqarc/BOX/click.ogg", "OggS and then nothing", 21);
    put_file("A/sounds/seqarc/BOX/clack.wav", w, n);
    begin();
    CHECK(khr_mods_sound_find(KHR_MODS_SEQ, 0, 0) < 0 && khr_mods_sound_find(KHR_MODS_SEQARC, 0, 0) < 0);
}

/* --- switching while the game runs --- */

static uint8_t game_fat[FILES * 8]; /* the game's own copy of the file table */
static void game_starts(void)
{
    begin();
    card_read(game_fat, FAT, sizeof game_fat);
    khr_mods_scene(1); /* the title */
}
static uint32_t game_at(int id, uint32_t *size)
{
    *size = mods_u32(game_fat + id * 8 + 4) - mods_u32(game_fat + id * 8);
    return mods_u32(game_fat + id * 8);
}
static int game_reads(int id, int byte) /* whether the file, as the game finds it now, begins with `byte` */
{
    uint32_t n;
    const uint32_t at = game_at(id, &n);
    uint8_t b[2];
    card_read(b, at, 2);
    return b[0] == byte && b[1] == byte;
}
static void press(int mod) /* the menu opened, the mod switched, the menu closed */
{
    khr_mods_look();
    khr_mods_toggle(mod);
    khr_mods_apply();
}
static int says(int mod, const char *what)
{
    const char *w = khr_mods_when(mod);
    return what ? w && strstr(w, what) != NULL : w == NULL;
}

static void switch_file(void)
{
    uint8_t a[400];
    uint32_t n, first, second;
    memset(a, 7, sizeof a);
    put_file("A/files/b/plain", a, sizeof a);
    off_mod = "A";
    game_starts();
    khr_mods_scene(2);
    first = game_at(2, &n);
    CHECK(n == sizeof plain);
    press(0);
    CHECK(says(0, "next room") && !khr_mods_restart());
    CHECK(game_at(2, &n) == first); /* not before the room */
    khr_mods_room();
    CHECK(says(0, NULL) && game_reads(2, 7));
    second = game_at(2, &n);
    CHECK(n == 400 && second != first);
    press(0);
    CHECK(game_reads(2, 7) && says(0, "next room"));
    khr_mods_room();
    CHECK(game_at(2, &n) == first && n == sizeof plain);
    card_read(a, second, 400); /* a file the game still has open */
    CHECK(a[0] == 7 && a[399] == 7);
    press(0), press(0); /* there and back: nothing waits */
    CHECK(says(0, NULL));
    press(0);
    khr_mods_room();
    CHECK(game_at(2, &n) == second); /* made once */
}

/* A header the game holds goes with the entries it was read with. */
static void switch_held(void)
{
    uint8_t big[3000], head[0x100], *d;
    uint32_t n, at, size;
    memset(big, 9, sizeof big);
    memcpy(big, btx, 16);
    mods_put32(big + 8, sizeof big);
    put_file("A/files/a/pack.p2#2.nsbtx", big, sizeof big);
    game_starts();
    khr_mods_scene(2);
    at = game_at(0, &n);
    card_read(head, at, sizeof head);
    press(0);
    khr_mods_room();
    CHECK(game_at(0, &n) != at);
    size = mods_u32(head + 0x10 + 4 + 4 + 2 * 4) & 0x7fffffff; /* three entries: two words of places */
    CHECK(size == sizeof big);
    d = malloc(size);
    card_read(d, at + mods_u32(head + 12) + mods_u16(head + 0x10 + 4) * 0x200, size);
    CHECK(!memcmp(d, big, size));
}

static void switch_set(void)
{
    uint8_t a[400], b[2];
    uint32_t n;
    memset(a, 7, sizeof a);
    put_file("A/files/b/plain", a, sizeof a);
    put_file("A/files/a/z.z", a, sizeof a);
    off_mod = "A";
    game_starts();
    press(0);
    CHECK(says(0, "next room")); /* at the title: the field session is a scene of its own */
    press(0);
    khr_mods_scene(2);
    card_read(b, game_at(2, &n), 2); /* the game has read one of the two */
    press(0);
    CHECK(says(0, "restart") && khr_mods_restart());
    khr_mods_room();
    CHECK(!game_reads(2, 7) && says(0, "restart"));
    khr_mods_scene(1);
    CHECK(game_reads(2, 7) && says(0, NULL) && !khr_mods_restart());
}

static void switch_resident(void)
{
    uint8_t a[400], b[2];
    uint32_t n;
    memset(a, 7, sizeof a);
    put_file("A/files/b/plain", a, sizeof a);
    off_mod = "A";
    begin();
    card_read(game_fat, FAT, sizeof game_fat);
    card_read(b, game_at(2, &n), 2); /* before the first scene: kept for good */
    khr_mods_scene(1);
    press(0);
    CHECK(says(0, "restart"));
    khr_mods_scene(2), khr_mods_room(), khr_mods_scene(1);
    CHECK(!game_reads(2, 7) && says(0, "restart"));
}

static void switch_new(void)
{
    static uint8_t p[40000];
    uint8_t a[400];
    memset(a, 7, sizeof a);
    game_starts(); /* no mods: the game's memory is the DS's */
    CHECK(!khr_mods_rom);
    khr_mods_scene(2);
    put_file("A/files/b/plain", a, sizeof a);
    put_file("B/textures/00000001.png", p, png(p, 32, 0));
    CHECK(khr_mods_count() == 0);
    khr_mods_look();
    CHECK(khr_mods_count() == 2 && khr_mods_on(0) && khr_mods_on(1));
    CHECK(says(0, "restart") && says(1, "close this menu"));
    khr_mods_apply();
    khr_mods_room(), khr_mods_scene(1);
    CHECK(game_reads(2, plain[0]) || !game_reads(2, 7));
    CHECK(khr_mods_tex && khr_mods_tex_changed() && texture_state(1, 0) == 1);
}

static void switch_gone(void)
{
    uint8_t a[400];
    char path[700];
    memset(a, 7, sizeof a);
    put_file("B/files/b/plain", a, sizeof a);
    game_starts();
    put_file("A/files/a/z.z", a, sizeof a); /* comes before B */
    khr_mods_look();
    CHECK(khr_mods_count() == 2 && !strcmp(khr_mods_name(0), "A") && khr_mods_on(0));
    khr_mods_apply();
    khr_mods_scene(2);
    CHECK(says(0, NULL) && game_reads(2, 7));
    snprintf(path, sizeof path, "%s/B", root);
    empty(path), rmdir(path);
    khr_mods_look();
    CHECK(!khr_mods_on(1) && says(1, "next room"));
    khr_mods_apply();
    khr_mods_room();
    CHECK(!game_reads(2, 7) && says(1, NULL));
}

/* Mods switched at random while a made-up game opens containers, keeps their headers and reads entries by them later:
 * each entry must be what the header says, of one mod or of the card, and complete. */
static void switch_random(void)
{
    static const int sizes[3] = {500, 3000, 90000};
    static uint8_t big[90000], got[90000 + 0x200];
    struct {
        uint8_t head[0x40];
        uint32_t at;
    } held[8];
    int i, k, m, kinds = 0;
    for (m = 0; m < 3; m++) {
        char path[60];
        memset(big, m + 1, sizeof big);
        memcpy(big, btx, 16);
        mods_put32(big + 8, (uint32_t)sizes[m]);
        snprintf(path, sizeof path, "%c/files/a/pack.p2#2", 'A' + m);
        put_file(path, big, (size_t)sizes[m]);
        snprintf(path, sizeof path, "%c/text/a/pack.p2#0.txt", 'A' + m);
        put_text(path, m == 0 ? "0 = One\n" : m == 1 ? "1 = Two and more\n" : "0 = Three\n2 = c\n");
    }
    game_starts();
    srand(1);
    for (k = 0; k < 8; k++) {
        uint32_t n;
        held[k].at = game_at(0, &n);
        card_read(held[k].head, held[k].at, 0x40);
    }
    for (i = 0; i < 20000 && !failed_here; i++) {
        const int what = rand() % 10;
        uint32_t size, n, at;
        k = rand() % 8;
        if (what < 2)
            press(rand() % 3);
        else if (what < 4)
            khr_mods_room();
        else if (what == 4)
            khr_mods_scene(1 + rand() % 3);
        else if (what < 7) {
            held[k].at = game_at(0, &n);
            card_read(held[k].head, held[k].at, 0x40);
        }
        size = mods_u32(held[k].head + 0x18 + 2 * 4) & 0x7fffffff;
        at = held[k].at + mods_u32(held[k].head + 12) + mods_u16(held[k].head + 0x14) * 0x200;
        CHECK(size == sizeof btx || size == 500 || size == 3000 || size == 90000);
        if (failed_here)
            break;
        card_read(got, at, size);
        if (size == sizeof btx) {
            CHECK(!memcmp(got, btx, size));
        } else {
            m = size == 500 ? 1 : size == 3000 ? 2 : 3;
            CHECK(mods_u32(got + 8) == size && got[16] == m && got[size / 2] == m && got[size - 1] == m);
        }
        kinds |= size == sizeof btx ? 1 : size == 500 ? 2 : size == 3000 ? 4 : 8;
    }
    CHECK(kinds == 15);
}

/* Textures and sounds switched at random with their threads at work. */
static void switch_threads(void)
{
    static uint8_t p[40000], w[600000];
    static float l[512], r[512];
    int i, k, shown = 0, heard = 0;
    setenv("KHR_MODS_THREADS", "1", 1);
    for (k = 0; k < 40; k++) {
        char path[60];
        snprintf(path, sizeof path, "%c/textures/%08x.png", 'A' + k % 3, k / 2);
        put_file(path, p, png(p, 32, 0));
    }
    put_file("A/sounds/seq/tune.wav", w, wav(w, 200000, 16));
    put_file("B/sounds/seqarc/box/CLICK.wav", w, wav(w, 700, 16));
    put_file("C/sounds/seq/tune.wav", w, wav(w, 150000, 16));
    game_starts();
    srand(2);
    for (i = 0; i < 6000; i++) {
        const KhrTexId id = {(uint32_t)(rand() % 20), 5};
        const KhrModPicture *made;
        int n, state;
        if (rand() % 4 == 0)
            press(rand() % 3);
        khr_mods_tex_changed();
        n = khr_mods_tex_find(id);
        if (n >= 0 && (made = khr_mods_tex_get(n, 16, 16, 0, &state)) != NULL) {
            CHECK(made->w == 32 && made->h == 32);
            shown++;
            if (rand() % 3) /* else there was no room for it */
                khr_mods_tex_done(n);
        }
        khr_mods_sound_drive(0, khr_mods_sound_find(KHR_MODS_SEQ, 0, 0), (unsigned)(i / 50), 1, 0, 0, 1.0f);
        khr_mods_sound_drive(1, khr_mods_sound_find(KHR_MODS_SEQARC, 0, 0), (unsigned)(i / 7), 1, 0, 0, 1.0f);
        memset(l, 0, sizeof l), memset(r, 0, sizeof r);
        khr_mods_sound_mix(l, r, 512, 48000);
        heard += l[511] > 0.12f;
        if (i % 4 == 0)
            usleep(200);
    }
    CHECK(shown > 300 && heard > 300);
    for (k = 0; k < 3; k++) /* all off: the originals */
        if (khr_mods_on(k))
            press(k);
    khr_mods_tex_changed();
    for (k = 0; k < 20; k++)
        CHECK(texture_state((uint32_t)k, 5) == -2);
    CHECK(khr_mods_sound_drive(0, khr_mods_sound_find(KHR_MODS_SEQ, 0, 0), 9999, 1, 0, 0, 1.0f) == 0);
}

/* --- what the audio side hears of the thread that reads files --- */

/* A sound whose every sample tells which file it is from and which frame: `base` + the frame, over again after 8,000. */
static size_t steps(uint8_t *out, uint32_t frames, int base)
{
    const size_t n = wav(out, frames, 16);
    uint32_t i;
    for (i = 0; i < frames; i++)
        mods_put16(out + 44 + i * 2, (uint32_t)base + i % 8000);
    return n;
}

static int hear_done, hear_wrong, hear_started, hear_frames; /* the first two: atomics */
static void *hear(void *arg) /* the audio thread: starts sounds, and each must be heard from its first frame with none left out */
{
    static float l[256], r[256];
    int base[4] = {0}, now = -1, k, n, next = -1;
    unsigned int serial = 0, seed = 7;
    (void)arg;
    while (!__atomic_load_n(&hear_done, __ATOMIC_ACQUIRE)) {
        const int again = rand_r(&seed) % 60 == 0;
        n = khr_mods_sound_find(KHR_MODS_SEQ, 0, 0);
        if (n > 3)
            break;
        serial += (unsigned)again;
        if (n >= 0 && (again || n != now))
            next = 0;
        now = n;
        khr_mods_sound_drive(0, n, serial, 1, 0, 0, 1.0f);
        memset(l, 0, sizeof l), memset(r, 0, sizeof r);
        khr_mods_sound_mix(l, r, 256, 48000);
        for (k = 0; k < 256 && l[k] != 0; k++) {
            const int v = (int)(l[k] * 32768.0f + 0.5f);
            if (next == 0 && n >= 0 && !base[n] && (v == 1000 || v == 11000))
                base[n] = v;
            if (n < 0 || v != base[n] + next % 8000)
                __atomic_store_n(&hear_wrong, 1, __ATOMIC_RELEASE);
            hear_started += next == 0;
            next++;
            hear_frames++;
        }
        for (; k < 256; k++) /* late: silence to the block's end */
            if (l[k] != 0)
                __atomic_store_n(&hear_wrong, 1, __ATOMIC_RELEASE);
        if (rand_r(&seed) % 3 == 0)
            usleep(300);
    }
    return NULL;
}

/* The game's thread switches mods, the audio thread starts and mixes, the third reads the files. */
static void sound_threads(void)
{
    static uint8_t w[600000];
    pthread_t t;
    int i;
    setenv("KHR_MODS_THREADS", "1", 1);
    put_file("A/sounds/seq/tune.wav", w, steps(w, 200000, 1000));
    put_file("B/sounds/seq/tune.wav", w, steps(w, 160000, 11000));
    game_starts();
    CHECK(pthread_create(&t, NULL, hear, NULL) == 0);
    srand(3);
    for (i = 0; i < 400; i++) {
        press(rand() % 2);
        usleep((unsigned)(rand() % 8000));
    }
    __atomic_store_n(&hear_done, 1, __ATOMIC_RELEASE);
    pthread_join(t, NULL);
    CHECK(!hear_wrong);
    CHECK(hear_started > 20 && hear_frames > 200000);
}

/* Frames voice 0 still plays, asked for until nothing more comes for half a second. */
static int frames_left(unsigned int serial)
{
    static float l[256], r[256];
    int heard = 0, quiet, k;
    for (quiet = 0; quiet < 500;) {
        memset(l, 0, sizeof l), memset(r, 0, sizeof r);
        khr_mods_sound_drive(0, -1, serial, 0, 0, 0, 1.0f);
        khr_mods_sound_mix(l, r, 256, 48000);
        for (k = 0; k < 256 && l[k] != 0; k++)
            heard++;
        quiet = k ? 0 : quiet + 1;
        usleep(1000);
    }
    return heard;
}

/* A sound started where music has begun again, whose original is over before the thread has opened its file. */
static void sound_after_music(void)
{
    static uint8_t w[600000];
    static float l[256], r[256];
    int music = -1, effect = -1, i, frames = 0, k;
    setenv("KHR_MODS_THREADS", "1", 1);
    put_file("A/sounds/seq/tune.wav", w, steps(w, 100000, 1000));
    put_file("A/sounds/seqarc/box/CLICK.wav", w, steps(w, 120000, 11000));
    begin();
    for (i = 0; i < 2000 && ((music = khr_mods_sound_find(KHR_MODS_SEQ, 0, 0)) < 0 ||
                             (effect = khr_mods_sound_find(KHR_MODS_SEQARC, 0, 0)) < 0); i++)
        usleep(1000);
    CHECK(i < 2000);
    for (i = 0; i < 5000 && frames < 110000; i++) {
        khr_mods_sound_drive(0, music, 1, 1, 0, 0, 1.0f);
        memset(l, 0, sizeof l), memset(r, 0, sizeof r);
        khr_mods_sound_mix(l, r, 256, 48000);
        for (k = 0; k < 256 && l[k] != 0; k++)
            frames++;
        usleep(500);
    }
    CHECK(frames >= 110000);
    usleep(50000); /* the thread has filled up and sleeps */
    khr_mods_sound_drive(0, effect, 2, 1, 0, 0, 1.0f);
    frames = frames_left(2);
    CHECK(frames > 119000 && frames <= 120000);
}

/* Music longer than its original, which has ended: heard to its own end, and not begun again. */
static void sound_to_its_end(void)
{
    static uint8_t w[600000];
    int music = -1, i, frames;
    setenv("KHR_MODS_THREADS", "1", 1);
    put_file("A/sounds/seq/tune.wav", w, steps(w, 100000, 1000));
    begin();
    for (i = 0; i < 2000 && (music = khr_mods_sound_find(KHR_MODS_SEQ, 0, 0)) < 0; i++)
        usleep(1000);
    CHECK(i < 2000);
    khr_mods_sound_drive(0, music, 1, 1, 0, 0, 1.0f);
    frames = frames_left(1);
    CHECK(frames > 99000 && frames <= 100000);
}

/* Files with bytes changed at random: whatever is made of them, nothing may stop the program. */
static void damaged(void)
{
    static uint8_t p[40000], w[2000], z[200];
    static float l[512], r[512];
    size_t np = png(p, 32, 0), nw = wav(w, 700, 16), nz = lz(unpacked, sizeof unpacked, z), k;
    static char words[] = "0 = Uno {12} \\n\n1 = Two\n2 = \xe3\x81\x82\n";
    extern int damage_seed;
    int i, state;
    srand((unsigned)damage_seed);
    for (k = 0; k < 6; k++) {
        p[(size_t)rand() % np] = (uint8_t)rand();
        w[(size_t)rand() % (k < 3 ? 44 : nw)] = (uint8_t)rand();
        z[(size_t)rand() % nz] = (uint8_t)rand();
        words[(size_t)rand() % (sizeof words - 1)] = (char)rand();
        btx[(size_t)rand() % 16] = (uint8_t)rand();
    }
    put_file("A/textures/00000001.png", p, np - (size_t)rand() % 60);
    put_file("A/sounds/seq/tune.wav", w, nw - (size_t)rand() % 60);
    put_file("A/sounds/seqarc/BOX/click.wav", w, 44 + (size_t)rand() % 60);
    put_file("A/files/a/z.z", z, nz - (size_t)rand() % 20);
    put_file("A/files/a/pack.p2#2", btx, sizeof btx);
    put_file("A/text/a/pack.p2#0.txt", words, sizeof words - 1);
    put_file("A/mod.ini", words, sizeof words - 1);
    begin();
    if (khr_mods_tex && khr_mods_tex_get(0, 16, 16, 1, &state))
        khr_mods_tex_done(0);
    for (i = 0; i < 2; i++) {
        const int n = khr_mods_sound_find(i ? KHR_MODS_SEQ : KHR_MODS_SEQARC, 0, 0);
        khr_mods_sound_drive(i, n, 1, 1, 0, 0, 1.0f);
    }
    for (i = 0; i < 8; i++)
        khr_mods_sound_mix(l, r, 512, 48000);
    for (i = 0; i < FILES; i++) {
        uint32_t n;
        free(file(i, &n));
    }
    for (i = 0; i < 3; i++) {
        uint32_t n;
        uint8_t *d = entry(0, i, &n);
        CHECK(d != NULL);
    }
}
int damage_seed;

/* mods_test <folder> --time <picture.png>: what a texture of 8 times the DS's size costs the decoder's thread, as it was, when it is made
 * ready the first time, and read afterwards. */
static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}

static int times(const char *folder, const char *png_file)
{
    static const struct {
        const char *name;
        int how;
    } ways[] = {{"plain", 0}, {"smooth", KHR_TEX_MIPS | KHR_TEX_SWIZZLED}, {"light", KHR_TEX_MIPS | KHR_TEX_SMALLER | KHR_TEX_SWIZZLED}};
    char kept[300], one[600];
    FILE *f = fopen(png_file, "rb");
    uint8_t *data = malloc(8 << 20);
    size_t i, size = f && data ? fread(data, 1, 8 << 20, f) : 0;
    if (size == 0)
        return 2;
    fclose(f);
    setenv("KHR_MODS", root, 1);
    make_card();
    empty(root);
    snprintf(kept, sizeof kept, "%s/kept", folder);
    mkdir(kept, 0777);
    put_file("A/textures/00000001.png", data, size);
    begin();
    for (i = 0; i < sizeof ways / sizeof *ways; i++) {
        const ModFile *file = &mods_list[0]->files[0];
        KhrModPicture p = {0}, q = {0};
        double t0 = now_ms(), t1, t2, t3, t4;
        uint8_t *rgba = mods_png(file, &p.w, &p.h), *back;
        uint64_t key;
        if (!rgba)
            return 2;
        t1 = now_ms();
        rgba = mods_tex_make(&p, rgba, ways[i].how, 0, 8);
        t2 = now_ms();
        mods_tex_cache(kept);
        key = mods_tex_key(file, p.w / 8, p.h / 8, 0, ways[i].how);
        mods_tex_save(key, &p, rgba);
        t3 = now_ms();
        key = mods_tex_key(file, p.w / 8, p.h / 8, 0, ways[i].how);
        back = mods_tex_load(key, &q);
        t4 = now_ms();
        printf("%-6s %d x %d, form %d, %7u bytes: PNG %.1f ms, made ready %.1f ms, kept %.1f ms, read back %.1f ms%s\n", ways[i].name, p.w, p.h, p.form,
               (unsigned)p.bytes, t1 - t0, t2 - t1, t3 - t2, t4 - t3, back && !memcmp(back, rgba, p.bytes) ? "" : " NOT THE SAME");
        free(rgba);
        free(back);
    }
    while (cache_files(kept, one, sizeof one))
        remove(one);
    rmdir(kept);
    return 0;
}

/* A picture that could not be read is tried once more when its mod is switched on again. */
static void read_again(void)
{
    static uint8_t p[40000];
    const size_t n = png(p, 32, 0);
    char path[400];
    put_file("A/textures/00000001.png", p, n);
    begin();
    snprintf(path, sizeof path, "%s/A/textures/00000001.png", root);
    CHECK(unlink(path) == 0);
    CHECK(texture_state(1, 0) == -1 && texture_state(1, 0) == -1);
    put_file("A/textures/00000001.png", p, n);
    CHECK(texture_state(1, 0) == -1);
    press(0), khr_mods_tex_changed();
    CHECK(texture_state(1, 0) == -2);
    press(0), khr_mods_tex_changed();
    CHECK(texture_state(1, 0) == 1);
}

static int reading; /* a thread is at work */

/* Pictures made ready while their mod goes on and off, and not asked for again: with the mod off at last none is kept. */
static void *flick(void *arg)
{
    int i;
    (void)arg;
    for (i = 0; i < 21; i++) /* on at first, off at the end */
        press(0);
    __atomic_store_n(&reading, 0, __ATOMIC_RELEASE);
    return NULL;
}

static void none_kept(void)
{
    static uint8_t p[40000];
    const size_t n = png(p, 32, 0);
    int i, k, state, kept = 0;
    unsigned int left;
    char path[60];
    setenv("KHR_MODS_THREADS", "1", 1);
    for (k = 0; k < 20; k++) {
        snprintf(path, sizeof path, "A/textures/%08x.png", k);
        put_file(path, p, n);
    }
    begin();
    for (i = 0; i < 2000; i++) {
        pthread_t t;
        for (k = 0; k < 20; k++) {
            const int m = khr_mods_tex_find((KhrTexId){(uint32_t)k, 0});
            if (m >= 0 && khr_mods_tex_get(m, 16, 16, 0, &state) && k % 2)
                khr_mods_tex_done(m);
        }
        if (i % 2)
            usleep(1000); /* some are ready by now */
        reading = 1;
        CHECK(pthread_create(&t, NULL, flick, NULL) == 0);
        while (__atomic_load_n(&reading, __ATOMIC_ACQUIRE)) {
            khr_mods_tex_changed();
            for (k = rand() % 20000; k > 0; k--) /* the next picture of the screen, at any moment of a switch */
                __asm__ volatile("");
        }
        pthread_join(t, NULL);
        for (k = 0; k < 2000 && (khr_mods_tex_changed(), left = khr_mods_tex_in_hand()); k++)
            usleep(1000); /* the thread may be at one of them still */
        if (left) { /* (not asked anew: the thread may make another one only now, and give it back itself) */
            kept++;
            break;
        }
        press(0);
        khr_mods_tex_changed();
    }
    printf("  %u bytes kept after %d rounds\n", left, i);
    CHECK(!kept);
}

/* The Mods page looks for new folders while the textures' and the music's threads open the mods' files. */
static void *reader(void *arg)
{
    const ModFile *f = arg;
    int i, bad = 0;
    for (i = 0; i < 20000; i++) {
        uint32_t size = 0;
        uint8_t *data = mods_load(f, &size);
        bad += !data || size != 5;
        free(data);
    }
    __atomic_store_n(&reading, 0, __ATOMIC_RELEASE);
    return (void *)(intptr_t)bad;
}

static void look_while_reading(void)
{
    pthread_t t;
    void *bad = NULL;
    int looks = 0;
    put_text("A/textures/00000001.png", "bytes");
    begin();
    CHECK(mods_count == 1 && mods_list[0]->file_count == 1);
    reading = 1;
    CHECK(pthread_create(&t, NULL, reader, &mods_list[0]->files[0]) == 0);
    for (; __atomic_load_n(&reading, __ATOMIC_ACQUIRE); looks++)
        khr_mods_look();
    pthread_join(t, &bad);
    printf("  %d of 20000 not read, %d looks meanwhile\n", (int)(intptr_t)bad, looks);
    CHECK(!bad && looks > 100);
}

static int run(const char *name, void (*test)(void))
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
        setvbuf(stderr, NULL, _IONBF, 0);
        setenv("KHR_MODS", root, 1);
        make_card();
        test();
        fflush(stdout);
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
#define T(f) {#f, f}
    static const struct {
        const char *name;
        void (*test)(void);
    } tests[] = {T(no_mods), T(whole_file), T(entries), T(conflict), T(conflict_same_order), T(turned_off), T(broken_manifest),
                 T(wrong_sizes), T(wrong_kind), T(missing), T(outside), T(odd_names), T(text), T(text_nowhere),
                 T(compressed_already), T(textures), T(textures_made), T(textures_kept), T(sounds_play), T(threads), T(sounds_bad), T(switch_file),
                 T(switch_held), T(switch_set), T(switch_resident), T(switch_new), T(switch_gone), T(switch_random), T(switch_threads), T(sound_threads), T(sound_after_music), T(sound_to_its_end), T(read_again), T(none_kept), T(look_while_reading)};
    const int n = (int)(sizeof tests / sizeof *tests);
    int i, bad = 0;
    char scratch[256];
    snprintf(scratch, sizeof scratch, "%s/mods_test_files", argc > 1 ? argv[1] : ".");
    mkdir(scratch, 0777);
    snprintf(root, sizeof root, "%s/mods", scratch);
    mkdir(root, 0777);
    if (argc > 3 && !strcmp(argv[2], "--time")) {
        bad = times(scratch, argv[3]);
        empty(root);
        return bad;
    }
    for (i = 0; i < n; i++) {
        const int f = run(tests[i].name, tests[i].test);
        printf("%s %s\n", f ? "FAIL" : "ok  ", tests[i].name);
        bad += f;
    }
    for (i = 0; i < 400; i++) {
        damage_seed = i;
        if (run("damaged", damaged)) {
            printf("FAIL damaged, seed %d\n", i);
            bad++;
        }
    }
    printf("%s damaged (400 sets of files)\n", bad ? "    " : "ok  ");
    empty(root);
    printf("%d of %d passed\n", n + 400 - bad, n + 400);
    return bad != 0;
}
