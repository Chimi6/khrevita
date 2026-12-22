/* The sound channels' integer rendering (port/sound/channels.c, khr_sound_hw_render_linear: ARM) against the float
 * one it stands in for: the same channel state after every block, and outputs within a few steps of 65536,
 * for PCM8, PCM16 and ADPCM, looped and one-shot, at many rates. Elsewhere there is nothing to compare. Our own code. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../sound/channels.h"

#if defined(__ARM_NEON)
static uint32_t data[4096];

static const uint8_t *memory(uint32_t address, int channel)
{
    (void)channel;
    return (const uint8_t *)data + address;
}

int main(void)
{
    static KhrSoundHw a, b;
    int run, k, block, failed = 0, runs = 0;
    double worst = 0;
    srand(7);
    for (run = 0; run < 600; run++) {
        const int format = run % 3, loop = 1 + run / 3 % 2;
        const uint32_t pnt = (uint32_t)(rand() % 200), len = 4 + (uint32_t)(rand() % 600);
        const uint32_t timer = 0x10000u - (uint32_t)(150 + rand() % 3000);
        KhrSoundHw *hw[2] = {&a, &b};
        for (k = 0; k < 4096; k++)
            data[k] = (uint32_t)rand() * 2654435761u;
        data[0] = (data[0] & 0xffffu) | (uint32_t)(rand() % 89) << 16; /* an ADPCM header */
        for (k = 0; k < 2; k++) {
            khr_sound_hw_reset(hw[k], memory);
            khr_sound_hw_write(hw[k], 4, 4, 0);
            khr_sound_hw_write(hw[k], 8, 2, timer);
            khr_sound_hw_write(hw[k], 0xa, 2, pnt);
            khr_sound_hw_write(hw[k], 0xc, 4, len);
            khr_sound_hw_write(hw[k], 0, 4, 0x8040007fu | (uint32_t)loop << 27 | (uint32_t)format << 29);
        }
        for (block = 0; block < 40; block++) {
            uint32_t counts[512];
            float x[512];
            int16_t y[512];
            const int n = 1 + rand() % 512;
            for (k = 0; k < n; k++)
                counts[k] = 349 + (uint32_t)(rand() & 1);
            khr_sound_hw_render_channel(&a, 0, counts, n, 2, x);
            khr_sound_hw_render_linear(&b, 0, counts, n, y);
            for (k = 0; k < n; k++) {
                const double off = fabs((double)x[k] - y[k]);
                worst = off > worst ? off : worst;
            }
            if (memcmp(&a.channels[0], &b.channels[0], sizeof a.channels[0]) != 0) {
                printf("run %d (format %d, repeat %d) block %d: the channel's state differs\n", run, format, loop, block);
                failed++;
                break;
            }
        }
        runs++;
    }
    if (worst > 9.0)
        failed++;
    printf("sound_test: %d sounds, largest difference %.2f of 65536, %s\n", runs, worst, failed ? "FAILED" : "ok");
    return failed != 0;
}
#else
int main(void)
{
    printf("sound_test: no NEON here, nothing to compare\n");
    return 0;
}
#endif
