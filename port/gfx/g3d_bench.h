/* The geometry engine on a recorded command stream (g3d_bench.c). Our own code. */
#ifndef KHR_GFX_G3D_BENCH_H
#define KHR_GFX_G3D_BENCH_H

#include <stdint.h>
#include <stdio.h>

#include "g3d.h"

/* The whole file in memory (free it), NULL if it cannot be read. */
void *khr_g3d_bench_load(const char *path, uint32_t *size);

/* Replays the recording in plain C and with NEON, compares every list's hash, then (with `now_ms`) times
 * `reps` replays of each and reports the best per VBlank on `out`; then, with `each`, replays it once more
 * calling `each` with every list shown (the renderer's work measured on the same lists). 0: NEON and C gave
 * the same lists; 1: they differ; -1: not a recording. */
int khr_g3d_bench(const void *data, uint32_t size, int reps, double (*now_ms)(void), FILE *out,
                  void (*each)(const KhrG3dList *shown, void *arg), void *arg);

#endif
