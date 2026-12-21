/* Integer division as the DS does it, for the x86 build. The game's C divides
 * with `/` and `%`, which mwcc turns into calls to the CodeWarrior runtime
 * (_s32_div_f, _u32_div_f): by zero they return at once with the dividend as the
 * quotient and 0 as the remainder (r0 and r1 as they came in), and INT_MIN / -1 gives INT_MIN remainder 0 (port/hal/msl_rt.c).
 * GCC emits the x86 `div`/`idiv` instruction instead, which traps (SIGFPE, #DE)
 * on both. khr_div_fixup is called from the SIGFPE handler: it decodes the
 * faulting instruction (F7 /6 div, F7 /7 idiv, 32-bit; F6 /6, /7 8-bit), writes
 * the DS result into the registers and steps over the instruction.
 *
 * The Vita's ARM (no hardware divide; libgcc's division returns 0 for a zero
 * divisor) does not need this. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <signal.h>
#include <stdint.h>
#include <ucontext.h>

#if defined(__i386__)

static uint32_t *reg32(ucontext_t *uc, int r)
{
    static const int map[8] = {REG_EAX, REG_ECX, REG_EDX, REG_EBX, REG_ESP, REG_EBP, REG_ESI, REG_EDI};
    /* the trapping instruction's ESP is the user one, REG_UESP */
    return (uint32_t *)&uc->uc_mcontext.gregs[r == 4 ? REG_UESP : map[r]];
}

/* Decodes the ModRM operand at p: its address (or register) and the bytes it
 * takes. Returns 0 if the form is not handled. */
static int operand(ucontext_t *uc, const uint8_t *p, int byte, uint32_t *value, int *len)
{
    uint8_t modrm = p[0];
    int mod = modrm >> 6, rm = modrm & 7, n = 1;
    uint32_t addr = 0;
    if (mod == 3) {
        if (byte)
            *value = rm < 4 ? (*reg32(uc, rm) & 0xff) : ((*reg32(uc, rm - 4) >> 8) & 0xff);
        else
            *value = *reg32(uc, rm);
        *len = 1;
        return 1;
    }
    if (rm == 4) { /* SIB */
        uint8_t sib = p[1];
        int scale = sib >> 6, index = (sib >> 3) & 7, base = sib & 7;
        n = 2;
        if (base == 5 && mod == 0) {
            addr = *(const uint32_t *)(p + n);
            n += 4;
        } else {
            addr = *reg32(uc, base);
        }
        if (index != 4)
            addr += *reg32(uc, index) << scale;
    } else if (rm == 5 && mod == 0) {
        addr = *(const uint32_t *)(p + 1);
        n = 5;
    } else {
        addr = *reg32(uc, rm);
    }
    if (mod == 1) {
        addr += (uint32_t)(int32_t)(int8_t)p[n];
        n += 1;
    } else if (mod == 2) {
        addr += *(const uint32_t *)(p + n);
        n += 4;
    }
    *value = byte ? *(const uint8_t *)(uintptr_t)addr : *(const uint32_t *)(uintptr_t)addr;
    *len = n;
    return 1;
}

int khr_div_fixup(void *ctx)
{
    ucontext_t *uc = ctx;
    const uint8_t *ip = (const uint8_t *)(uintptr_t)uc->uc_mcontext.gregs[REG_EIP];
    uint32_t divisor, *eax = reg32(uc, 0), *edx = reg32(uc, 2);
    int byte, sign, len;
    if (ip[0] != 0xf7 && ip[0] != 0xf6)
        return 0;
    byte = ip[0] == 0xf6;
    sign = ((ip[1] >> 3) & 7) == 7;
    if (((ip[1] >> 3) & 7) != 6 && !sign)
        return 0;
    if (!operand(uc, ip + 1, byte, &divisor, &len))
        return 0;
    if (byte) {
        uint32_t ax = *eax & 0xffff;
        /* zero: quotient the dividend's low byte, remainder 0; overflow: as wrapped */
        uint32_t q = ax & 0xff, r = 0;
        if (divisor != 0) {
            q = sign ? (uint32_t)((int16_t)ax / (int8_t)divisor) : ax / divisor;
            r = sign ? (uint32_t)((int16_t)ax % (int8_t)divisor) : ax % divisor;
        }
        *eax = (*eax & ~0xffffu) | (q & 0xff) | (r & 0xff) << 8;
    } else if (divisor == 0) {
        /* the DS's runtime divides the low word (the C operand): quotient the
         * dividend, remainder 0 */
        *edx = 0;
    } else if (sign) {
        /* only INT_MIN / -1 (or a 64-bit dividend too large) gets here */
        int64_t n = (int64_t)((uint64_t)*edx << 32 | *eax);
        int32_t d = (int32_t)divisor;
        *eax = (uint32_t)(n / d);
        *edx = (uint32_t)(n % d);
    } else {
        uint64_t n = (uint64_t)*edx << 32 | *eax;
        *eax = (uint32_t)(n / divisor);
        *edx = (uint32_t)(n % divisor);
    }
    uc->uc_mcontext.gregs[REG_EIP] += 1 + len;
    return 1;
}

#else

int khr_div_fixup(void *ctx)
{
    (void)ctx;
    return 0;
}

#endif
