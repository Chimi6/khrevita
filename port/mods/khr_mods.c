/* The mods folder: which mods there are, their mod.ini, which are on, and the index of their files, made once at
 * the start (khr_mods.h; docs/port/mods.md). Our own code; the folder layout is khdays-port's. */
#include "mods_int.h"

#include "khr_runtime.h"

#include <ctype.h>
#include <dirent.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __vita__
#include <psp2/io/stat.h>
#endif

#define MAX_MODS 64
#define MAX_FILES 40000
#define MAX_DEPTH 12
#define MAX_PATH 400

const char *khr_mods_folder;
Mod *mods_list;
ModFile *mods_files;
int mods_file_count;
static int mod_count, file_room, links_refused;
static char root[256];

void mods_log(const ModFile *f, const char *format, ...)
{
    va_list a;
    char text[400];
    va_start(a, format);
    vsnprintf(text, sizeof text, format, a);
    va_end(a);
    fprintf(stderr, "khrevita: mods: [%s] %s: %s\n", mods_list[f->mod].folder, f->path, text);
}

FILE *mods_open(const ModFile *f)
{
    char path[sizeof root + 64 + MAX_PATH + 4];
    snprintf(path, sizeof path, "%s/%s/%s", root, mods_list[f->mod].folder, f->path);
    return fopen(path, "rb");
}

uint8_t *mods_load(const ModFile *f, uint32_t *size)
{
    FILE *in = mods_open(f);
    uint8_t *data = in ? malloc(f->size + 1u) : NULL;
    if (!data || fread(data, 1, f->size, in) != f->size) {
        mods_log(f, data || !in ? "cannot be read" : "too large for the memory left");
        free(data);
        data = NULL;
    } else {
        data[f->size] = 0;
        *size = f->size;
    }
    if (in)
        fclose(in);
    return data;
}

const char *mods_in(const ModFile *f, const char *folder)
{
    const size_t n = strlen(folder);
    return strncasecmp(f->path, folder, n) == 0 && f->path[n] == '/' ? f->path + n + 1 : NULL;
}

int mods_threads(void)
{
    const char *env = getenv("KHR_MODS_THREADS");
    return env ? atoi(env) != 0 : !khr_headless();
}

uint32_t mods_crc(uint32_t crc, const void *data, size_t size)
{
    static uint32_t table[256];
    const uint8_t *p = data;
    if (!table[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++)
                c = c & 1 ? 0xedb88320u ^ c >> 1 : c >> 1;
            table[i] = c;
        }
    crc = ~crc;
    while (size--)
        crc = table[(crc ^ *p++) & 255] ^ crc >> 8;
    return ~crc;
}

/* A name from a mod's folder that the settings file, the log and the screen can carry. */
static int good_name(const char *s)
{
    size_t n = strlen(s);
    if (n == 0 || n >= sizeof mods_list->folder)
        return 0;
    for (; *s; s++)
        if ((unsigned char)*s < 0x20 || *s == 0x7f || *s == '=' || *s == '/' || *s == '\\')
            return 0;
    return 1;
}

static void trim(char *s)
{
    char *end = s + strlen(s);
    size_t skip = 0;
    while (end > s && isspace((unsigned char)end[-1]))
        *--end = 0;
    while (isspace((unsigned char)s[skip]))
        skip++;
    memmove(s, s + skip, strlen(s + skip) + 1);
}

/* mod.ini: `key = value` lines, '#' or ';' comments. A line that says nothing we know is passed over; a wrong
 * one is told. Without the file the mod goes by its folder's name. */
static void manifest(Mod *m)
{
    char path[sizeof root + 96], line[512];
    FILE *f;
    int n = 0, known = 0;
    snprintf(m->name, sizeof m->name, "%s", m->folder);
    snprintf(path, sizeof path, "%s/%s/mod.ini", root, m->folder);
    if (!(f = fopen(path, "r"))) {
        fprintf(stderr, "khrevita: mods: [%s] has no mod.ini; its folder's name is used\n", m->folder);
        return;
    }
    while (n < 200 && fgets(line, sizeof line, f)) {
        char *s = line, *eq, *value;
        size_t i;
        struct {
            const char *key;
            char *to;
            size_t size;
        } keys[] = {{"name", m->name, sizeof m->name}, {"author", m->author, sizeof m->author},
                    {"version", m->version, sizeof m->version}, {"description", m->description, sizeof m->description}};
        n++;
        if (n == 1 && !strncmp(s, "\xef\xbb\xbf", 3)) /* Notepad's mark */
            s += 3;
        trim(s);
        if (!*s || *s == '#' || *s == ';' || *s == '[')
            continue;
        if (!(eq = strchr(s, '='))) {
            fprintf(stderr, "khrevita: mods: [%s] mod.ini line %d has no '=': passed over\n", m->folder, n);
            continue;
        }
        *eq = 0;
        value = eq + 1;
        trim(s);
        trim(value);
        if (!strcasecmp(s, "order")) {
            char *end;
            const long v = strtol(value, &end, 10);
            if (end == value || *end || v < -100000 || v > 100000)
                fprintf(stderr, "khrevita: mods: [%s] mod.ini line %d: order must be a number: 0 is used\n", m->folder, n);
            else
                m->order = (int)v;
            known++;
            continue;
        }
        for (i = 0; i < sizeof keys / sizeof *keys; i++)
            if (!strcasecmp(s, keys[i].key)) {
                char *c;
                known++;
                if (*value)
                    snprintf(keys[i].to, keys[i].size, "%.*s", (int)keys[i].size - 1, value);
                for (c = keys[i].to; *c; c++)
                    if ((unsigned char)*c < 0x20)
                        *c = ' ';
            }
    }
    fclose(f);
    if (!known)
        fprintf(stderr, "khrevita: mods: [%s] mod.ini has none of name, author, version, description, order\n", m->folder);
}

static void setting_key(const Mod *m, char *key, size_t size)
{
    snprintf(key, size, "mod:%s", m->folder);
}

static int by_order(const void *a, const void *b)
{
    const Mod *x = a, *y = b;
    int c;
    if (x->order != y->order)
        return x->order < y->order ? -1 : 1;
    c = strcasecmp(x->folder, y->folder);
    return c ? c : strcmp(x->folder, y->folder);
}

static int by_path(const void *a, const void *b)
{
    const ModFile *x = a, *y = b;
    const int c = strcasecmp(x->path, y->path);
    return c ? c : strcmp(x->path, y->path);
}

/* What a folder's entry is: 1 a folder, 0 a file (its size in *size), -1 nothing we read. Links are not
 * followed: a mod's files are inside its own folder. */
static int kind(const char *path, const struct dirent *e, uint32_t *size)
{
#ifdef __vita__
    const SceIoStat st = e->d_stat; /* (a stat a file would cost a card access each) */
    (void)path;
    if (SCE_S_ISDIR(st.st_mode))
        return 1;
#else
    struct stat st;
    (void)e;
    if (lstat(path, &st) != 0)
        return -1;
    if (S_ISLNK(st.st_mode)) {
        links_refused++;
        return -1;
    }
    if (S_ISDIR(st.st_mode))
        return 1;
#endif
    if (st.st_size < 0 || (unsigned long long)st.st_size > 0x7fffffffull)
        return -1;
    *size = (uint32_t)st.st_size;
    return 0;
}

static void walk(int mod, const char *inside, int depth)
{
    char path[sizeof root + 64 + MAX_PATH + 4], rel[MAX_PATH];
    const struct dirent *e;
    DIR *d;
    snprintf(path, sizeof path, "%s/%s%s%s", root, mods_list[mod].folder, *inside ? "/" : "", inside);
    if (!(d = opendir(path)))
        return;
    while ((e = readdir(d)) != NULL) {
        uint32_t size = 0;
        int k;
        if (e->d_name[0] == '.') /* . and .., and hidden files */
            continue;
        if ((size_t)snprintf(rel, sizeof rel, "%s%s%s", inside, *inside ? "/" : "", e->d_name) >= sizeof rel ||
            depth >= MAX_DEPTH) {
            fprintf(stderr, "khrevita: mods: [%s] %.60s...: path too long or too deep: left out\n", mods_list[mod].folder, inside);
            continue;
        }
        snprintf(path, sizeof path, "%s/%s/%s", root, mods_list[mod].folder, rel);
        k = kind(path, e, &size);
        if (k == 1) {
            walk(mod, rel, depth + 1);
        } else if (k == 0 && *inside) { /* the mod's own folder holds mod.ini, readme... */
            if (mods_file_count == file_room) {
                const int room = file_room ? file_room * 2 : 256;
                ModFile *grown = file_room < MAX_FILES ? realloc(mods_files, (size_t)room * sizeof *grown) : NULL;
                if (!grown) {
                    fprintf(stderr, "khrevita: mods: too many files: [%s] is read in part\n", mods_list[mod].folder);
                    break;
                }
                mods_files = grown;
                file_room = room;
            }
            mods_files[mods_file_count].mod = mod;
            mods_files[mods_file_count].size = size;
            if ((mods_files[mods_file_count].path = strdup(rel)) != NULL)
                mods_file_count++;
        }
    }
    closedir(d);
}

static int find_root(void)
{
    const char *env = getenv("KHR_MODS");
    struct stat st;
    if (env) {
        if (!*env || !strcmp(env, "0"))
            return 0;
        snprintf(root, sizeof root, "%s", env);
    } else if (khr_mods_folder) {
        snprintf(root, sizeof root, "%s", khr_mods_folder);
    } else {
#ifdef __vita__
        return 0;
#else
        const ssize_t n = readlink("/proc/self/exe", root, sizeof root - 8);
        char *slash;
        if (n <= 0 || (root[n] = 0, !(slash = strrchr(root, '/'))))
            return 0;
        strcpy(slash, "/mods");
#endif
    }
    return stat(root, &st) == 0 && S_ISDIR(st.st_mode);
}

void khr_mods_start(KhrRomRead rom_read, unsigned int rom_size)
{
    static const char *const folders[] = {"files", "text", "textures", "graphics", "sounds"};
    const struct dirent *e;
    unsigned long long t0;
    DIR *d;
    int i, k, used = 0;
    if (!find_root()) {
        if (getenv("KHR_TEX_DUMP"))
            mods_tex_start();
        return;
    }
    t0 = khr_host_counter();
    if (!(d = opendir(root)))
        return;
    mods_list = calloc(MAX_MODS, sizeof *mods_list);
    while (mods_list && (e = readdir(d)) != NULL) {
        char path[sizeof root + 300];
        struct stat st;
        if (e->d_name[0] == '.')
            continue;
        snprintf(path, sizeof path, "%s/%s", root, e->d_name);
        if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode))
            continue; /* (a mod's folder itself may be a link: the player put it there) */
        if (!good_name(e->d_name)) {
            fprintf(stderr, "khrevita: mods: a folder's name is empty, longer than 63 bytes or has '=' or a control character: left out\n");
            continue;
        }
        if (mod_count == MAX_MODS) {
            fprintf(stderr, "khrevita: mods: more than %d: the rest is left out\n", MAX_MODS);
            break;
        }
        strcpy(mods_list[mod_count++].folder, e->d_name); /* good_name: it fits */
    }
    closedir(d);
    if (!mods_list)
        mod_count = 0;
    for (i = 0; i < mod_count; i++) {
        char key[80];
        manifest(&mods_list[i]);
        setting_key(&mods_list[i], key, sizeof key);
        mods_list[i].on = mods_list[i].started = khr_setting_int(key, 1) != 0;
    }
    if (mod_count)
        qsort(mods_list, (size_t)mod_count, sizeof *mods_list, by_order);
    for (i = 0; i < mod_count; i++) {
        const int first = mods_file_count;
        if (mods_list[i].on)
            walk(i, "", 0);
        if (mods_file_count > first)
            qsort(mods_files + first, (size_t)(mods_file_count - first), sizeof *mods_files, by_path);
        fprintf(stderr, "khrevita: mods: %d. [%s] %s: %s", i + 1, mods_list[i].folder, mods_list[i].name,
                mods_list[i].on ? "on" : "off\n");
        if (mods_list[i].on)
            fprintf(stderr, ", %d files\n", mods_file_count - first);
        for (k = first; k < mods_file_count; k++) {
            size_t n;
            for (n = 0; n < sizeof folders / sizeof *folders && !mods_in(&mods_files[k], folders[n]); n++)
                ;
            if (n == sizeof folders / sizeof *folders)
                mods_log(&mods_files[k], "not in files, text, textures, graphics or sounds: not used");
        }
    }
    if (links_refused)
        fprintf(stderr, "khrevita: mods: %d links inside mods not followed (a mod's files must be in its folder)\n", links_refused);
    used = mods_file_count;
    if (used) {
        mods_rom_start(rom_read, rom_size);
        mods_sound_start(rom_read, rom_size);
    }
    mods_tex_start();
    if (mod_count)
        fprintf(stderr, "khrevita: mods: %d found, %d files, ready in %u ms\n", mod_count, used,
                (unsigned)((khr_host_counter() - t0) * 1000 / khr_host_counter_hz()));
}

int khr_mods_count(void)
{
    return mod_count;
}

const char *khr_mods_name(int i)
{
    return mods_list[i].name;
}

const char *khr_mods_info(int i)
{
    static char text[100]; /* two lines of the menu */
    const Mod *m = &mods_list[i];
    int n;
    if (*m->description)
        n = snprintf(text, sizeof text, "%s", m->description);
    else
        n = snprintf(text, sizeof text, "%s%s", *m->author ? "By " : "", m->author);
    if (n >= (int)sizeof text) { /* cut at a word */
        char *space;
        text[sizeof text - 4] = 0;
        if ((space = strrchr(text, ' ')) != NULL)
            *space = 0;
        strcat(text, "...");
    }
    return text;
}

int khr_mods_on(int i)
{
    return mods_list[i].on;
}

void khr_mods_toggle(int i)
{
    char key[80];
    mods_list[i].on = !mods_list[i].on;
    setting_key(&mods_list[i], key, sizeof key);
    khr_setting_set_int(key, mods_list[i].on);
}

int khr_mods_changed(void)
{
    int i;
    for (i = 0; i < mod_count; i++)
        if (mods_list[i].on != mods_list[i].started)
            return 1;
    return 0;
}
