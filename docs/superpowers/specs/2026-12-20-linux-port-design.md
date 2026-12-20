# khReVita: native Linux build of Kingdom Hearts Re:coded (design)

Date: 2026-12-20. Status: draft for approval.

## Intent

Build Kingdom Hearts Re:coded (Nintendo DS, US `BK9E`) as a native program from
the matching decompilation, with no emulation of the DS CPU. Linux comes first
because it is where the game can be brought up, debugged and compared against an
emulator; the destination is a native PS Vita build that displays at 60 fps. Every
design choice here is made so that the Linux work carries to the Vita.

The project is long (weeks or more) and is worked through in milestones. The
decompilation stays the source of truth for the game's code; this repository is
the platform layer underneath it.

## Goals

1. A Linux build that plays Re:coded from the user's own US ROM: title screen,
   field, combat, menus, a full mission, saving and loading.
2. Designed for the Vita from the start: 32-bit, SDL2, a GL ES 2 class renderer,
   streaming game files, no dependence on 64-bit address space or desktop-only GPU
   features.
3. Game logic at its original 30 Hz; the 3D drawn interpolated at the display's
   rate (60 fps), as khdays-port does.
4. One-screen presentation driven by layout files (per scene: upper screen
   widescreen with HUD pieces from the lower screen, side by side for menus), with
   touch input mapped back to the DS touchscreen through the layout.

## Non-goals (for this design)

- Windows, macOS, web builds.
- Mods, HD texture packs, KH2-style HUD remakes, new content.
- Wireless/multiplayer (the game's wireless features stubbed to "no partner").
- Byte-matching in the port: the port's build may compile the decomp's C with a
  different compiler and settings; matching is the decomp's job.
- The Vita build itself: it gets its own design once Linux reaches milestone 4.
- Packaging or releases for other people (owner's call): the Linux build is for
  development, run from a terminal against the owner's ROM. Packaging can come
  later if others want to try it.

## Anti-goals (failure even if it works)

- Any ROM data, game asset, extracted file or binary in the repository or its
  history. The game is read from the user's ROM at run time.
- Forking the game's C into this repository and editing it freely. Game code is
  used from the decomp; any change for the port is either a fix sent upstream or a
  small, named, reviewable patch applied at build time.
- A design that only works on 64-bit or desktop GPUs (it would have to be redone
  for the Vita).
- Claude/AI attribution anywhere in commits, PRs or docs (owner's rule).

## Constraints

- Input: the US ROM, revision 0, SHA-256
  `929f36f1e09b6b0962ac718332033bbd519f2edede18a3ab65f425ddc66e3fd3`.
- The decomp is not complete for US yet (see milestone 0): a native build needs C
  (or a native replacement) for every function the game runs.
- Licences: the decomp is MIT (`eu/` CC0); khdays-port is MIT (keep its copyright
  and licence notice on everything taken from it, recorded in
  `THIRD_PARTY_NOTICES.md` with source path and commit); SDL2 is zlib. This repo is
  MIT.
- khdays-port: <https://github.com/Yokimitsuro/khdays-port>, MIT (licence file
  checked; its HAL, sound driver, GPU and movie code are the project's own C, not
  NitroSDK binaries). Pin a commit when files are first taken (the checked copy is
  `2037f79a`); each borrowed file records its source path and commit.
- Vita limits to respect now: ~330 MB heap with extended memory, a 444 MHz ARMv7
  Cortex-A9 (no reliance on overclocking), SGX543 GPU through vitaGL (GL ES 2 class,
  no compute), user memory cannot be mapped at the DS's low addresses.
- The developer machine has limited free disk (tens of GB); keep build products
  out of the repo and avoid duplicate ROM extractions.

## Approaches considered

- **A. Adapt khdays-port wholesale.** Fastest to a booting PC build since the
  engine is shared, but it is built on Windows, a 64-bit memory window at DS
  addresses with every pointer rewritten to a 4-byte reference, x64/ARM64 context
  switches and SDL3's GPU API with HLSL. Its own 3DS note says a 32-bit device
  needs a new renderer and memory layout; most of it would be redone for the Vita.
- **B. Our own runtime aimed at the Vita, borrowing portable MIT pieces.**
  (Chosen.) Slower to first boot, but the same code is the Vita's. On a 32-bit
  target the game's pointers are native pointers, so the pointer-rewriting tool
  khdays-port needs is unnecessary.
- **C. Static recompilation of the ARM machine code** (as the Chrono Trigger DS
  port does). Runs the whole game without finishing the decomp, but the output is
  unreadable, hard to fix or extend, and translated memory access costs speed on
  the Vita. Rejected.

The owner chose B for the best base and Vita efficiency.

## Design

### Repository

- New repository `khrevita` (GitHub, owner `Chimi6`), MIT.
- `external/kh-recoded-decomp`: git submodule pinned to a commit of the owner's
  fork (`Chimi6/kh-recoded-decomp`), read-only from the port's point of view.
- `tools/gen/`: build generation (below), Python 3.
- `port/`: the runtime. Proposed split:
  - `port/hal/`: the NitroSDK routines the decomp keeps as assembly, as C.
  - `port/runtime/`: memory, overlays, threads, interrupts and time, I/O register
    model, card/file system, save, the ARM7's services.
  - `port/gpu/`: DS 2D engines (software), 3D geometry engine (software), VRAM
    model.
  - `port/render/`: GL ES 2 renderer, one-screen compositor, interpolation.
  - `port/sound/`: ARM7 sound driver in C and the mixer.
  - `port/host/sdl2/`: window, input, audio output, files, clock (Linux);
    `port/host/vita/` later.
- `layouts/`: one-screen layout text files.
- `docs/`: design, plans, a running map of what the game does at each hook.
- `THIRD_PARTY_NOTICES.md`, `LICENSE`.

### Building the game's C natively

- `tools/gen` reads the decomp's registry (`matches.json`, `data_matches.json`,
  `asm_matches.json`, the module configs) and produces the list of translation
  units for every ARM9 module: matched C functions, reconstructed data, and the
  port's replacements for everything else. A missing unit is a build error that
  names the function, so gaps are never silent.
- Compiler: GCC (or Clang) targeting 32-bit. On Linux x86-64 the build is `-m32`
  (i386) with flags chosen to keep DS struct layouts: `-malign-double` (8-byte
  alignment of 64-bit members as on ARM EABI), `-fsigned-char` (the decomp is
  compiled with signed char), `-fno-strict-aliasing`, `-fwrapv`. The decomp's
  size/offset checks (`typedef char X[cond ? 1 : -1]`) catch layout drift at
  compile time. An armhf build (cross-compiled, run on hardware or qemu-user) is
  kept building from early on as the Vita's stand-in.
- Each unit's DS-address-suffixed externs (`func_0201a2b4`, `Foo_020b91c8`) are
  resolved by linking: every name has one native definition, with aliases where
  several names denote one DS object. Overlays that share DS addresses are all
  linked at once; names are already overlay-qualified.
- Port patches to game code are build-time replacements named by module and
  function (the khdays-port "hooks" idea), each with a comment on why; fixes that
  are really decomp bugs go upstream instead.
- ABI hazards: the decomp's C can lean on the ARM calling convention (missing
  arguments, results read from `void` functions). Upstream fixed many for EU and
  shared code; US-only copies may still have them. The port keeps a scan (compare
  each call's passed arguments with the callee's definition, flag uses of `void`
  results) and fixes findings upstream where possible, port-side otherwise.

### Memory

- 32-bit native pointers throughout: game globals are ordinary C globals, heaps are
  host memory, pointer tables in reconstructed data link to native addresses.
- Fixed DS addresses that game code uses as numbers (I/O registers at
  `0x04000000`, the shared work area near `0x027ff000`/`0x02fff000`, palettes,
  VRAM and OAM at `0x05000000`-`0x07000000`) are redirected at build time to the
  runtime's models (register reads/writes become calls or accesses into host
  arrays). The count is in the hundreds; the generator finds them.
- The game's main heaps are given host memory of the DS sizes; resource headers
  that the game addresses with 24-bit handles get the special placement
  khdays-port documents (the builder confirms whether Re:coded does the same).
- Overlays: loading an overlay re-initialises its `.data` and clears its `.bss`
  from images kept at start-up, so the game sees the same state as on the DS.
  Code that compares or computes DS code addresses is found and patched.

### Threads, interrupts, time

- NitroSDK's thread scheduler stays the decomp's C. Each game thread runs on a host
  execution context with its own stack: `ucontext` on Linux first, then a small
  ARMv7 context switch (shared by armhf and the Vita).
- Interrupts are delivered at defined points (VBlank, timers, DMA/FIFO completions)
  by the runtime, as khdays-port's HAL does.
- Time: VBlank at the DS's 59.83 Hz on the host clock, the game's 30 Hz frame
  loop unchanged; the presenter draws at the display's rate.

### Graphics

- 2D: the DS's two 2D engines composed in software at 256x192 per screen from the
  VRAM/register model (start from khdays-port's `port/gpu/gpu2d.c`), uploaded as
  textures.
- 3D: the geometry engine in software (from `port/gfx/g3d_geometry.c`), producing
  per-frame polygon lists drawn by a GL ES 2 renderer (DS features matched where
  they matter: alpha, toon/highlight, fog, edge marking, translucent polygon IDs;
  others approximated and listed). The software rasteriser (`port/gpu/gpu3d.c`)
  stays as the reference for tests.
- 60 fps: polygon lists of the last two game frames interpolated
  (`port/gfx/g3d_interp.c`); 2D shown at the game's rate.
- Widescreen via the game's projection aspect value (KH Melon Mix documents the
  address per region) once the basic picture is right.
- Presentation: first both screens (stacked or side by side) for bring-up; then the
  one-screen compositor reading `layouts/*.txt` (screens, rectangles, scale, keyed
  colours), with per-scene selection. Touch from the mouse (Linux) or front panel
  (Vita) mapped back through the active layout.

### Sound

- The game's ARM9 sound code talks to the ARM7 over the FIFO as on the DS; the
  port answers with the ARM7 sound driver in C (khdays-port `port/sound/snd7_*`),
  mixed to SDL2 audio. The builder first confirms Re:coded's ARM7 sound driver
  matches the one khdays-port re-implemented (same NitroSDK/NitroSystem version);
  differences are adapted.

### Files, saves, movies

- Game files are read from the user's ROM (NitroFS) or a one-time extraction to a
  user directory, streamed on demand (never the whole 256 MB in memory).
- The save is a file in the user's data directory, in the DS backup format.
- MobiClip movies: a native decoder (khdays-port has one; reuse if its licence
  and code allow, otherwise from the decomp's verified routines).
- DS Protect: its checks stubbed to "genuine".

### Input

- SDL2 keyboard and gamepad mapped to DS buttons (DS A = right face button, DS B =
  bottom, as khdays-port), the right stick to the camera.

### Milestones

0. **US decomp gaps filled** (in the decomp fork): overlay 41 battle code and the
   remaining functions ported from EU; the SDK/library routines that are assembly
   get C (port-side HAL, from khdays-port where the code is shared).
   - The port needs *working* C, not byte-matched C (owner's call, discussed): what
     matches byte for byte goes upstream as PRs; what doesn't yet (EU-derived C that
     differs, `fuzzy.json` drafts, port-side replacements) is used by the port from
     a clearly separated non-matching area and never counted as matched.
   - Gaps are found by **code-byte coverage**, not by the registry: the registry
     lists `ov041` as 57/57 matched while those functions cover 12,592 of its
     72,944 bytes; about 120 KB of analysed US code lies outside any identified
     function. `tools/gen` reports every uncovered code range.
   - Milestone 1 does not wait for this: code that boot does not reach is stubbed
     (a stub that stops with its module and address if ever called), and gaps are
     filled in the order the game reaches them.
1. **Links and runs:** the whole game compiles and links natively; boot runs to the
   first VBlank wait without a crash, with stubbed graphics and sound.
2. **Title screen:** 2D graphics, input, sound and file loading; reach the title
   and start a game.
3. **Field:** 3D, HUD, camera; walk around the first world.
4. **A full mission:** combat, menus (Stat/Command Matrix), a save and load, a
   movie. Then the Vita design starts.
5. **Presentation:** 60 fps interpolation, widescreen, one-screen layouts. Part of
   this Linux plan (my call); the renderer from milestone 3 already keeps the last
   two frames' polygon lists and draws through the compositor, so milestone 5 adds
   rather than rewrites.

### Testing

- Generator tests: no unit missing, no duplicate definitions.
- Unit tests for borrowed pieces (khdays-port ships many; keep the relevant ones).
- Comparison runs: the same scripted input played in melonDS and in the port,
  frames compared at checkpoints (title, first field frame).
- Input recordings replayed for regression at each milestone.
- The decomp's byte-exact checks keep running in the fork for anything sent
  upstream.

### Development environment (my call)

- The host OS is an immutable Fedora image without `sudo`; 32-bit and cross
  toolchains live in a `distrobox` container (Fedora, with `glibc.i686`,
  `SDL2-devel.i686`, `mesa-libGL-devel.i686` and an armhf cross GCC). Disk is
  tight: one container, build output outside the repo, one ROM extraction shared
  with the decomp fork.
- armhf runs under `qemu-user` for correctness checks.
- The owner has a PS Vita, to be set up for homebrew by the owner (firmware
  3.65/3.68/3.74 via HENlo, made permanent with Ensō on 3.65; the on-console steps
  cannot be done remotely). Once set up, development talks to it over Wi-Fi:
  vitacompanion (FTP on port 1337 to upload builds, commands on port 1338 to launch
  and stop them) and a network log for output. Early on-device checks (frame time,
  memory, the renderer) begin as soon as a minimal Vita build exists, before the
  Vita design proper.

## Left to the builder

- Exact module/function hook list, the I/O register model's scope, which
  khdays-port files are taken as-is versus adapted.
- Build system details (CMake is the expectation, matching SDL2/Vita tooling).
- Order of work inside each milestone, and how much of the milestone-0 porting is
  automated with `tools/eu_to_us.py` versus done by hand.
