/* Host storage behind the DS's fixed addresses (docs/port/memory.md).
 *
 * The build rewrites every fixed DS address the game's C uses as a pointer into
 * KHR_HW(address) (tools/gen/redirect.py). For a constant address the macro folds
 * to a constant host address, so it also works in static initializers (tables of
 * VRAM or palette destinations in data units). Addresses outside the modelled
 * regions are returned unchanged and fault if touched, which names them.
 *
 * Regions (host arrays in port/runtime/khr_hw.c):
 *   I/O        0x04000000-0x04001fff (main and sub engine, system registers),
 *              0x04100000-0x04100fff (IPC FIFO receive, card data), others in
 *              0x04xxxxxx folded into a 4 KiB spare page
 *   shared     0x027ff000-0x027fffff and its mirror 0x02fff000-0x02ffffff
 *   DTCM       0x027e0000-0x027e3fff (fixed uses only: arena bounds, IRQ check word)
 *   ITCM       0x01ff8000-0x01ffffff (arena bounds)
 *   palette    0x05000000-0x050007ff (mirrored every 2 KiB)
 *   VRAM       0x06000000 BG-A 512K, 0x06200000 BG-B 128K, 0x06400000 OBJ-A 256K,
 *              0x06600000 OBJ-B 128K, 0x06800000 LCDC 656K = the banks' own storage
 *              (a bank's contents follow it between places: runtime/khr_vram.c)
 *   OAM        0x07000000-0x070007ff (mirrored every 2 KiB)
 */
#ifndef KHR_HW_H
#define KHR_HW_H

/* 64-bit types 4-aligned in structs, as mwcc lays them out (tools/gen/redirect.py) */
typedef long long khr_s64_a4 __attribute__((aligned(4)));
typedef unsigned long long khr_u64_a4 __attribute__((aligned(4)));
typedef double khr_f64_a4 __attribute__((aligned(4)));

/* The arguments after `last` in a variadic function, as the number the decomp computes from &last
 * (tools/gen/redirect.py): the compiler's va_start, whose va_list is one pointer on i386 and ARM. */
#define KHR_VA_U(last)                                                       \
    (__extension__({                                                         \
        __builtin_va_list khr_va_;                                           \
        __builtin_va_start(khr_va_, last);                                   \
        *(unsigned int *)&khr_va_;                                           \
    }))

#define KHR_IO_SIZE 0x4000
#define KHR_SHARED_SIZE 0x1000
#define KHR_DTCM_SIZE 0x4000
#define KHR_ITCM_SIZE 0x8000
#define KHR_PAL_SIZE 0x800
#define KHR_OAM_SIZE 0x800
#define KHR_VRAM_SIZE (0x80000 + 0x20000 + 0x40000 + 0x20000 + 0xa4000)

extern unsigned char khr_hw_io[KHR_IO_SIZE];
extern unsigned char khr_hw_shared[KHR_SHARED_SIZE];
extern unsigned char khr_hw_dtcm[KHR_DTCM_SIZE];
extern unsigned char khr_hw_itcm[KHR_ITCM_SIZE];
extern unsigned char khr_hw_pal[KHR_PAL_SIZE];
extern unsigned char khr_hw_oam[KHR_OAM_SIZE];
extern unsigned char khr_hw_vram[KHR_VRAM_SIZE];

/* The geometry engine's registers, 0x04000400-0x040006a3 (render/khr_gx.c): the command ports and
 * GXFIFO are written, not stored, so each use of one of their addresses hands out its storage word
 * and the store into it reaches the geometry engine at the next use (or the next VBlank); a use of
 * the status and result registers first brings them up to date. Never in a static initialiser
 * (KHR_HW folds to a constant only for other addresses). */
void *khr_gx_reg(unsigned int address);

/* VRAMCNT, 0x04000240-0x04000249 (runtime/khr_vram.c): a use first takes up the bank changes
 * stored so far (banks keep their contents from one place to the next). Never in a static
 * initialiser either. */
void *khr_vram_reg(unsigned int address);

#define KHR_U(a) ((unsigned int)(a))
#define KHR_IN(a, lo, hi) (KHR_U(a) >= (lo) && KHR_U(a) <= (hi))

/* Offset in khr_hw_io: 0x04000000-0x04001fff as is, 0x041xxxxx at 0x2000, the
 * rest of 0x04xxxxxx at 0x3000 (by its low 12 bits). */
#define KHR_IO_OFF(a)                                                         \
    (KHR_U(a) < 0x04002000u ? (KHR_U(a) & 0x1fffu)                            \
     : (KHR_U(a) & 0x00f00000u) == 0x00100000u ? 0x2000u + (KHR_U(a) & 0xfffu) \
                                               : 0x3000u + (KHR_U(a) & 0xfffu))
#define KHR_VRAM_REL(a) (KHR_U(a) - 0x06000000u)
#define KHR_VRAM_OFF(a)                                                     \
    ((KHR_VRAM_REL(a) >> 21) == 0 ? (KHR_VRAM_REL(a) & 0x7ffffu)            \
     : (KHR_VRAM_REL(a) >> 21) == 1 ? 0x80000u + (KHR_VRAM_REL(a) & 0x1ffffu)  \
     : (KHR_VRAM_REL(a) >> 21) == 2 ? 0xa0000u + (KHR_VRAM_REL(a) & 0x3ffffu)  \
     : (KHR_VRAM_REL(a) >> 21) == 3 ? 0xe0000u + (KHR_VRAM_REL(a) & 0x1ffffu)  \
     : 0x100000u + (KHR_VRAM_REL(a) & 0xfffffu) % 0xa4000u)

#define KHR_HW(a)                                                                  \
    (KHR_IN(a, 0x04000400u, 0x040006a3u)   ? khr_gx_reg(KHR_U(a))                     \
     : KHR_IN(a, 0x04000240u, 0x04000249u) ? khr_vram_reg(KHR_U(a))                   \
     : KHR_IN(a, 0x04000000u, 0x04ffffffu) ? (void *)(khr_hw_io + KHR_IO_OFF(a))      \
     : KHR_IN(a, 0x027ff000u, 0x027fffffu) ? (void *)(khr_hw_shared + (KHR_U(a) & 0xfffu)) \
     : KHR_IN(a, 0x02fff000u, 0x02ffffffu) ? (void *)(khr_hw_shared + (KHR_U(a) & 0xfffu)) \
     : KHR_IN(a, 0x027e0000u, 0x027e3fffu) ? (void *)(khr_hw_dtcm + (KHR_U(a) & 0x3fffu))  \
     : KHR_IN(a, 0x01ff8000u, 0x01ffffffu) ? (void *)(khr_hw_itcm + (KHR_U(a) & 0x7fffu))  \
     : KHR_IN(a, 0x05000000u, 0x05ffffffu) ? (void *)(khr_hw_pal + (KHR_U(a) & 0x7ffu))    \
     : KHR_IN(a, 0x06000000u, 0x06ffffffu) ? (void *)(khr_hw_vram + KHR_VRAM_OFF(a))       \
     : KHR_IN(a, 0x07000000u, 0x07ffffffu) ? (void *)(khr_hw_oam + (KHR_U(a) & 0x7ffu))    \
                                           : (void *)KHR_U(a))

/* Host addresses pass through KHR_HW unchanged (host storage is never in
 * 0x01ff8000-0x07ffffff; khr_io_init checks), so mapping twice is harmless: a
 * macro the build rewrote can be rewritten again where it is cast. */

/* The same as a number: a shared-area address the game holds as an integer. */
#define KHR_HW_U(a) ((unsigned int)KHR_HW(a))

/* Registers whose reads have side effects (divider, square root, VCOUNT): the
 * register model brings them up to date, then hands back their storage. */
void *khr_io_hook(unsigned int address);
#define KHR_HW_HOOK(a) khr_io_hook(KHR_U(a))

/* A DS address held as a number (a register value, a pointer table entry) to the
 * host address; the same mapping as KHR_HW, at run time. */
void *khr_hw_ptr(unsigned int address);

#endif
