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
| VRAM | BG-A, BG-B, OBJ-A, OBJ-B, LCDC | `khr_hw_vram` (no bank mapping yet) |

`KHR_HW(a)` folds to a constant for a constant `a` (usable in static
initialisers) and passes other values through, so host addresses survive a second
mapping (host storage is never inside 0x01ff8000-0x07ffffff; `khr_io_init` checks).
`KHR_HW_U(a)` is the same as a number. `KHR_HW_HOOK(a)` calls the register model
for reads with side effects (divider, square root, VCOUNT).

## What the generator rewrites (`tools/gen/redirect.py`, `python3 -m tools.gen redirect`)

Run per unit as a custom command (after a named patch, if any); headers under
`include/` that need it get rewritten copies in `build/linux/gen/redirect/include`,
searched first.
- a hex literal right after a pointer cast, or a `#define` literal used there;
- a base added inside the cast's parentheses, or an arm of `?:` choosing bases;
- bare shared-area and DTCM literals (also in `#define` bodies);
- generated leaf units' `u32 valueN = 0x04001000U;`;
- main-RAM and ITCM literals equal to a dsd symbol (data, bss; ITCM functions)
  become that symbol's native address (an `__asm__` label alias, so the file's own
  declaration does not clash).

Plain integers elsewhere stay (masks such as 0x04000000 must). Main-RAM literals
that match no symbol (e.g. byte patterns like 0x02020202 in data) are left alone.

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

## Arenas (`port/runtime/khr_arena.c`)

The main arena (DS 0x020d9c20-0x023e0000, the same size) is a host array; the
ITCM arena ends at the end of `khr_hw_itcm`. `OS_GetInitArenaLo/Hi` are patched to
ask the runtime. DTCM and shared-area arena bounds are redirected addresses.
