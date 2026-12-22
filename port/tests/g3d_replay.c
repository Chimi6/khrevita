/* Replays recorded geometry-engine command streams (KHR_G3D_RECORD, gfx/g3d.h) and checks that the NEON
 * arithmetic gives the same lists as the plain C, bit for bit; with --time, also how long each takes.
 *   g3d_replay [--time N] <recording>...      exit 0 when every recording's lists are the same both ways
 * Without NEON (x86) both runs are the C path: the check then only replays. The recordings hold game data
 * (vertices from the ROM): they stay in build/ or outside the repository. Our own code. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../gfx/g3d_bench.h"

static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}

int main(int argc, char **argv)
{
    int i, reps = 0, failed = 0, files = 0;
    for (i = 1; i < argc; i++) {
        uint32_t size;
        void *data;
        int r;
        if (strcmp(argv[i], "--time") == 0 && i + 1 < argc) {
            reps = atoi(argv[++i]);
            continue;
        }
        data = khr_g3d_bench_load(argv[i], &size);
        if (!data) {
            fprintf(stderr, "g3d_replay: cannot read %s\n", argv[i]);
            return 2;
        }
        printf("%s:\n", argv[i]);
        r = khr_g3d_bench(data, size, reps, reps ? now_ms : NULL, stdout, NULL, NULL);
        free(data);
        files++;
        if (r != 0)
            failed++;
    }
    if (files == 0) {
        fprintf(stderr, "usage: g3d_replay [--time N] <recording>...\n");
        return 2;
    }
    printf("%s\n", failed ? "FAILED" : "ok");
    return failed ? 1 : 0;
}
