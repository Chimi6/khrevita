/* build/linux/qsort_test: func_0200dc38 sorts any element width, with duplicates, and calls the comparison only on
 * elements of the array. */
#include "hal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void func_0200dc38(void *head, u32 num, u32 width, s32 (*compare)(void *, void *), void *work);

static u8 data[600 * 12], *data_end;
static u32 width;

static s32 compare(void *a, void *b)
{
    if ((u8 *)a < data || (u8 *)a >= data_end || (u8 *)b < data || (u8 *)b >= data_end) {
        fprintf(stderr, "qsort_test: compared outside the array\n");
        exit(1);
    }
    return (s32)*(u8 *)a - (s32)*(u8 *)b;
}

int main(void)
{
    static const u32 widths[] = {1, 3, 4, 8, 12};
    unsigned int w, num, round, i, seed = 1;
    for (w = 0; w < 5; w++)
        for (num = 0; num < 600; num += num < 40 ? 1 : 93)
            for (round = 0; round < 20; round++) {
                u32 before = 0, after = 0;
                width = widths[w];
                data_end = data + num * width;
                for (i = 0; i < num * width; i++) {
                    seed = seed * 1103515245u + 12345u;
                    data[i] = (u8)((seed >> 16) % (round % 4 == 0 ? 3 : 200));
                    before += data[i] * (i % width + 1);
                }
                func_0200dc38(data, num, width, compare, NULL);
                for (i = 0; i < num * width; i++)
                    after += data[i] * (i % width + 1);
                for (i = 1; i < num; i++)
                    if (compare(data + (i - 1) * width, data + i * width) > 0)
                        before = ~after;
                if (before != after) {
                    fprintf(stderr, "qsort_test: width %u, %u elements: wrong order or contents\n", width, num);
                    return 1;
                }
            }
    printf("qsort_test: ok\n");
    return 0;
}
