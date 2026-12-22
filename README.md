khReVita
========

A native port of Kingdom Hearts Re:coded (Nintendo DS) built from its matching
decompilation: the game's C compiled for the host, with a new platform layer in
place of the DS hardware. No emulator. Linux first, PS Vita next.

This repository does **not** contain any game data, assets, ROM or binaries. You
need your own legally obtained copy of the game (US `BK9E`, revision 0).

Status: in development, no release yet. The game runs natively on 32-bit Linux and on the PS Vita. It has been played by scripts from
the opening through Wonderland into Olympus Coliseum, partly with cheats; every later world has been started, not played through.
`CLAUDE.md` has the detailed state, `docs/port/` the technical documents.

What comes from outside the repository
--------------------------------------

- Your US ROM of the game (kept outside the repository).
- The decompilation, as a submodule: `git submodule update --init`.
- Linux build tools: a 32-bit GCC toolchain, SDL2 and GL development files
  (set-up notes are in `docs/port/build.md`).

Reports on the decomp (no ROM needed): `python3 -m tools.gen inventory|gaps|summary|units|survey|hwaddr`,
summarised in `docs/port/`.

Mods (textures, text, sounds and files replaced without a rebuild): `docs/mods.md`.
