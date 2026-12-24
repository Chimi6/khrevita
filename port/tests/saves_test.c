/* The save's backups (runtime/khr_saves.c): kept, in order, no more than KHR_SAVES, and gone back to. Works in the folder it is given. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "khr_saves.h"

static int failed;
#define CHECK(c) ((c) ? (void)0 : (void)(failed++, printf("line %d: %s\n", __LINE__, #c)))
enum { SIZE = 65536 };
static unsigned char data[SIZE], back[SIZE + 1];

static int file_is(const char *path, int value)
{
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(back, 1, sizeof back, f) : 0;
    if (f)
        fclose(f);
    return n == SIZE && back[0] == value && back[SIZE - 1] == value;
}

static void save_as(const char *path, int value)
{
    FILE *f = fopen(path, "wb");
    memset(data, value, SIZE);
    if (!f || fwrite(data, 1, SIZE, f) != SIZE)
        CHECK(!"written");
    if (f)
        fclose(f);
}

int main(int argc, char **argv)
{
    char dir[400], save[450], cmd[500], other[600];
    int i;
    FILE *f;
    snprintf(dir, sizeof dir, "%s/saves_test.d", argc > 1 ? argv[1] : ".");
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
    CHECK(system(cmd) == 0 && mkdir(dir, 0755) == 0);
    snprintf(save, sizeof save, "%s/recoded.sav", dir);

    CHECK(khr_saves_look(save) == 0 && khr_saves_count() == 0 && !*khr_saves_title(0));
    CHECK(!khr_saves_restore(save, 0, data, SIZE));
    memset(data, 0xff, SIZE);
    CHECK(!khr_saves_keep(save, data, SIZE)); /* a blank chip is no save */
    memset(data, 1, SIZE);
    CHECK(khr_saves_keep(save, data, SIZE) && !khr_saves_keep(save, data, SIZE)); /* the same again: once */
    CHECK(khr_saves_look(save) == 1 && strchr(khr_saves_title(0), ':') && strchr(khr_saves_title(0), ','));

    /* what is not ours in the folder stays and is not listed */
    snprintf(other, sizeof other, "%s/recoded_backups/my own.sav", dir);
    save_as(other, 77);
    for (i = 2; i <= 12; i++) {
        memset(data, i, SIZE);
        CHECK(khr_saves_keep(save, data, SIZE));
    }
    CHECK(khr_saves_look(save) == KHR_SAVES && file_is(other, 77));

    /* the newest first: 12, 11 ... 5; the oldest gone back to, while what there was is kept */
    save_as(save, 50);
    CHECK(khr_saves_restore(save, KHR_SAVES - 1, data, SIZE) && file_is(save, 5));
    CHECK(khr_saves_look(save) == KHR_SAVES);
    CHECK(khr_saves_restore(save, 0, data, SIZE) && file_is(save, 50));
    khr_saves_look(save);
    CHECK(khr_saves_restore(save, 2, data, SIZE) && file_is(save, 11));

    /* a clock set back does not make a new one the oldest; one cut short is not gone back to */
    snprintf(other, sizeof other, "%s/recoded_backups/0900_2031-01-01_10-00.sav", dir);
    save_as(other, 90);
    memset(data, 91, SIZE);
    CHECK(khr_saves_keep(save, data, SIZE) && khr_saves_look(save) == KHR_SAVES && !strcmp(khr_saves_title(1), "Jan 1, 10:00"));
    save_as(save, 60);
    if ((f = fopen(other, "wb")))
        fputs("short", f), fclose(f);
    CHECK(!khr_saves_restore(save, 1, data, SIZE) && file_is(save, 60));
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
    CHECK(system(cmd) == 0);
    printf(failed ? "saves_test: %d failed\n" : "saves_test: ok\n", failed);
    return failed != 0;
}
