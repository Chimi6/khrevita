/* The MobiClip movie player's native pieces (ov022).
 *
 * The game copies a position-independent ARM payload (data_ov022_020b0ba0,
 * 0x659c bytes, no C) into its decoder cache arena and calls it once per video
 * frame through the pointer the decoder keeps at +0x38, with the frame state
 * kept at +0x34 (DecodeMovieFrameIntoRing). Natively that pointer is the
 * portable decoder from khdays-decomp (mobiclip_frame_core.cpp, the same
 * MobiClip version and the same 0x454-byte state: Re:coded's movies are
 * "MODSN3", 256x160, with kind-3 ADPCM sound like Days'). Its coefficient
 * tables are the game's (ov022 0x020aeaa0 and 0x020ac9a0, filled from the ROM
 * by khr_romfill.c; no data unit has them yet).
 *
 * func_ov022_020aa2e0 is MobiClip_BlitRows (original hand-written ARM), C
 * written from the reference in its decomp unit
 * (src/ov022/asm/func_ov022_020aa300_020aa2e0.c).
 *
 * KHR_MOVIE=skip ends every movie at its first frame, as if it had played to
 * the end (the stream reports no further frame). */
#include "mobiclip_frame_core.h"

#include <stdlib.h>
#include <string.h>

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

static int movie_decode(MobiClipDecoderState *state)
{
    return MobiClip_DecodeFrameCore(state);
}

static int movie_skip(void)
{
    static int skip = -1;
    if (skip < 0) {
        const char *v = getenv("KHR_MOVIE");
        skip = v && strcmp(v, "skip") == 0;
    }
    return skip;
}

/* getCachedMovieDecoderCode (get_cached_movie_decoder_code_020aa8fc): the
 * payload's entry, which the decoder stores at +0x38 and calls. The payload is
 * not copied to the cache arena (nothing runs it). */
void *get_cached_movie_decoder_code_020aa8fc(void)
{
    return (void *)movie_decode;
}

/* MobiClip_BlitRows (func_ov022_020aa2e0): one decoded YCoCg frame to 15-bit
 * pixels, two rows a pass. view: luma, chroma, dest, dest stride in bytes,
 * width in pixels, height in rows, saturation table (indexed from +0x100). */
void func_ov022_020aa2e0(const u32 *view)
{
    const u8 *luma = (const u8 *)view[0];
    const u8 *chroma = (const u8 *)view[1];
    u8 *dest = (u8 *)view[2];
    const u32 stride = view[3];
    const int width = (int)view[4];
    int rows = (int)view[5];
    const u8 *table = (const u8 *)view[6] + 0x100;
    u16 *row0 = (u16 *)dest;
    u16 *row1 = (u16 *)(dest + stride);
    const int luma_gap = 0x200 - width;
    const int chroma_gap = 0x100 - (width >> 1);
    const int dest_gap = (int)(stride - (u32)width); /* in pixels, as the >> 1 of the bytes */

    do {
        int x = width;
        do {
            int co = chroma[0] - 0x80;
            int cg = chroma[0x80] - 0x80;
            const u8 *g = table + cg;
            const u8 *r = table + co - cg;
            const u8 *b = r - co * 2;
            int y00 = luma[0], y01 = luma[1] - 4;
            int y10 = luma[0x100] - 4, y11 = luma[0x101];
#define PIX(l) (u16)(0x8000u | r[l] | (u32)g[l] << 5 | (u32)b[l] << 10)
            chroma++;
            luma += 2;
            *row0++ = PIX(y00);
            *row0++ = PIX(y01);
            *row1++ = PIX(y10);
            *row1++ = PIX(y11);
#undef PIX
            x -= 2;
        } while (x > 0);
        luma += luma_gap;
        chroma += chroma_gap;
        row0 += dest_gap;
        row1 += dest_gap;
        rows -= 2;
    } while (rows > 0);
}
