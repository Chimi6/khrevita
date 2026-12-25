/* Tests of the input script parser (render/khr_script.c): steps, periods, more than the old 512-step limit,
 * and the include directive with its frame offset. Writes its files under the folder given as argument 1
 * (default: the current folder). */
#include "../render/khr_script.h"
#include "khr_runtime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #c);                                      \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static void write_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (!f) {
        perror(path);
        exit(2);
    }
    fputs(text, f);
    fclose(f);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    char sub[400];
    char main_path[512], inc_path[512], big_path[512], cmd[600];
    KhrScript sc = {0};
    FILE *f;
    int i;

    /* inline steps, periods and holds */
    khr_script_parse(&sc, "10-20:A;30-50/10*3 B+X;  7 START");
    CHECK(sc.len == 3);
    CHECK(khr_script_keys(&sc, 9) == 0);
    CHECK(khr_script_keys(&sc, 10) == KHR_KEY_A && khr_script_keys(&sc, 20) == KHR_KEY_A);
    CHECK(khr_script_keys(&sc, 7) == KHR_KEY_START);
    CHECK(khr_script_keys(&sc, 32) == (KHR_KEY_B | KHR_KEY_X) && khr_script_keys(&sc, 33) == 0);
    CHECK(khr_script_keys(&sc, 40) == (KHR_KEY_B | KHR_KEY_X) && khr_script_keys(&sc, 51) == 0);
    khr_script_free(&sc);
    khr_script_parse(&sc, "5 RS_UP+A;6 rs_right"); /* the right stick (KHR_HOST_INPUT) */
    CHECK(khr_script_keys(&sc, 5) == (KHR_KEY_RS_UP | KHR_KEY_A) && khr_script_keys(&sc, 6) == KHR_KEY_RS_RIGHT);
    khr_script_free(&sc);
    {
        int x = -1, y = -1;
        khr_script_parse(&sc, "5-15 TOUCH@10,20>110,40;30 TOUCH@7,8;40 A");
        CHECK(khr_script_has_touch(&sc, 0) && !khr_script_touch(&sc, 4, &x, &y) && khr_script_keys(&sc, 40) == KHR_KEY_A);
        CHECK(khr_script_touch(&sc, 10, &x, &y) && x == 60 && y == 30 && khr_script_keys(&sc, 10) == 0);
        CHECK(khr_script_touch(&sc, 30, &x, &y) && x == 7 && y == 8 && !khr_script_touch(&sc, 40, &x, &y));
        khr_script_free(&sc);
        khr_script_parse(&sc, "5 B");
        CHECK(!khr_script_has_touch(&sc, 5));
        khr_script_free(&sc);
        khr_script_parse(&sc, "5-15 RS@-100,0>0,50;8 LS@3,-4;9 A"); /* the sticks */
        CHECK(khr_script_stick(&sc, 10, 2, &x, &y) && x == -50 && y == 25 && !khr_script_stick(&sc, 10, 1, &x, &y));
        CHECK(khr_script_stick(&sc, 8, 1, &x, &y) && x == 3 && y == -4 && !khr_script_stick(&sc, 16, 2, &x, &y));
        CHECK(!khr_script_has_touch(&sc, 5) && !khr_script_touch(&sc, 8, &x, &y) && khr_script_keys(&sc, 9) == KHR_KEY_A);
        khr_script_free(&sc);
    }

    /* far more than 512 steps */
    snprintf(big_path, sizeof big_path, "%s/script_test_big.txt", dir);
    f = fopen(big_path, "w");
    if (!f) {
        perror(big_path);
        return 2;
    }
    for (i = 0; i < 5000; i++)
        fprintf(f, "%d %s\n", i * 2, i & 1 ? "B" : "A");
    fclose(f);
    CHECK(khr_script_load_file(&sc, big_path, 0) == 0);
    CHECK(sc.len == 5000);
    CHECK(khr_script_keys(&sc, 9998) == KHR_KEY_B && khr_script_keys(&sc, 9996) == KHR_KEY_A);
    CHECK(khr_script_keys(&sc, 9997) == 0);
    khr_script_free(&sc);

    /* include, relative to the including file, with an offset (also negative), nested */
    snprintf(sub, sizeof sub, "%s/script_test_sub", dir);
    snprintf(cmd, sizeof cmd, "mkdir -p '%s'", sub);
    if (system(cmd))
        return 2;
    snprintf(main_path, sizeof main_path, "%s/script_test_main.txt", dir);
    snprintf(inc_path, sizeof inc_path, "%s/leg.txt", sub);
    write_file(inc_path, "# a leg\n0-9 RIGHT\n20-40/10*2 A   # comment\n  include deeper.txt 100\n");
    snprintf(inc_path, sizeof inc_path, "%s/deeper.txt", sub);
    write_file(inc_path, "5 L\n");
    write_file(main_path, "1 UP\ninclude script_test_sub/leg.txt 1000\n  include script_test_sub/leg.txt -25\n");
    CHECK(khr_script_load_file(&sc, main_path, 0) == 0);
    CHECK(khr_script_keys(&sc, 1) == KHR_KEY_UP);
    CHECK(khr_script_keys(&sc, 1000) == KHR_KEY_RIGHT && khr_script_keys(&sc, 1009) == KHR_KEY_RIGHT);
    CHECK(khr_script_keys(&sc, 1010) == 0);
    CHECK(khr_script_keys(&sc, 1020) == KHR_KEY_A && khr_script_keys(&sc, 1022) == 0);
    CHECK(khr_script_keys(&sc, 1105) == KHR_KEY_L);
    /* the -25 copy: RIGHT 0-9 dropped wholly; A 20-40/10 -> -5..15, kept in phase: presses at 5 and 15 */
    CHECK(khr_script_keys(&sc, 0) == 0);
    CHECK(khr_script_keys(&sc, 5) == KHR_KEY_A && khr_script_keys(&sc, 6) == KHR_KEY_A && khr_script_keys(&sc, 7) == 0);
    CHECK(khr_script_keys(&sc, 15) == KHR_KEY_A && khr_script_keys(&sc, 16) == 0); /* past the last frame */
    CHECK(khr_script_keys(&sc, 80) == KHR_KEY_L); /* deeper.txt at 5 + 100 - 25 */
    khr_script_free(&sc);

    /* a missing include fails the load */
    write_file(main_path, "include nowhere.txt\n");
    CHECK(khr_script_load_file(&sc, main_path, 0) < 0);
    khr_script_free(&sc);

    if (failures)
        fprintf(stderr, "script_test: %d failures\n", failures);
    else
        printf("script_test: all passed\n");
    return failures != 0;
}
