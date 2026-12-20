# Tech debt

Shortcuts taken and things left open, newest first.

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
