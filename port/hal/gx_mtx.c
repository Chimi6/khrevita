/* NitroSDK GX FIFO helpers and MTX routines kept as assembly in the decomp.
 * Matrices are fx32 (1.0 = 0x1000), row-major, as the assembly stores them.
 * Our own C, from the assembly. */
#include "hal.h"

#include <string.h>

#include "khr_runtime.h"

#define FX_ONE 0x1000

/* Words written to the geometry FIFO (GXFIFO 0x04000400 and the command ports) go to the geometry
 * engine (render/khr_gx.c). */
void GXi_NopClearFifo128__02006d4c(void *dest)
{
    static const u32 zeros[128];
    if (!khr_gx_block(dest, zeros, 128, 1))
        khr_gx_block((void *)0x04000400u, zeros, 128, 1);
}

void GX_SendFifo48B_01ffa1c4(void *src, void *dst)
{
    if (!khr_gx_block(dst, src, 12, 0))
        khr_gx_block((void *)0x04000400u, src, 12, 1);
}

void MTX_Identity22__02005930(s32 *m)
{
    m[0] = FX_ONE; m[1] = 0;
    m[2] = 0; m[3] = FX_ONE;
}

void MTX_Identity33__01ff90ec(s32 *m)
{
    memset(m, 0, 9 * 4);
    m[0] = m[4] = m[8] = FX_ONE;
}

void MTX_Identity43__01ff9480(s32 *m)
{
    memset(m, 0, 12 * 4);
    m[0] = m[4] = m[8] = FX_ONE;
}

void MTX_Identity44__020059a8(s32 *m)
{
    memset(m, 0, 16 * 4);
    m[0] = m[5] = m[10] = m[15] = FX_ONE;
}

void MTX_Copy33To43_01ff9110(const s32 *src, s32 *dst)
{
    memmove(dst, src, 9 * 4);
    dst[9] = dst[10] = dst[11] = 0;
}

/* Named a copy in the decomp, but the assembly transposes: dst row i is src column i (the 3x3 part),
 * NitroSDK's MTX_Transpose43To33. The camera's view axes and the view-frustum tests take the camera's
 * axes from the view matrix this way (boot log stop 94). */
void MTX_Transpose43To33_01ff913c(const s32 *src, s32 *dst)
{
    s32 t[9];
    int r, c;
    for (r = 0; r < 3; r++)
        for (c = 0; c < 3; c++)
            t[r * 3 + c] = src[c * 3 + r];
    memcpy(dst, t, sizeof t);
}

void MTX_Copy43To44__01ff94a8(const s32 *src, s32 *dst)
{
    s32 t[16];
    int r;
    for (r = 0; r < 4; r++) {
        t[r * 4 + 0] = src[r * 3 + 0];
        t[r * 4 + 1] = src[r * 3 + 1];
        t[r * 4 + 2] = src[r * 3 + 2];
        t[r * 4 + 3] = r == 3 ? FX_ONE : 0;
    }
    memcpy(dst, t, sizeof t);
}

void MTX_Copy44To43__020059d4(const s32 *src, s32 *dst)
{
    s32 t[12];
    int r;
    for (r = 0; r < 4; r++) {
        t[r * 3 + 0] = src[r * 4 + 0];
        t[r * 3 + 1] = src[r * 4 + 1];
        t[r * 3 + 2] = src[r * 4 + 2];
    }
    memcpy(dst, t, sizeof t);
}

void MTX_RotX43__01ff9510(s32 *m, s32 s, s32 c)
{
    m[0] = FX_ONE; m[1] = 0; m[2] = 0;
    m[3] = 0; m[4] = c; m[5] = s;
    m[6] = 0; m[7] = -s; m[8] = c;
    m[9] = 0; m[10] = 0; m[11] = 0;
}

void MTX_RotY33__01ff923c(s32 *m, s32 s, s32 c)
{
    m[0] = c; m[1] = 0; m[2] = -s;
    m[3] = 0; m[4] = FX_ONE; m[5] = 0;
    m[6] = s; m[7] = 0; m[8] = c;
}

void MTX_RotY43__01ff9530(s32 *m, s32 s, s32 c)
{
    m[0] = c; m[1] = 0; m[2] = -s;
    m[3] = 0; m[4] = FX_ONE; m[5] = 0;
    m[6] = s; m[7] = 0; m[8] = c;
    m[9] = 0; m[10] = 0; m[11] = 0;
}

void MTX_RotZ33__01ff9258(s32 *m, s32 s, s32 c)
{
    m[0] = c; m[1] = s; m[2] = 0;
    m[3] = -s; m[4] = c; m[5] = 0;
    m[6] = 0; m[7] = 0; m[8] = FX_ONE;
}
