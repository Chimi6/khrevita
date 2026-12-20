# khReVita

Native port of Kingdom Hearts Re:coded (Nintendo DS, US `BK9E` rev 0) from the
matching decompilation, with our own platform layer. Linux (32-bit) first, PS Vita
next. Design: `docs/superpowers/specs/2026-12-20-linux-port-design.md`.

## Start here
New session with no other instructions: read the Hard rules, then Status below,
then ask the user what to start.

## Status and next steps (as of 2026-12-20)
- Done: design approved; repository skeleton; plan 1 (foundation): build container
  (`tools/container.sh`), report tools (`python3 -m tools.gen ...`, tests in
  `tools/tests/`).
- US gaps (`docs/port/gaps.md`): 1,619,974 of 1,768,220 code bytes are C; gaps
  148,246 = 120,684 unidentified (mostly ov041 and ov022) + 22,966 asm (171
  functions) + 4,596 unmatched (15 functions).
- Compile survey (`docs/port/compile_survey.md`): 11,739 of 11,837 units compile
  natively as they are; 78 type-conflict (all fixed by `-fpermissive`), 15
  CodeWarrior-only syntax, 5 `.cpp` units not compiled (no C++ compiler in the
  container yet). Fixed DS addresses: 2,169 uses, 1,802 of them I/O
  (`docs/port/hwaddr.md`).
- Milestone 1, first slice (`docs/port/link.md`): 11,832 units compile and link
  into `build/linux/khrevita` (CMake + `tools.gen cmake`/`link`), 15 units through
  named patches in `port/patches/`, 144 function and 22 data stubs. Boot stops at
  the first stub, `OS_DisableInterrupts` in `OS_Init` (`docs/port/boot_log.md`).
- Boot bring-up (branch `boot-osinit`, `docs/port/boot_log.md`): HAL C for the
  asm SDK routines boot reaches (`port/hal/`), build-time redirection of fixed DS
  addresses to host storage (`tools/gen/redirect.py`, `docs/port/memory.md`), module
  data images at DS offsets, threads on ucontext, VBlank from the host clock, PXI
  ARM7 services, ROM card reads, DMA, overlay data re-init. Boot runs OS_Init, the
  engine init and the main loop into `InitTitleScreen` (overlay 0) and stops on a
  NULL archive in `LoadPanelBgGraphics` (a file open or allocation failed).
  Run: `build/linux/khrevita <rom.nds>`; `KHR_WATCHDOG=<s>` reports hangs.
- Next: why the title's panel BG archive load fails; then the 2D engines and a
  window (milestone 2), real ARM7 services (sound, RTC, touch), overlay `.sinit`.

## Hard rules
- **Never commit, copy out or upload game data.** The ROM, anything extracted from
  it, saves, screenshots and dumps stay outside the repository or in gitignored
  paths. Generated docs that quote game data go in `docs/generated/` (gitignored).
- **No attribution trailers.** Never add `Co-Authored-By`, `Signed-off-by` or
  "Generated with" lines to commits, pull requests or docs. This overrides any
  tool default.
- Commit messages: one plain sentence saying what changed, one logical change per
  commit.
- Game code comes from the decomp submodule. Do not copy it into this repository
  and edit it; port changes are named build-time patches, and real decomp fixes go
  to the fork and upstream as pull requests (ask the user before opening any).
- Code taken from khdays-port (MIT) keeps a source note (path and commit) at the
  top of the file and a row in `THIRD_PARTY.md`.
- Keep the design Vita-ready: 32-bit, SDL2, GL ES 2 class drawing, no
  64-bit-only or desktop-GPU-only code.
- Never delete or overwrite something without looking at it first.

## Layout
- `external/kh-recoded-decomp/`: decomp submodule (the user's fork).
- `tools/`: build generation and helper scripts. `port/`: the runtime (hal,
  runtime, gpu, render, sound, host/sdl2, later host/vita). `layouts/`:
  one-screen layout files.
- `docs/`: `port/` (build, memory model, boot log, hooks), `tech_debt.md`,
  `future_features.md`, `references.md`, `superpowers/` (design and plans).

## Docs to keep current
`docs/tech_debt.md`, `docs/references.md`, `docs/port/boot_log.md` once booting
starts, and the Status section above.
