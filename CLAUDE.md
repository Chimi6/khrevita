# khReVita

Native port of Kingdom Hearts Re:coded (Nintendo DS, US `BK9E` rev 0) from the
matching decompilation, with our own platform layer. Linux (32-bit) first, PS Vita
next. Design: `docs/superpowers/specs/2026-12-20-linux-port-design.md`.

## Start here
New session with no other instructions: read the Hard rules, then Status below,
then ask the user what to start.

## Status and next steps (as of 2026-12-20)
- Done: design approved; repository skeleton.
- Next: implementation plan (`docs/superpowers/plans/`), then milestone 0 (fill
  the US decomp's gaps in the fork `external/kh-recoded-decomp`).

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
