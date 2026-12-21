# Tech debt

Shortcuts taken and things left open, newest first.

- Movie and New Game (branch movie-newgame, `docs/port/boot_log.md`):
  - Decomp fixes to send to the fork (port patches until then):
    `port/patches/ov001/CreateStageManagerTask_02099ad0.patch` (evaluation order: the
    global is read before the call that sets it under GCC; mwcc reads it after),
    `port/patches/ov001/func_ov001_0207f038.patch` and
    `port/patches/ov022/func_ov022_020a8ed8.patch` (register pass-through: an argument left
    in r0 for a callee declared `(void)`), `port/patches/arm9/func_02022674.patch` (struct
    return: FloorDiv's `div_t` called as `void f(int *out, ...)`; on i386 the callee pops the
    hidden pointer). Each class will turn up again; the struct-return one is i386-only (the
    Vita's ARM EABI passes the hidden pointer as mwcc does), the other two hit every target.
  - Gap fills from EU sources (`port/gapfill.json`): `MeasureMovieSubtitleWidth` in ov003 and
    ov022 (US C units would replace them).
  - The MobiClip decoder is khdays-decomp's portable reconstruction, checked against Days'
    payload, not against Re:coded's (the same MobiClip version and state layout; not
    frame-compared here). The payload (ov022 `data_ov022_020b0ba0`) is filled from the ROM but
    never run. The deblocking filter (`func_ov022_020b713c`, render mode 1/2) and the audio
    decoders of kinds 1 and 2 have no C (every Re:coded movie is MODSN3 with kind-3 sound and
    render mode 0). Movie sound is decoded by the game but not played (no audio output).
  - Data stubs are filled from the ROM's overlay image when an overlay loads
    (`khr_romfill.c`); the ARM9 static module's stubs are not (they stay zero).
  - OS alarms fire at the delivery points (VBlank, halts, IRQ unmask, the frame counter
    read), so one fires up to a VBlank late; timer 1's count register is not modelled.
  - Reading the VBlank frame counter (`func_01ff80d4`) polls interrupts; a loop spinning
    on anything else still never sees them.
  - x86 `div`/`idiv` traps are fixed up in the SIGFPE handler (`div_fixup.c`, i386 only):
    a decode per trap, and a division GCC folds into other instructions is not covered.
  - Link: a binding named `func_ovNNN_...`/`data_ovNNN_...` now goes to that overlay
    when it has a symbol there, and a Thumb address binds as code; other references to
    addresses several overlays share still go by relocation hints and symbol kind.
  - Movie playback runs at the host's real time headless too, so a scripted run through
    the opening needs START presses to skip each movie.

- 3D (branch render-3d, `docs/port/render.md`):
  - GL ES 2 renderer approximations (the table in `docs/port/render.md`): W-buffer depth linear in
    screen space, depth "equal" as less-or-equal, alpha of blended pixels a + d(1 - a) instead of the
    larger, fog per fragment, shadow volumes by a stencil bit. Not drawn: edge marking,
    anti-aliasing, the rear-plane bitmap, lines and dots (zero-area polygons).
  - The 3D is read back at 256x192 each frame for the 2D engine to compose (`glReadPixels`): exact
    DS priority and blending, but no higher internal resolution yet and a GPU stall per frame (to
    replace with GPU composition from `khr_gpu2d_frame_ex` records before the Vita).
  - The GX register hook (`render/khr_gx.c`) cannot see several stores to one port word through a
    pointer formed once between two GX register uses (a loop over a fixed pointer); `khr_gx_check`
    reports such misses at VBlank. `NNSi_G3dFuncSbcNODEMIX` is patched for its struct of registers.
    The ordering of stores through early-formed pointers is by when the address was taken.
  - Commands run at once: no FIFO timing, GXSTAT never busy, the FIFO IRQ never raised as such.
  - Textures are decoded on the CPU and hashed each frame they are used; the 4x4-compressed format
    hashes its palette up to the highest block's colours.
  - Highlight shading follows the reference rasteriser (toon colour in place of the vertex colour,
    then added); unverified against hardware.
  - The window's GL ES 2 path is checked to start and present; the frames themselves were checked
    headless (offscreen EGL) only.
  - 60 fps interpolation not done: the last two lists are kept (`khr_g3d_previous`).

- Title screen (branch title-screen):
  - Display capture and the main-memory display mode are not modelled. (3D: see
    the render-3d section.)
  - VRAM has no bank mapping: engine BG/OBJ ranges and LCDC are separate
    storage; data does not follow a bank remapped to another use.
  - The screens are rendered once per VBlank from the registers as they are then
    (no mid-frame register changes, no HBlank effects).
  - Sound: no audio. Only the driver's alarms run (on the host clock) and command
    lists are marked done; channel and player status in the shared work stay
    as the ARM9 leaves them.
  - OS tick from the host clock (`khr_tick.c`); OS alarms: see the movie section.
  - Backup memory: EEPROM/flash in memory, the whole file rewritten after each
    write request; erase requests are refused (the game makes none so far).
  - Packed file ids only for containers in the main arena (`khr_fileid.c`).
  - Decomp signature problems patched port-side and worth fixing in the fork:
    `func_02008d24` (`GX_ResetBankForTex`, void), `func_0202f4b8` (drops its
    arguments). More of these (ARM register pass-through) will turn up.
  - Input: fixed keyboard and controller mapping, no touch screen yet, no
    remapping.
  - The window presents at 2x through GL ES 2 (render-3d), or SDL's software
    renderer without it; layouts come later.

- Boot bring-up (branch boot-osinit), the runtime is minimal:
  - I/O registers are plain memory; side effects exist only where a patch or hook
    calls the runtime: DMA start (`MIi_DmaSetParameters` patch), IF acknowledge
    (`OS_ResetRequestIrqMask` patch; `PM_GoSleepMode` still stores to IF
    directly; `OS_GetTick`/`OS_SetTick` are replaced), divider/sqrt/VCOUNT reads (`KHR_HW_HOOK`; a
    pointer formed once and read in a loop sees no update). No write hooks.
  - DMA: immediate transfers at once; VBlank-timed at VBlank; HBlank, display,
    card and GX-FIFO timings run once at start.
  - (Fixed in render-3d: the geometry FIFO's words reach the geometry engine.)
  - ARM7 services: sound only marks command lists finished (no audio); SPI devices
    (NVRAM, touch panel, power, mic) answer "done" to everything; RTC
    (`RtcWaitBusy` returns at once), WM, FS-on-ARM7, CTRDG get no reply (logged).
    The touch panel reads "not touched" from the shared area, never updated.
  - The card: every ROM read takes the CPU path (`CARDi_IsDmaReadable` replaced to
    return 0), synchronous, from the ROM file; the chip id comes from the ROM size.
  - Overlays: load re-initialises the data image only; `.sinit` static initialisers
    are not run; unload does nothing; overlays sharing an address range are not
    tracked.
  - Threads: 512 KiB host stack per thread (mmap), at most 64; `swapcontext` saves
    the signal mask each switch (a syscall). The game's stack canaries are written
    to the game-provided stack, which the thread does not run on.
  - Interrupts are delivered only at defined points (unmask, halt, BIOS waits); a
    thread spinning on memory with interrupts enabled and no SDK call never sees
    VBlank.
  - Shared work area values are hand-set (`khr_shared.c`): chip id, boot type,
    user settings (English, typical touch calibration), lock flags, PXI masks.
  - Fixed-address rewriting misses integer uses of `#define` addresses outside
    casts (except shared/DTCM), and DS-mirror arithmetic (one case patched in
    `OS_InitException`).
  - Main-RAM literals equal to a data symbol in a code unit are taken as that
    symbol; a coincidental equal constant would be wrong.
  - Port patches added: `PXI_InitFifo`, `PXI_SendWordByFifo`,
    `PXIi_HandlerRecvFifoNotEmpty`, `OS_ResetRequestIrqMask` (func_02001fbc),
    `func_02009b38` (card id), `MIi_DmaSetParameters`, `OS_GetInitArenaLo/Hi`,
    `OS_InitException`. Port overrides: `func_02009c4c` (CARDi_ReadRomWithCPU),
    `func_02009e00`, `func_0200bd64`/`func_0200bdb8` (FS_Load/UnloadOverlay).
  - Gap fill `OS_InitLock` uses the EU source; the US routine is a 94% fuzzy
    draft in the fork.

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
- Overlays are all linked at once (data re-initialised on load through module
  images; see above).
- Game units build with `-w`; warnings are visible only by rebuilding a unit
  without it. `-fcommon` merges tentative definitions as mwcc does.
- The five ov022 `.cpp` units compile with g++ since branch movie-newgame
  (`-fno-exceptions -fno-rtti`, Fedora's i686 target header directory added by hand).
- The 15 CodeWarrior-syntax patches (`port/patches/`) are port-side; they could go
  to the fork if mwcc still matches with them.
- The native flags need `-fpermissive` (or `-Wno-error=int-conversion` and friends):
  78 game units fail only on diagnostics GCC 14+ made errors. See
  `docs/port/compile_survey.md`.
- 15 game units use mwcc-only constructs (address of a returned struct, cast as
  lvalue, `static` after `extern`) and need port patches.
- The compile survey still skips the five `.cpp` units (it runs gcc only); the
  build compiles them.
- The compile survey runs gcc with `TMPDIR` set to its object directory under
  `build/gen/`, because the host's `/tmp` tmpfs filled up mid-survey.
