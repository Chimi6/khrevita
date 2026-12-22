/* MATH_QSort (func_0200dc38, original assembly): quicksort of `num` elements of `width` bytes. Not stable, so equal
 * elements must end up where the DS puts them: the pivot, the scans, the swaps and the order in which the parts are
 * taken follow the assembly's. ov059 sorts the shooter stages' effects by depth with it (EffectGroup_Draw_020cda14).
 * The caller's work buffer is not needed: the smaller part is always taken first, so 32 pending parts are enough. */
#include "hal.h"

typedef s32 (*QSortCompare)(void *a, void *b);

static void swap(u8 *a, u8 *b, u32 width)
{
    while (width--) {
        u8 t = *a;
        *a++ = *b;
        *b++ = t;
    }
}

void func_0200dc38(void *head, u32 num, u32 width, QSortCompare compare, void *work)
{
    struct { u8 *left, *right; } part[33], low, high;
    int parts = 0, shift;
    (void)work;
    if ((s32)num <= 1)
        return;
    shift = 32 - __builtin_clz(width);
    part[parts].left = head;
    part[parts++].right = (u8 *)head + (num - 1) * width;
    while (parts) {
        u8 *left = part[--parts].left, *right = part[parts].right, *l, *r;
        u32 span = right - left;
        if (span == width) {
            if (compare(left, right) > 0)
                swap(left, right, width);
            continue;
        }
        /* the pivot waits in the leftmost place */
        swap(left + (span >> shift) * width, left, width);
        l = left + width;
        r = right;
        do {
            while (l < right && compare(l, left) < 0)
                l += width;
            while (compare(r, left) > 0)
                r -= width;
            if (l >= r)
                break;
            swap(l, r, width);
            l += width;
            r -= width;
        } while (l <= r);
        swap(left, r, width);

        low.left = left;
        low.right = r - width;
        high.left = r + width;
        high.right = right;
        /* the longer part waits; a part of one element or none is done */
        if (r - left > right - r) {
            if (low.left < low.right)
                part[parts].left = low.left, part[parts++].right = low.right;
            if (high.left < high.right)
                part[parts].left = high.left, part[parts++].right = high.right;
        } else {
            if (high.left < high.right)
                part[parts].left = high.left, part[parts++].right = high.right;
            if (low.left < low.right)
                part[parts].left = low.left, part[parts++].right = low.right;
        }
    }
}
