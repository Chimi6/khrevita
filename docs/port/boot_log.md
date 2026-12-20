# Boot log

How far the native build gets, newest first. Build and run as in
`docs/port/link.md`.

## 2026-12-20: first link (decomp 573efa6fd)

The host `main` installs the crash handler, calls `SDL_Init(SDL_INIT_TIMER)` and
calls the game's `main` (arm9 `main`, linked as `khr_game_main`). Nothing else is
set up: no overlay loading, no I/O model, no shared work area, no threads.

**First stop: a stub, in `OS_Init`.**

    khrevita: calling the game's main
    khrevita: STUB reached: func_02004938 (OS_DisableInterrupts) (module arm9, DS address 0x02004938)
    khr_stub_hit <- func_02004938 <- PXI_InitFifo_0200e1f4 <- OS_Init_020034d0
      <- InitEngine_02029b54 <- khr_game_main <- main

`OS_DisableInterrupts` is one of the 114 original-assembly NitroSDK routines
(it reads and sets the CPSR I bit); it needs HAL C.

**With `KHR_STUB_CONTINUE=1`** (stubs return 0) the next stop is the first fixed
DS address:

    khrevita: signal 11 (Segmentation fault) at address 0x02ffff88 (a fixed DS address: see docs/port/hwaddr.md)
    khrevita: pc 0x806076e = PXI_InitFifo_0200e1f4+0x2e

0x02ffff88 is in the shared work area (`shared` region in `docs/port/hwaddr.md`),
written by the ARM7 and the boot ROM on the DS.

What boot needs next, in order:
1. HAL C for the interrupt and CPU-state routines (`OS_DisableInterrupts`,
   `OS_RestoreInterrupts`, `OS_EnableInterrupts`, the rest of the 114 asm stubs
   as boot reaches them), from khdays-port `port/hal` where the code is shared.
2. A host shared work area and I/O register model, and the `shared`/`io`
   redirection from `docs/port/hwaddr.md`, so `PXI_InitFifo` and the rest of
   `OS_Init` can run.
