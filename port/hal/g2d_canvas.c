/* NitroSystem G2D's 1D OBJ character canvas, two routines with no US C unit (their inline CLZ keeps them from
 * matching). From the decomp's EU sources (eu/libs/nns/g2d/calls/GetCharIndex1D.c, NNS_G2dCharCanvasInitForOBJ1D.c;
 * the US code is the same instruction for instruction), with the compiler's CLZ. */
#include "hal.h"

typedef struct {
    u8 widthShift, heightShift; /* log2 of an OBJ's size in characters */
} ObjectSize;

extern const u32 data_020530b4[8];  /* ObjectSize [4][4]: the largest OBJ in an area of 2^h by 2^w characters */
extern void *const data_020530a8[3]; /* the canvas's draw, clear and clear-area routines */
extern void func_020178e8(void *canvas, void *base, int width, int height, int bpp, const void *vtable, u32 param);

static const ObjectSize *largest_object(int width, int height)
{
    int w = width >= 8 ? 3 : 31 - (width ? __builtin_clz((u32)width) : 32);
    int h = height >= 8 ? 3 : 31 - (height ? __builtin_clz((u32)height) : 32);
    return (const ObjectSize *)data_020530b4 + h * 4 + w;
}

/* The character number of (x, y) in an area made of OBJs as large as fit, each with its characters in a row (1D). */
u32 func_02016cac(u32 x, u32 y, u32 areaWidth, u32 areaHeight, u32 widthShift, u32 heightShift)
{
    u32 index = 0;
    for (;;) {
        const u32 wide = ~0u << widthShift, high = ~0u << heightShift;
        const u32 w = areaWidth & wide, h = areaHeight & high;
        const ObjectSize *next;
        if (h <= y) {
            index += areaWidth * h;
            y -= h;
            areaHeight -= h;
            if (w <= x) {
                index += areaHeight * w;
                x -= w;
                areaWidth -= w;
            } else {
                areaWidth = w;
            }
        } else if (w <= x) {
            index += w * h;
            x -= w;
            areaWidth -= w;
            areaHeight = h;
        } else {
            return index + (y & high) * w + ((x & wide) << heightShift) + ((y & ~high) << widthShift) + (x & ~wide);
        }
        next = largest_object((int)areaWidth, (int)areaHeight);
        widthShift = next->widthShift;
        heightShift = next->heightShift;
    }
}

/* NNS_G2dCharCanvasInitForOBJ1D */
void func_02017a58(void *canvas, void *base, int width, int height, int bpp)
{
    const ObjectSize *size = largest_object(width, height);
    func_020178e8(canvas, base, width, height, bpp, data_020530a8, size->widthShift | (u32)size->heightShift << 8);
}
