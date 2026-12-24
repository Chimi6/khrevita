/* Copies of the save as it was before each time the game saved (docs/port/layouts.md "Save backups"): the last KHR_SAVES of them in a folder
 * beside it (recoded.sav: recoded_backups/), and going back to one. Named <number>_<date>_<time>.sav: the number tells their order, whatever the
 * console's clock was set to. Each is a whole save file that any emulator reads. Our own code. */
#include "khr_saves.h"

#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

typedef struct {
    unsigned int number;
    char name[64], title[32];
} Kept;
static Kept kept[KHR_SAVES + 1]; /* the newest first */
static int count;

static void folder_of(const char *save, char *out, size_t size)
{
    const size_t n = strlen(save);
    const int cut = n > 4 && !strcmp(save + n - 4, ".sav") ? 4 : 0;
    snprintf(out, size, "%.*s_backups", (int)(n - (size_t)cut), save);
}

static int path_of(const char *save, const char *name, char *out, size_t size)
{
    char folder[512];
    folder_of(save, folder, sizeof folder);
    return (size_t)snprintf(out, size, "%s/%s", folder, name) < size;
}

/* 1 when `name` is one of ours, taken apart */
static int read_name(const char *name, Kept *k)
{
    static const char months[12][4] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    int year, month, day, hour, minute, end = 0;
    if (strlen(name) >= sizeof k->name ||
        sscanf(name, "%u_%d-%d-%d_%d-%d.sav%n", &k->number, &year, &month, &day, &hour, &minute, &end) != 6 || !end || name[end] || month < 1 ||
        month > 12)
        return 0;
    strcpy(k->name, name);
    snprintf(k->title, sizeof k->title, "%s %d, %02d:%02d", months[month - 1], day, hour, minute);
    return 1;
}

int khr_saves_look(const char *save)
{
    char folder[512];
    struct dirent *e;
    DIR *d;
    count = 0;
    folder_of(save, folder, sizeof folder);
    if (!(d = opendir(folder)))
        return 0;
    while ((e = readdir(d)) != NULL) {
        Kept k;
        int i;
        if (!read_name(e->d_name, &k))
            continue;
        for (i = count; i > 0 && kept[i - 1].number < k.number; i--)
            if (i <= KHR_SAVES)
                kept[i] = kept[i - 1];
        if (i <= KHR_SAVES)
            kept[i] = k;
        if (count <= KHR_SAVES)
            count++;
    }
    closedir(d);
    return count;
}

int khr_saves_count(void)
{
    return count < KHR_SAVES ? count : KHR_SAVES;
}

const char *khr_saves_title(int i)
{
    return i >= 0 && i < khr_saves_count() ? kept[i].title : "";
}

/* the whole file, `size` bytes, or NULL */
static uint8_t *read_whole(const char *path, size_t size)
{
    FILE *f = fopen(path, "rb");
    uint8_t *data = f ? malloc(size + 1) : NULL;
    if (data && fread(data, 1, size + 1, f) != size) {
        free(data);
        data = NULL;
    }
    if (f)
        fclose(f);
    return data;
}

static int write_whole(const char *path, const void *data, size_t size)
{
    char tmp[600];
    FILE *f;
    int good;
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (!(f = fopen(tmp, "wb")))
        return 0;
    good = fwrite(data, 1, size, f) == size;
    good &= fclose(f) == 0;
    if (good && rename(tmp, path) == 0)
        return 1;
    remove(tmp);
    return 0;
}

int khr_saves_keep(const char *save, const void *data, unsigned int size)
{
    const uint8_t *bytes = data;
    char folder[512], path[600], name[64];
    const time_t host = time(NULL);
    const struct tm *t = localtime(&host);
    unsigned int i;
    for (i = 0; i < size && bytes[i] == 0xff; i++)
        ;
    if (i == size) /* a blank chip */
        return 0;
    if (khr_saves_look(save) && path_of(save, kept[0].name, path, sizeof path)) {
        uint8_t *last = read_whole(path, size);
        const int same = last && !memcmp(last, data, size);
        free(last);
        if (same)
            return 0;
    }
    folder_of(save, folder, sizeof folder);
    mkdir(folder, 0755);
    snprintf(name, sizeof name, "%04u_%04d-%02d-%02d_%02d-%02d.sav", count ? kept[0].number + 1 : 1, t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
             t->tm_hour, t->tm_min);
    if (!path_of(save, name, path, sizeof path) || !write_whole(path, data, size)) {
        fprintf(stderr, "khrevita: no backup of the save written to %s\n", folder);
        return 0;
    }
    fprintf(stderr, "khrevita: the save before this one kept as %s\n", name);
    /* the oldest beyond KHR_SAVES go, each look finding at most one too many */
    while (khr_saves_look(save) > KHR_SAVES)
        if (!path_of(save, kept[KHR_SAVES].name, path, sizeof path) || remove(path) != 0)
            break;
    return 1;
}

int khr_saves_restore(const char *save, int i, const void *now, unsigned int size)
{
    char path[600];
    uint8_t *data;
    int good;
    if (i < 0 || i >= khr_saves_count() || !path_of(save, kept[i].name, path, sizeof path) || !(data = read_whole(path, size)))
        return 0;
    khr_saves_keep(save, now, size); /* (read before: this one may push the oldest out) */
    good = write_whole(save, data, size);
    fprintf(stderr, "khrevita: %s %s\n", good ? "went back to the save" : "could not go back to", path);
    free(data);
    return good;
}
