# Native compile survey

Which of the game's C sources compile, unchanged, as 32-bit x86 with the port's
flags. This is a compile check only: it says nothing yet about linking, about
hardware access, or about whether the code behaves the same.

Decomp commit: `573efa6fd1f6ee10a2cf47d63593f8c7b9c24f06`. Compiler: GCC 16.2.1
(Fedora 44 container). Command per unit, run from the decomp root:

    gcc -m32 -malign-double -fsigned-char -fno-strict-aliasing -fwrapv -std=gnu99 -O2 -g \
        -c -I<decomp>/include -o <obj> <source>

(`.cpp` units get `-std=gnu++98` in place of `-std=gnu99`.) Regenerate with
`tools/container.sh run python3 -m tools.gen survey` (about 30 seconds on 24 cores;
writes `build/gen/compile_survey.json`).

## Results

11,837 units: the 10,173 C function sources and 1,664 data sources from
`python3 -m tools.gen units`. The 171 original-assembly units are not compiled.

| Category | Units |
|---|---:|
| `ok` | 11,739 (99.2%) |
| `type-conflict` | 78 |
| `codewarrior-syntax` | 15 |
| `other` | 5 |
| `missing-header` | 0 |
| `layout-check` | 0 |

## Causes

**`type-conflict` (78)**: diagnostics that GCC 14 and later turned from warnings
into errors, which mwcc accepts silently.
- 72 are `-Wint-conversion` (an integer used as a pointer or the reverse), e.g.
  `CamAnim_AllocPlayer` returns an `int` from a function declared `void *`.
- 2 `-Wincompatible-pointer-types` (`DrawTextColored`, `UploadGroupPaletteSegment`),
  2 `-Wreturn-mismatch` (`decodeMovieSubtitleCodeUnit` in ov003 and ov022),
  1 `-Wimplicit-int` (arm9 `func_0201391c`), 1 `-Wimplicit-function-declaration`
  (arm9 `func_0201ed3c` calls the ITCM `func_01ff8140` without a prototype).
- All 78 compile with `-fpermissive` added (checked by hand). On a 32-bit target an
  int-pointer conversion keeps its value, so this is safe as a first step.

**`codewarrior-syntax` (15)**: constructs only mwcc accepts; `-fpermissive` does not help them.
- Address of a returned struct (7): `&NormalizedDirection(...)` in
  `SweepSphereAgainstPolygon`, also `SweepCylinderAgainstCylinder`,
  `TestBoxAgainstCylinder`, `TestCylinderAgainstPolygon`,
  `TestSegmentAgainstCylinder`, `SweepSphereAgainstCylinder`, and
  `&MakeBreakEntry()` in ov081 `InitEntryTables`.
- A cast used as an lvalue (3): `*(++((int *)left))` in MSL `strcmp`, also
  `strcpy` and `MakeStreamWaveData`.
- A `static inline` definition after an `extern` declaration of the same name in one
  file (5): `NNS_G2dInitImageProxy`, arm9 `func_020152b8`, `func_020152e4`,
  `func_02019d00`, `func_02019e38`.

**`other` (5)**: the five ov022 movie-decoder `.cpp` units (`createMovieStream`,
`decodeMovieAdpcmSamples`, `initializeMovieDecodeContext`, `queueNextMovieFrame`,
`releaseMovieDecodeContext`). The container has no C++ compiler (`cc1plus`); they
were not really compiled.

No unit lacks a header and no layout check fails, but the decomp has few explicit
layout checks, so struct-size problems will only show at link or run time.

## Work items for later plans

1. Add `-fpermissive` (or the matching `-Wno-error=` options) to the native flags:
   clears all 78 `type-conflict` units.
2. Port patches for the 15 `codewarrior-syntax` units: take the returned struct into a
   local before `&`; replace cast-lvalue increments with a typed pointer; drop the
   conflicting `extern` or the `static`. Each is a named build-time patch, or a
   fix offered to the fork.
3. Install `gcc-c++` and `libstdc++-devel.i686` in the container, then rerun the
   survey for the five `.cpp` units.
4. The 171 asm units need HAL C replacements (see `docs/port/gaps.md`).
5. `ok` only means it compiles. Hardware addresses (see `docs/port/hwaddr.md`),
   pointer-sized fields and mwcc-specific behaviour are still to check.
