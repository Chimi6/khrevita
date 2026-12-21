/* The CodeWarrior runtime helpers the game calls by name (original assembly in
 * the ARM9 image): integer division, 64-bit helpers and the soft-float
 * routines. Each is written for the signature its C callers declare, because
 * that decides the native calling convention: soft-float values the callers
 * hold as u32 bit patterns go in and out as integers; those declared float or
 * double use native floating point.
 *
 * _u32_div_f returns the quotient in r0 and the remainder in r1; callers
 * declare it u64 (remainder in the high word) or u32 (quotient only), which is
 * edx:eax natively. Division by zero gives what the DS routines give: they
 * return at once, so the quotient is the dividend and the remainder 0 (the
 * game relies on it: x % 0 must be 0, as in CycleMenuEntry with an empty list). */
#include <math.h>
#include <string.h>

typedef unsigned int u32;
typedef int s32;
typedef unsigned long long u64;
typedef long long s64;

static float f_of(u32 bits) { float f; memcpy(&f, &bits, 4); return f; }
static u32 bits_of(float f) { u32 b; memcpy(&b, &f, 4); return b; }

u64 func_02023fc8(u32 a, u32 b) /* _u32_div_f */
{
    if (b == 0)
        return a; /* quotient a, remainder 0 */
    return ((u64)(a % b) << 32) | (a / b);
}

u64 func_02023dbc(s32 a, s32 b) /* _s32_div_f: quotient r0, remainder r1 */
{
    s32 q, r;
    if (b == 0) {
        q = a;
        r = 0;
    } else if (b == -1) {
        q = (s32)(0u - (u32)a);
        r = 0;
    } else {
        q = a / b;
        r = a % b;
    }
    return ((u64)(u32)r << 32) | (u32)q;
}

/* 64-bit division (one routine with two entries each on the DS): by zero the
 * dividend comes back unchanged. Callers that declare (u64, u32, 0) pass the
 * same stack image as (u64, u64). */
u64 func_02023d54(u64 a, u64 b) /* _ll_udiv */
{
    return b ? a / b : a;
}

u64 func_arm9_02023d60(u64 a, u64 b) /* _ull_mod, second entry of _ll_udiv */
{
    return b ? a % b : a;
}

s64 func_02023b94(s64 a, s64 b) /* _ll_mod: the remainder has the dividend's sign */
{
    if (b == 0)
        return a;
    if (b == -1)
        return 0;
    return a % b;
}

s64 func_arm9_02023ba4(s64 a, s64 b) /* _ll_div, second entry of _ll_mod */
{
    if (b == 0)
        return a;
    if (b == -1)
        return (s64)(0 - (u64)a);
    return a / b;
}

s64 func_02023d9c(s64 a, s64 b) /* _ll_mul */
{
    return (s64)((u64)a * (u64)b);
}

double func_02022e20(double a, double b) { return a - b; } /* _dsub */
float func_02023538(double x) { return (float)x; }        /* _d2f */
double func_0202363c(int v) { return (double)v; }          /* _dflt */
u32 func_02023a98(s32 v) { return bits_of((float)v); }     /* _fflt */
int func_020241ac(u32 v) { return (int)f_of(v); }          /* _ffix */
double func_0202426c(double x) { return sqrt(x); }         /* sqrt */
u32 func_02024408(u32 a, u32 b) { return bits_of(f_of(a) * f_of(b)); } /* _fmul */
u32 func_020245e8(u32 a, u32 b) { return bits_of(f_of(a) + f_of(b)); } /* _fadd */
u32 func_02024818(u32 a, u32 b) { return bits_of(f_of(a) - f_of(b)); } /* _fsub */
