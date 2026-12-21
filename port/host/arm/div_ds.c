/* Integer division as the DS does it, for the ARM builds (the Vita, armhf Linux). The game's `/`
 * and `%` become calls to libgcc's __aeabi_* routines (the Cortex-A9 has no divide instruction), which give 0 for a zero
 * divisor; mwcc's runtime gives the dividend as the quotient and 0 as the remainder
 * (host/linux/div_fixup.c, hal/msl_rt.c). The game's objects are linked with --wrap for these
 * four, so they come here first. */
extern int __real___aeabi_idiv(int a, int b);
extern unsigned int __real___aeabi_uidiv(unsigned int a, unsigned int b);
extern long long __real___aeabi_idivmod(int a, int b);
extern unsigned long long __real___aeabi_uidivmod(unsigned int a, unsigned int b);

int __wrap___aeabi_idiv(int a, int b)
{
    if (b == 0)
        return a;
    if (b == -1)
        return (int)(0u - (unsigned int)a); /* INT_MIN / -1 = INT_MIN */
    return __real___aeabi_idiv(a, b);
}

unsigned int __wrap___aeabi_uidiv(unsigned int a, unsigned int b)
{
    if (b == 0)
        return a;
    return __real___aeabi_uidiv(a, b);
}

/* quotient in r0, remainder in r1: a 64-bit return value */
long long __wrap___aeabi_idivmod(int a, int b)
{
    if (b == 0)
        return (long long)(unsigned int)a;
    if (b == -1)
        return (long long)(0u - (unsigned int)a);
    return __real___aeabi_idivmod(a, b);
}

unsigned long long __wrap___aeabi_uidivmod(unsigned int a, unsigned int b)
{
    if (b == 0)
        return a;
    return __real___aeabi_uidivmod(a, b);
}
