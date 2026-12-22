# Native build and link (milestone 1, first slice)

All of the game's C compiles natively as 32-bit x86 and links into one executable,
`build/linux/khrevita`, with generated stubs for every symbol nothing defines and a
host `main` that calls the game's `main`. What happens when it runs is in
`docs/port/boot_log.md`.

Decomp commit: `573efa6fd1f6ee10a2cf47d63593f8c7b9c24f06` for the tables below.
Since 2026-12-20 the submodule is at `2600b3c70` (fork branch `us-ov041`, overlay
41's functions in C): 12,025 units link, 49 function and 14 data stubs, 7,884
aliases, 2,354 renamed objects, 14 shared-overlay-address problems (the new ov041
units add 8); boot reaches the same point.

## Commands

    tools/container.sh run python3 -m tools.gen survey          # once: build/gen/compile_survey.json
    tools/container.sh run cmake -S . -B build/linux -G Ninja
    tools/container.sh run ninja -C build/linux                  # about 30 s on 24 cores
    tools/container.sh run build/linux/khrevita

The build tree is about 120 MB (objects with `-g`). Everything stays under `build/`.

## Pieces

| Piece | What it does |
|---|---|
| `CMakeLists.txt` | Runs `tools.gen cmake` at configure time, compiles the units as the `game` object library, runs `tools.gen link` over the objects, links `khrevita`. |
| `tools/gen/cmake.py` (`python3 -m tools.gen cmake`) | Writes `game_units.cmake`: the source list, per-file flags, one custom command per patch, the skipped units. |
| `tools/gen/patches.py` (`... patch`) | Applies a named patch from `port/patches/` to a copy of the decomp source in `build/linux/patched/`. Hunks must match exactly (no fuzz, no offset search). |
| `tools/gen/link.py`, `elf32.py` (`... link`) | Reads every object's symbol table and relocations, resolves names, writes `build/linux/link/{stubs.c,aliases.ld,objects.rsp,link_report.json}` and renamed copies of the objects that need them. |
| `port/runtime/stub_support.c` | `khr_stub_hit` (stub log and abort) and the crash handler. |
| `port/host/sdl2/main.c` | Host entry: crash handler, `SDL_Init(SDL_INIT_TIMER)`, then the game's `main`. |

Tests: `tools/tests/test_patches.py`, `test_cmake.py`, `test_link.py` (88 tests in
all with the older ones; run `python3 -m pytest tools/tests`).

## Flags

Game units: `-m32 -fsigned-char -fno-strict-aliasing -fwrapv
-fno-aggressive-loop-optimizations -fcommon -fno-pie -std=gnu99 -O2 -g -w`. Additions to the
design's list:
- `-fno-aggressive-loop-optimizations`: the decomp declares variable-length tables as
  one-element arrays inside structures (`records[1]`); GCC takes an index past 0 as undefined
  and cut such loops to one pass (boot log stop 75).
- `-fcommon`: mwcc merges tentative definitions; GCC 10+ does not by default.
- `-fno-pie` / `-no-pie`: fixed load address; absolute symbols stay absolute.
- `-w`: 11,832 units of warnings would bury real errors; the survey tracks them.

The 78 `type-conflict` units get `-Wno-error=int-conversion
-Wno-error=incompatible-pointer-types -Wno-error=return-mismatch
-Wno-error=implicit-int -Wno-error=implicit-function-declaration` as per-file
options (the C equivalent of `-fpermissive`); the list comes from
`build/gen/compile_survey.json`, so the survey must exist before configuring.

The host side builds with `-m32 -O1 -g -Wall` and links with
`-rdynamic` so the crash handler can name the function at the PC.

## Patches for the 15 CodeWarrior-syntax units

`port/patches/<module>/<unit>.patch`, unified diffs whose first line says why:

| Kind | Units | Change |
|---|---|---|
| `cast-lvalue` | `strcmp`, `strcpy`, `MakeStreamWaveData` | `++((int *)p)` becomes `(p = (void *)((int *)p + 1), (int *)p)`; `*((T *)src)++` becomes a copy then `src += sizeof(T)`. |
| `static-after-extern` | `NNS_G2dInitImageProxy`, `func_020152b8`, `func_020152e4`, `func_02019d00`, `func_02019e38` | Drop the `extern` declarations a later `static inline` definition shadows. |
| `rvalue-address` | `SweepCylinderAgainstCylinder`, `SweepSphereAgainstPolygon`, `TestBoxAgainstCylinder`, `TestCylinderAgainstPolygon`, `TestSegmentAgainstCylinder`, `SweepSphereAgainstCylinder`, ov081 `InitEntryTables` | `&F(...)` becomes `((T[1]){F(...)})`: a one-element compound literal holding the returned struct, alive to the end of the enclosing block. |

These are candidates for fixes in the fork (they do not change the matched bytes
only if mwcc emits the same code; untested).

## Skipped units

None since 2026-12-20 (branch movie-newgame): the five ov022 movie `.cpp` units
compile with g++ (`--cxx`; flags in `CMakeLists.txt`). Data stubs at DS addresses are
listed in `stubs.c` (`khr_data_stubs`) and filled from the ROM's overlay image when the
overlay loads (`port/runtime/khr_romfill.c`); words in them that the module's
relocations name (pointers: a state-function table) then get the target's host address
(`khr_data_relocs`), and a stub that a DS symbol splits mid-word takes the next stub in
(the second name becomes an alias). A binding named for a module
(`func_ov001_02064574`) or a Thumb address goes to that module's function even when the
unit only takes its address.

## Symbol resolution

Game units name each other by DS-address-suffixed names that need not agree (one
unit calls `OS_DisableIrqMask`, the unit at that address defines
`OS_DisableIrqMask_02001f8c`). `matches.json` gives each C unit's `bindings`:
the DS address behind every external name. The rules (in `tools/gen/link.py`):

1. **Canonical names.** At each (module, address) the name an object defines wins:
   a C unit's `source_symbol`, or a data unit global whose name ends in that
   address. Elsewhere the dsd name in `symbols.txt` is used and becomes a stub.
2. **Owner of a bound address.** The module the DS relocations inside the
   referencing function name for that target (`relocs.txt`); else the referencing
   module, arm9, itcm, dtcm if one has a symbol there; else the module whose range
   holds it; else the address is absolute (overlay IDs, stack sizes, I/O) and gets
   an `abs_<address>` symbol with that value.
3. **Unbound references** (data units, compiler helpers): kept if an object or a
   host library defines the name; else looked up by name among dsd names and
   matched C names (own module, then arm9, itcm, dtcm); else stubbed.
4. **Applying it.** A reference named differently from its target becomes a linker
   alias (`name = target;` in `aliases.ld`) when no object or host library defines
   the name and every reference agrees; otherwise the referring object is copied
   and renamed with `objcopy --redefine-syms`.
5. **Duplicate definitions.** Same name, same module: one DS object repeated in
   several library sources (the NNS stream sources each define `sDecodeBuffer`,
   `sPrepareThread`, `data_0204ad8c`): the first keeps it and the other copies are
   made weak. Same name, different modules (overlays sharing an address): the
   earliest module (arm9, itcm, dtcm, ov000, ...) keeps it, the others become
   `<name>__<module>`, and references follow their bound owner.
6. **Host names.** A game definition that a host library also defines (libc, libm,
   SDL2, plus `main`) is renamed `khr_game_<name>` so the game never interposes on
   the host; arm9 `main` becomes `khr_game_main`. Aliases never define a host name.
7. **Stubs.** Functions call `khr_stub_hit(name, module, DS address)`, which logs
   once and aborts (`KHR_STUB_CONTINUE=1` returns 0 instead, to explore further).
   Data gets zeroed storage sized to the gap before the next DS symbol (4 bytes to
   1 MiB; 4 KiB when nothing is known).

## Port objects, overrides and gap fills (boot-osinit)

- `--port-objects` lists the port's own objects (HAL, runtime). A port definition
  named like an asm unit's or C unit's `source_symbol` (or dsd name) stands at that
  routine's address: it replaces the stub, or overrides the C unit (the game's
  copy is weakened; `overridden_by_port` in the report). The port's references to
  game names resolve like unbound game references.
- A port definition named `func_<module>_<address>` stands at that address even
  where no DS symbol exists (a routine's second entry point, e.g. `_ll_div` at
  `func_arm9_02023ba4`).
- `port/gapfill.json` lists sources inside the decomp checkout (EU files, drafts)
  compiled like game units and linked as the C unit at a US address, with explicit
  bindings (`tools/gen/gapfill.py`). Used for `OS_InitLock` so far.
- Absolute aliases (`abs_<address>`) in modelled regions point at host storage
  (`host_storage` in `link.py`).
- Data units are laid out in module images (`docs/port/memory.md`); `stubs.c` also
  defines the images and `khr_module_init`/`khr_placed_init`.
- Alias chains are written out to their final target: ld evaluates
  `aliases.ld` in order, and an alias naming a later image alias took the
  object's own (weakened) address instead.
- A reference to an address several overlays share, with relocation hints naming
  more than one of them, goes to the one whose symbol there has the referenced
  kind (a call: a function; a load: data).
- Overlays whose address ranges overlap are never loaded together, so a reference from
  one never binds to the other, whatever its name says (ov073 names ov034's
  `func_ov034_020bde84`; ov034 lies over ov073, ov039 holds the routine meant).
- A bound name that another overlay's unit defines at that address yields to the call
  site's DS relocation when that names a different overlay (ov073 calls ov039's routine at
  0x020bc55c by ov040's `StartCurrentAreaEvents_020bc55c`).
- A call whose relocation names several overlays that each hold a function there and can
  each be loaded beside the caller (overlays(34,39): two menu hosts) binds to a thunk in
  `stubs.c`, `khr_dispatch_<address>_<overlays>`, which calls the one loaded most recently
  (`khr_overlay_pick`, `port/runtime/khr_overlay.c`; each FS_LoadOverlay stamps its overlay,
  FS_UnloadOverlay clears it). The thunk passes 12 argument words through and returns the
  64-bit result pair (cdecl and AAPCS: the caller pops). `KHR_TRACE_OVERLAYS=1` shows each
  choice.
- `link_report.json`'s `ambiguous` lists every reference whose DS relocation names several overlays: what each holds at the address
  (`?`: dsd could not tell) and the choice. Read it after a decomp bump: a wrong one is a jump into another overlay's data.
- `link.stamp` is written on every run so the executable relinks whenever an
  object changed.

## Result

| | Count |
|---|---:|
| Units compiled and linked | 11,832 (10,168 C function units, 1,664 data units) |
| of which with per-file permissive flags | 78 |
| of which patched copies | 15 |
| Units skipped (C++) | 5 |
| Function stubs | 144: 114 original assembly (need HAL C), 22 with no C unit (11 of the 15 unmatched functions, the 5 `.cpp` functions, 6 ov104 functions with no registered unit), 8 at addresses with no DS symbol |
| Data stubs | 22: 7 dsd symbols with no data unit, 15 at addresses with no DS symbol |
| Duplicate definitions | 7: 3 same-module (14 copies each weakened), 4 across overlays renamed |
| Linker aliases | 5,385, of them 37 absolute values |
| Objects copied and renamed | 594 |
| Left to the host | `memcpy`, `memset`, `memmove`, `strlen`, `__divdi3`, `__udivdi3`, `__umoddi3` (GCC-emitted, unbound) |

Six references point at an address several overlays share with no symbol in any
of them (`link_report.json`, `problems`): ov001 HUD code to 0x020cf00c-0x020cf0b4
(ov041/052/059/075) and ov035 to 0x020bd15d/0x020bd285 (ov032-ov043). They became
stubs in the first overlay; each needs a look.

The full stub list, renames and duplicates are in
`build/linux/link/link_report.json` after a build.
