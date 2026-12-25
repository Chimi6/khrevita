/* A session driven from stdin (debugging; docs/port/input_scripts.md "Live sessions"): KHR_LIVE=1.
 *
 * Whenever the last command has run out the game prints "LIVE <frame>" on stderr and waits for a line on stdin:
 *     hold N KEYS             hold KEYS ("A+LEFT", "-" for none) for N frames, this one included, then ask again
 *     state [mesh]            the lines of KHR_TRACE_PLAYER and KHR_TRACE_ACTORS now; with every collision face
 *     probe X0 X1 Z0 Z1 Y S   floor heights under that box from height Y on a grid of S units (FLR lines)
 *     warp X Y Z              put Sora there (not a play-through from then on: a script cannot do it)
 *     teleport WARP           a warp as KHR_TELEPORT writes it (FRAME:X,Y,Z): a script with that # env line plays the same
 *     bits B/W                session bits (hexadecimal number, width) as "BITS <b>/<w> <value>"
 *     photo POLLS             photo mode, its camera moved at random for so many polls (as KHR_PHOTO=FRAME:POLLS)
 *     dump                    this frame's picture (to KHR_DUMP_DIR)
 *     quit                    leave (so does the end of stdin)
 * Only "hold" moves time on. The buttons add to KHR_INPUT's, so a script can lead up to the place, and on the fast
 * clock the same holds written as a script play the same way: a program that looks and decides (tools/floorbot.py)
 * leaves a script that needs neither. */
#include "khr_runtime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../render/khr_photo.h"
#include "../render/khr_script.h"

int khr_live_on(void)
{
    static int on = -1;
    if (on < 0)
        on = getenv("KHR_LIVE") != NULL && atoi(getenv("KHR_LIVE")) != 0;
    return on;
}

unsigned int khr_live_keys(unsigned long frame)
{
    static unsigned long until;
    static unsigned int keys;
    char line[256], word[64];
    unsigned int bit, width;
    extern unsigned int ReadSessionPackedBits_02064574(int bit, unsigned int width);
    if (!khr_live_on())
        return 0;
    while (frame >= until) {
        unsigned long n;
        double b[6];
        fprintf(stderr, "LIVE %lu\n", frame);
        fflush(stderr);
        if (!fgets(line, sizeof line, stdin) || !strncmp(line, "quit", 4)) {
            fprintf(stderr, "khrevita: live session over (frame %lu)\n", frame);
            exit(0);
        }
        if (sscanf(line, "hold %lu %63s", &n, word) == 2 && n > 0) {
            until = frame + n;
            keys = khr_script_parse_keys(word, word + strlen(word));
        } else if (!strncmp(line, "state", 5)) {
            khr_trace_now(strstr(line, "mesh") != NULL);
        } else if (sscanf(line, "probe %lf %lf %lf %lf %lf %lf", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) == 6) {
            khr_trace_probe(b[0], b[1], b[2], b[3], b[4], b[5]);
        } else if (sscanf(line, "warp %lf %lf %lf", &b[0], &b[1], &b[2]) == 3) {
            khr_trace_warp(b);
        } else if (sscanf(line, "teleport %63s", word) == 1) {
            khr_trace_teleport(word);
        } else if (sscanf(line, "bits %x/%u", &bit, &width) == 2) {
            fprintf(stderr, "BITS %x/%u %u\n", bit, width, ReadSessionPackedBits_02064574((int)bit, width));
        } else if (sscanf(line, "photo %lu", &n) == 1) {
            snprintf(word, sizeof word, "%lu:%lu", frame + 1, n);
            khr_photo_add(word);
        } else if (!strncmp(line, "dump", 4)) {
            khr_display_dump_now();
        } else {
            fprintf(stderr, "khrevita: live session: what is \"%.*s\"?\n", (int)strcspn(line, "\n"), line);
        }
    }
    return keys;
}
