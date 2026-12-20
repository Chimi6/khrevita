# Tech debt

Shortcuts taken and things left open, newest first.

- Link stubs stand in for 144 functions and 22 data objects
  (`build/linux/link/link_report.json`): 114 original-assembly routines, 22
  functions with no C unit, 8 functions and 15 data objects at DS addresses with no
  symbol. Data stubs are zeroed blocks sized to the gap before the next DS symbol,
  which may be wrong for structs.
- Duplicate library globals (`sDecodeBuffer`, `sPrepareThread`, `data_0204ad8c`,
  defined by 15 NNS stream sources each) are merged by weakening the copies; they
  are not tied to the data units' storage at their DS addresses. If the data units
  also define that storage, the game has two copies of the state.
- Six references from ov001 and ov035 to addresses several overlays share, with no
  symbol in any of them, were stubbed in the first overlay (`problems` in the link
  report).
- The game's `.data`/`.bss` are ordinary native globals; overlays are all linked
  at once and their `.data` is not re-initialised on load yet.
- Game units build with `-w`; warnings are visible only by rebuilding a unit
  without it. `-fcommon` merges tentative definitions as mwcc does.
- The `.cpp` units are still skipped (no `gcc-c++` in the container; no `sudo` to
  install it): `tools.gen cmake --cxx` compiles them once a C++ compiler exists,
  and `CMakeLists.txt` would then need `CXX` enabled.
- Fixed DS addresses are not redirected: the first one boot touches (0x02ffff88)
  crashes, as `docs/port/boot_log.md` shows.
- The 15 CodeWarrior-syntax patches (`port/patches/`) are port-side; they could go
  to the fork if mwcc still matches with them.
- The native flags need `-fpermissive` (or `-Wno-error=int-conversion` and friends):
  78 game units fail only on diagnostics GCC 14+ made errors. See
  `docs/port/compile_survey.md`.
- 15 game units use mwcc-only constructs (address of a returned struct, cast as
  lvalue, `static` after `extern`) and need port patches.
- The build container has no C++ compiler, so the five ov022 movie `.cpp` units are
  not surveyed. `tools/container.sh` now lists `gcc-c++ libstdc++-devel.i686`, but the
  existing container was made before that: install them in it (or recreate it) and
  rerun the survey.
- The compile survey runs gcc with `TMPDIR` set to its object directory under
  `build/gen/`, because the host's `/tmp` tmpfs filled up mid-survey.
