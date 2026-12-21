# Memory model

32-bit native pointers throughout. What the DS has at fixed addresses is host
storage, reached through build-time rewriting of the game's C (the decomp is never
edited).

## Fixed DS addresses: `KHR_HW` (`port/include/khr_hw.h`, `port/runtime/khr_hw.c`)

| Region | DS range | Host storage |
|---|---|---|
| I/O | 0x04000000-0x04001fff; 0x041xxxxx; rest of 0x04xxxxxx | `khr_hw_io` (0x0000, 0x2000, 0x3000 by low 12 bits) |
| shared work area | 0x027ff000-0x027fffff and mirror 0x02fff000-0x02ffffff | `khr_hw_shared` (4 KiB) |
| DTCM | 0x027e0000-0x027e3fff | `khr_hw_dtcm` (the DTCM module's data lives here too) |
| ITCM | 0x01ff8000-0x01ffffff | `khr_hw_itcm` (the ITCM module's data too) |
| palette / OAM | 0x05000000 / 0x07000000 (2 KiB mirrors) | `khr_hw_pal` / `khr_hw_oam` |
| VRAM | BG-A, BG-B, OBJ-A, OBJ-B, LCDC | `khr_hw_vram` (the LCDC range is the banks' own storage; banks follow VRAMCNT: below) |

`KHR_HW(a)` folds to a constant for a constant `a` (usable in static
initialisers) and passes other values through, so host addresses survive a second
mapping (host storage is never inside 0x01ff8000-0x07ffffff; `khr_io_init` checks).
`KHR_HW_U(a)` is the same as a number. `KHR_HW_HOOK(a)` calls the register model
for reads with side effects (divider, square root, VCOUNT). The geometry engine's registers
(0x04000400-0x040006a3) never fold: `KHR_HW` calls `khr_gx_reg`, the GX register
hook that sends command port and GXFIFO stores to the geometry engine and brings
the status registers up to date (`docs/port/render.md`).

## What the generator rewrites (`tools/gen/redirect.py`, `python3 -m tools.gen redirect`)

Run per unit as a custom command (after a named patch, if any); headers under
`include/` that need it get rewritten copies in `build/linux/gen/redirect/include`,
searched first.
- a hex literal right after a pointer cast, or a `#define` literal used there;
- a base added inside the cast's parentheses, or an arm of `?:` choosing bases;
- bare shared-area and DTCM literals (also in `#define` bodies);
- generated leaf units' `u32 valueN = 0x04001000U;`;
- main-RAM and ITCM literals equal to a dsd symbol (data, bss, and functions, a
  Thumb function's address with bit 0 set) become that symbol's native address (an
  `__asm__` label alias, so the file's own declaration does not clash);
- a palette, VRAM or OAM block base in an integer addition outside a cast
  (`offset + 0x5000000`) becomes `KHR_HW_U(base)`.

- a decimal address after a pointer cast (`(*(Actor **)34417696)`);
- an I/O register address given to a call as an integer or listed in an initialiser
  (`G2x_SetBlendAlpha_(0x04001050, ...)`, a `const u32` table of BGnCNT addresses);
- a main-RAM address that another overlay alone defines data at (the `_definite`
  table in `symbols.json`), for leaf units holding it as a number.

ABI, in the same pass: every function declared or defined to return a struct or union
by value gets `__attribute__((callee_pop_aggregate_return(0)))`, so `T f(...)` and the
decomp's other spelling of the same routine, `void f(T *out, ...)`, agree on i386 as they
do under mwcc.

Plain integers elsewhere stay (masks such as 0x04000000 must). Main-RAM literals
that match no symbol (e.g. byte patterns like 0x02020202 in data) are left alone. In a
data unit, a `(void *)0x...` element of a brace initialiser stays a number even when it
falls in a hardware range: the decomp writes every word of a dumped table that way, and
the sine table's pairs (0x07FE0804) and byte tables (0x06060606) are not addresses (they
became host addresses and made runs depend on the layout: boot log stop 89).

## Module data images (`tools/gen/link.py`)

Every module's data units (.data, .rodata, .bss) are aliased into one image per
module at their DS offsets (`khr_image_<module>`; DTCM and ITCM use the fixed
storage above), because the decomp splits data at dsd symbols, not at struct
bounds. Initialised units keep their objects as initial images
(`khr_init_<name>`); `khr_module_init("<module>")` (generated in `stubs.c`) clears
an image and copies them in. `khr_placed_init` does arm9, ITCM and DTCM at
start-up; loading an overlay does its own (`port/runtime/khr_overlay.c`).
Globals in data units without an address suffix (the NNS stream library's
`sDecodeBuffer` and friends) are not in the images.

## Struct layout

Game and port code build with `-m32` and no `-malign-double`: mwcc lays structs out by
ATPCS, with 64-bit members (`u64`, `OSTick`, `double`) 4-aligned, which is the i386 rule
too (the decomp's offsets assume it: the party actor has a `u64` at 0x9ac). The ARM EABI
(the Vita) aligns them to 8: the redirect pass makes 64-bit typedefs and struct members 4-aligned
(`docs/port/vita.md`), and the Vita build's struct layout matches the Linux build's.

## Arenas (`port/runtime/khr_arena.c`)

The main arena (DS 0x020d9c20-0x023e0000, the same size) is a host array; the
ITCM arena ends at the end of `khr_hw_itcm`. `OS_GetInitArenaLo/Hi` are patched to
ask the runtime. DTCM and shared-area arena bounds are redirected addresses.

## Host addresses the game can see

- On Linux game pointers stay below 0x80000000: `FileLoader_LoadAlloc` takes a file
  name or a packed file id in one word and tells them apart by bit 31. Game
  stacks (every thread's, and the one the game's main runs on) are mapped from
  0x40000000 up (`host/linux/context_ucontext.c`); static data and the arenas are
  in the executable's `.bss`. On the Vita every address has bit 31 set; the four tests call
  `khr_is_file_id` instead (`docs/port/vita.md`).
- Packed file ids hold a container's address as `(address - 0x01ff8000) & 0xfffffc`
  shifted left 7: 24 bits. The two routines that unpack them are replaced
  (`runtime/khr_fileid.c`) and rebuild the host address relative to the main
  arena, which is smaller than 16 MiB. A container outside the main arena stops
  with a message.

## VRAM and the display (`render/khr_display.c`, `runtime/khr_vram.c`)

`khr_hw_vram` keeps the engines' BG and OBJ ranges as storage of their own and the LCDC range as
the nine banks' own storage (LCDC order, so a bank's LCDC address is its storage). The game's
VRAM addresses fold to these at build time, so a bank cannot be remapped by pointer; instead a
bank's contents follow it (`runtime/khr_vram.c`): when a bank's VRAMCNT changes, the BG/OBJ range
it leaves is copied back into the bank's storage, then the bank's storage is copied into the
range it enters. The changes are taken up at sync points: any use of a VRAMCNT address (`KHR_HW`
sends 0x04000240-0x04000249 to `khr_vram_reg`), the HAL's memory copies and clears, DMA starts,
`khr_hw_ptr`, and VBlank before the screens are drawn.

The 2D renderer (`port/gpu/gpu2d.c`, from khdays-port) reads BG and OBJ data from the range
storage wherever VRAMCNT maps a bank there (zero elsewhere), and extended palettes, 3D textures and
texture palettes from the banks' storage, which is where the game's `GX_BeginLoad*` routines write
them (their LCDC block addresses are patched to host addresses).

A direct store into a range between a bank change and the next sync point would be overwritten
when the bank is copied in (the game follows its bank changes with copies or DMA, so none is
known); two banks mapped over the same range page are not ORed (the later one wins).
