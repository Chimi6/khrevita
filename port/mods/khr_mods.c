/* The mods folder: which mods there are, their mod.ini, which are on, the index of their files, and switching them
 * while the game runs (khr_mods.h; docs/port/mods.md "Switching"). Everything here runs on the game's thread; what the
 * drawing, sound and decoding threads look at (Mod, ModFile) stays where it is once it was found. Our own code; the
 * folder layout is khdays-port's. */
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
static Mod *lists[2][MAX_MODS + 1]; /* one is in use while the next is put in order (the menu may be drawn meanwhile) */
Mod *const *volatile mods_list = lists[0];
volatile int mods_count;
static int all_files, links_refused;
static char root[256];
static KhrRomRead card;
static unsigned int card_size;

void mods_log(const ModFile *f, const char *format, ...)
{
    va_list a;
    char text[400];
    va_start(a, format);
    vsnprintf(text, sizeof text, format, a);
    va_end(a);
    fprintf(stderr, "khrevita: mods: [%s] %s: %s\n", f->mod->folder, f->path, text);
}

FILE *mods_open(const ModFile *f)
{
    char path[sizeof root + 64 + MAX_PATH + 4];
    snprintf(path, sizeof path, "%s/%s/%s", root, f->mod->folder, f->path);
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

int mods_by_load(const ModFile *a, const ModFile *b)
{
    if (a->mod != b->mod)
        return a->mod->rank < b->mod->rank ? -1 : 1;
    return a < b ? -1 : a > b;
}

const char *mods_in(const ModFile *f, const char *folder)
{
    const size_t n = strlen(folder);
    if (!strcmp(folder, "files") && strncasecmp(f->path, "root/", 5) == 0)
        return f->path + 5; /* a mod of the Kingdom Hearts DS Project Editor, unpacked (project_manifest) */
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
    if (n == 0 || n >= sizeof ((Mod *)0)->folder)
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

/* mod.yml of a `.recoded` mod (a zip made by the Kingdom Hearts DS Project Editor; whole files of the game under root/), unpacked into a
 * folder: title, author, description, and which game it is for. 1: there is one. */
static int project_manifest(Mod *m)
{
    char path[sizeof root + 96], line[512];
    FILE *f;
    int n = 0;
    snprintf(path, sizeof path, "%s/%s/mod.yml", root, m->folder);
    if (!(f = fopen(path, "r")))
        return 0;
    while (n++ < 200 && fgets(line, sizeof line, f)) {
        char *value = strchr(line, ':'), *to, *c;
        size_t size, len;
        if (!value || isspace((unsigned char)line[0]) || line[0] == '#')
            continue; /* (the list of its files is indented) */
        *value++ = 0;
        trim(value);
        len = strlen(value);
        if (len >= 2 && (value[0] == '"' || value[0] == '\'') && value[len - 1] == value[0]) {
            value[len - 1] = 0;
            value++;
        }
        if (!strcasecmp(line, "game") && strncasecmp(value, "BK9", 3) != 0)
            fprintf(stderr, "khrevita: mods: [%s] is made for another game (%.16s)\n", m->folder, value);
        to = !strcasecmp(line, "title") ? m->name : !strcasecmp(line, "author") ? m->author : !strcasecmp(line, "description") ? m->description : NULL;
        size = to == m->name ? sizeof m->name : to == m->author ? sizeof m->author : sizeof m->description;
        if (!to || !*value)
            continue;
        snprintf(to, size, "%.*s", (int)size - 1, value);
        for (c = to; *c; c++)
            if ((unsigned char)*c < 0x20)
                *c = ' ';
    }
    fclose(f);
    return 1;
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
        if (project_manifest(m))
            return;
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
    const Mod *x = *(Mod *const *)a, *y = *(Mod *const *)b;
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

static ModFile *found; /* a mod's files while it is walked through */
static int found_count, found_room;

static void walk(Mod *mod, const char *inside, int depth)
{
    char path[sizeof root + 64 + MAX_PATH + 4], rel[MAX_PATH];
    const struct dirent *e;
    DIR *d;
    snprintf(path, sizeof path, "%s/%s%s%s", root, mod->folder, *inside ? "/" : "", inside);
    if (!(d = opendir(path)))
        return;
    while ((e = readdir(d)) != NULL) {
        uint32_t size = 0;
        int k;
        if (e->d_name[0] == '.') /* . and .., and hidden files */
            continue;
        if ((size_t)snprintf(rel, sizeof rel, "%s%s%s", inside, *inside ? "/" : "", e->d_name) >= sizeof rel ||
            depth >= MAX_DEPTH) {
            fprintf(stderr, "khrevita: mods: [%s] %.60s...: path too long or too deep: left out\n", mod->folder, inside);
            continue;
        }
        snprintf(path, sizeof path, "%s/%s/%s", root, mod->folder, rel);
        k = kind(path, e, &size);
        if (k == 1) {
            walk(mod, rel, depth + 1);
        } else if (k == 0 && *inside) { /* the mod's own folder holds mod.ini, readme... */
            if (found_count == found_room) {
                const int room = found_room ? found_room * 2 : 256;
                ModFile *grown = all_files + found_count < MAX_FILES ? realloc(found, (size_t)room * sizeof *grown) : NULL;
                if (!grown) {
                    fprintf(stderr, "khrevita: mods: too many files: [%s] is read in part\n", mod->folder);
                    break;
                }
                found = grown;
                found_room = room;
            }
            found[found_count].mod = mod;
            found[found_count].size = size;
            if ((found[found_count].path = strdup(rel)) != NULL)
                found_count++;
        }
    }
    closedir(d);
}

static int find_root(void)
{
    struct stat st;
    if (!root[0]) { /* written once: the threads that read textures and music make their files' names from it at any moment */
        const char *env = getenv("KHR_MODS");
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
            char path[sizeof root];
            const ssize_t n = readlink("/proc/self/exe", path, sizeof path - 8);
            char *slash;
            if (n <= 0 || (path[n] = 0, !(slash = strrchr(path, '/'))))
                return 0;
            strcpy(slash, "/mods");
            strcpy(root, path);
#endif
        }
    }
    return stat(root, &st) == 0 && S_ISDIR(st.st_mode);
}

/* A mod's files are looked for when it is first on. */
static void index_files(Mod *m)
{
    static const char *const folders[] = {"files", "text", "textures", "graphics", "sounds"}; /* 1 << n: MODS_FILES... */
    int k;
    if (m->walked)
        return;
    m->walked = 1;
    found = NULL;
    found_count = found_room = 0;
    walk(m, "", 0);
    if (found_count)
        qsort(found, (size_t)found_count, sizeof *found, by_path);
    m->files = found;
    m->file_count = found_count;
    all_files += found_count;
    for (k = 0; k < m->file_count; k++) {
        size_t n;
        for (n = 0; n < sizeof folders / sizeof *folders && !mods_in(&m->files[k], folders[n]); n++)
            ;
        if (n == sizeof folders / sizeof *folders)
            mods_log(&m->files[k], "not in files, text, textures, graphics or sounds: not used");
        else
            m->kinds |= 1 << n;
    }
    if (links_refused)
        fprintf(stderr, "khrevita: mods: %d links inside mods not followed (a mod's files must be in its folder)\n", links_refused);
    links_refused = 0;
}

/* The folders that are not known yet, added in their order; how many. */
static int look_through(void)
{
    static int told;
    Mod **next = lists[mods_list == lists[0]];
    const struct dirent *e;
    int i, count = mods_count;
    DIR *d = opendir(root);
    if (!d)
        return 0;
    memcpy(next, (const void *)mods_list, (size_t)count * sizeof *next);
    while ((e = readdir(d)) != NULL) {
        char path[sizeof root + 300], key[80];
        struct stat st;
        Mod *m;
        if (e->d_name[0] == '.')
            continue;
        for (i = 0; i < count && strcmp(next[i]->folder, e->d_name); i++)
            ;
        if (i < count)
            continue;
        snprintf(path, sizeof path, "%s/%s", root, e->d_name);
        if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode))
            continue; /* (a mod's folder itself may be a link: the player put it there) */
        if (!good_name(e->d_name)) {
            if (!told++)
                fprintf(stderr, "khrevita: mods: a folder's name is empty, longer than 63 bytes or has '=' or a control character: left out\n");
            continue;
        }
        if (count == MAX_MODS) {
            fprintf(stderr, "khrevita: mods: more than %d: the rest is left out\n", MAX_MODS);
            break;
        }
        if (!(m = calloc(1, sizeof *m)))
            break;
        strcpy(m->folder, e->d_name); /* good_name: it fits */
        m->target_count = -1;
        manifest(m);
        setting_key(m, key, sizeof key);
        m->on = khr_setting_int(key, 1) != 0;
        next[count++] = m;
    }
    closedir(d);
    if (count == mods_count)
        return 0;
    qsort(next, (size_t)count, sizeof *next, by_order);
    for (i = 0; i < count; i++)
        next[i]->rank = i;
    __sync_synchronize();
    mods_list = next;
    __sync_synchronize();
    i = count - mods_count;
    mods_count = count;
    return i;
}

void khr_mods_start(KhrRomRead rom_read, unsigned int rom_size)
{
    unsigned long long t0;
    int i;
    card = rom_read;
    card_size = rom_size;
    if (!find_root()) {
        if (getenv("KHR_TEX_DUMP"))
            mods_tex_update();
        return;
    }
    t0 = khr_host_counter();
    look_through();
    for (i = 0; i < mods_count; i++) {
        Mod *m = mods_list[i];
        if (m->on)
            index_files(m);
        m->applied = m->on;
        fprintf(stderr, "khrevita: mods: %d. [%s] %s: %s", i + 1, m->folder, m->name, m->on ? "on" : "off\n");
        if (m->on)
            fprintf(stderr, ", %d files\n", m->file_count);
    }
    if (mods_count) {
        mods_rom_start(rom_read, rom_size);
        mods_sound_update(rom_read, rom_size);
    }
    mods_tex_update();
    if (mods_count)
        fprintf(stderr, "khrevita: mods: %d found, %d files, ready in %u ms\n", mods_count, all_files,
                (unsigned)((khr_host_counter() - t0) * 1000 / khr_host_counter_hz()));
}

int khr_mods_count(void)
{
    return mods_count;
}

const char *khr_mods_name(int i)
{
    return mods_list[i]->name;
}

const char *khr_mods_info(int i)
{
    static char text[100]; /* two lines of the menu */
    const Mod *m = mods_list[i];
    int n;
    if (m->gone)
        n = snprintf(text, sizeof text, "Its folder is no longer there.");
    else if (*m->description)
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
    return mods_used(mods_list[i]);
}

static void set_on(Mod *m, int on)
{
    m->on = on;
    if (on)
        index_files(m); /* what it holds says when it counts */
}

void khr_mods_toggle(int i)
{
    Mod *m = mods_list[i];
    char key[80];
    if (m->gone)
        return;
    set_on(m, !m->on);
    setting_key(m, key, sizeof key);
    khr_setting_set_int(key, m->on);
}

/* MODS_NOW, MODS_ROOM or MODS_RESTART; -1: nothing about it waits. */
static int when(Mod *m)
{
    if ((m->kinds & MODS_ROM) && mods_used(m) != m->in_rom)
        return mods_rom_when(m);
    return (m->kinds & (MODS_TEXTURES | MODS_SOUNDS)) && mods_used(m) != m->applied ? MODS_NOW : -1;
}

const char *khr_mods_when(int i)
{
    switch (when(mods_list[i])) {
    case MODS_NOW: return "Works as soon as you close this menu.";
    case MODS_ROOM: return "Works from the next room on.";
    case MODS_RESTART: return "Works after a restart.";
    default: return NULL;
    }
}

int khr_mods_restart(void)
{
    int i;
    for (i = 0; i < mods_count; i++)
        if (when(mods_list[i]) == MODS_RESTART)
            return 1;
    return 0;
}

void khr_mods_keep(void)
{
    int i, k;
    for (i = 0; i < mods_count; i++) { /* as khr_setting looks for it */
        char key[80], name[96];
        setting_key(mods_list[i], key, sizeof key);
        snprintf(name, sizeof name, "KHR_SET_%s", key);
        for (k = 8; name[k]; k++)
            name[k] = (char)toupper((unsigned char)name[k]);
        setenv(name, mods_list[i]->on ? "1" : "0", 1);
    }
}

void khr_mods_look(void)
{
    const int there = find_root(); /* else every folder is gone */
    int i, n;
    for (i = 0; i < mods_count; i++) {
        Mod *m = mods_list[i];
        char path[sizeof root + 96];
        struct stat st;
        snprintf(path, sizeof path, "%s/%s", root, m->folder);
        m->gone = !there || stat(path, &st) != 0 || !S_ISDIR(st.st_mode);
    }
    if (there && (n = look_through()) > 0) {
        fprintf(stderr, "khrevita: mods: %d new\n", n);
        for (i = 0; i < mods_count; i++)
            if (mods_list[i]->on)
                index_files(mods_list[i]);
    }
}

void khr_mods_apply(void)
{
    int i, now = 0, rom = 0;
    for (i = 0; i < mods_count; i++) {
        Mod *m = mods_list[i];
        rom |= (m->kinds & MODS_ROM) && mods_used(m) != m->in_rom;
        if (m->applied == mods_used(m))
            continue;
        m->applied = mods_used(m);
        now |= m->kinds;
        fprintf(stderr, "khrevita: mods: [%s] switched %s\n", m->folder, m->applied ? "on" : "off");
    }
    if (now & MODS_TEXTURES)
        mods_tex_update();
    if (now & MODS_SOUNDS)
        mods_sound_update(card, card_size);
    if (rom)
        mods_rom_prepare();
}

/* KHR_TRACE_CARD (runtime/khr_card.c): between the reads, where scenes and rooms begin. */
static void trace(const char *what, int n)
{
    if (getenv("KHR_TRACE_CARD"))
        fprintf(stderr, "khrevita: card: %s %d (frame %lu)\n", what, n, khr_frame_number());
}

void khr_mods_scene(int scene)
{
    trace("scene", scene);
    mods_rom_switch(scene);
}

void khr_mods_room(void)
{
    trace("room", 0);
    mods_rom_switch(0);
}

void khr_mods_shake(unsigned long frame)
{
    static int every = -1;
    static uint32_t seed;
    int i, n;
    if (every < 0) {
        const char *env = getenv("KHR_MODS_SHAKE"), *comma = env ? strchr(env, ',') : NULL;
        seed = env ? (uint32_t)atoi(env) : 0;
        every = !env ? 0 : comma ? atoi(comma + 1) : 300;
    }
    if (every <= 0 || !mods_count)
        return;
    seed = seed * 1103515245u + 12345u;
    if ((seed >> 8) % (uint32_t)every)
        return;
    for (n = 1 + (int)(seed >> 5 & 1); n > 0; n--) {
        seed = seed * 1103515245u + 12345u;
        i = (int)((seed >> 8) % (uint32_t)mods_count);
        set_on(mods_list[i], !mods_list[i]->on);
        fprintf(stderr, "khrevita: mods: shake at frame %lu: [%s] %s, %s\n", frame, mods_list[i]->folder,
                mods_list[i]->on ? "on" : "off", khr_mods_when(i) ? khr_mods_when(i) : "no change");
    }
    khr_mods_apply();
}
