# Boot log

How far the native build gets, newest first. Build and run as in
`docs/port/link.md`.

## 2026-12-20: OS_Init to the title screen (branch boot-osinit)

Run: `build/linux/khrevita <rom.nds>` (or `KHR_ROM`). Debug switches:
`KHR_WATCHDOG=<s>` (report where it is after s seconds, for hangs),
`KHR_TRACE_THREADS=1|2`, `KHR_TRACE_IRQ=1`, `KHR_TRACE_CARD=1`,
`KHR_TRACE_OVERLAYS=1`.

**Furthest point: `InitTitleScreen` (title scene, overlay 0 loaded), in its
`LoadPanelBgGraphics`.** Boot runs `InitEngine` (OS_Init, GX, heaps, touch panel),
`InitializeArchiveBackend`, sound init, enters the main loop (`Obj_UpdateAll`),
schedules the title scene, loads ov000, reads and LZ-decompresses files from the
ROM on the card thread, with VBlank IRQs delivered and three game threads
(launcher, card task, idle) switching on host contexts.

**Current stop: NULL archive in `RelocateArchiveSections_0202d248`:**

    khrevita: signal 11 (Segmentation fault) at address 0x00000004
    RelocateArchiveSections_0202d248 <- func_0202d314 <- GetBgDataFromArchive_0202b554
      <- LoadPanelBgGraphics_020616dc <- InitTitleScreen_02063240 <- Obj_Construct_0202a4b0

`FileLoader_LoadAlloc` returned NULL for the panel BG archive: the open failed (by
name: FNT lookup or the language path from `Msg_BuildLangPath`) or the heap
allocation did. The last card reads before it were a compressed file at ROM
0x0ca97600 (0x3d8 bytes) read in full. Next: find which.

Stops on the way, in order (what, where, fix):

| # | Stop | Where | Fix |
|---|---|---|---|
| 1 | stub `OS_DisableInterrupts` | `PXI_InitFifo` | HAL C for the CPSR/interrupt routines (`port/hal/os_cpu.c`) |
| 2 | hang: IPCSYNC handshake with the ARM7 | `PXI_InitFifo` | patch `PXI_InitFifo_0200e1f4` (runtime's ARM7 is ready) |
| 3 | fault 0x02fffdc4 (`(u32 *)(i * 4 + 0x02fffdc4)`) | `SetTableAEntry` via `OS_InitArena` | redirect generator: bases added inside a cast |
| 4 | stub `func_02002088` (`OS_InitLock`, no US C) | `OS_Init` | gap fill from `eu/libs/nitro/os/calls/OS_InitLock.c` (`port/gapfill.json`) |
| 5 | fault 0x02fffc40 (`return 0x2fffc40U;`) | `func_02004a00` | bare shared-area/DTCM literals become `KHR_HW_U` |
| 6 | fault 0x027e0280 (launcher stack canary in DTCM) | `OS_InitThread` | DTCM/ITCM data placed in `khr_hw_dtcm`/`khr_hw_itcm` at DS offsets |
| 7 | hang: ARM7 PXI callback mask | `InitOsPxiChannel` | shared 0x02ffff8c: every tag ready |
| 8 | fault 0x02fffc30 (`data_02fffc30` absolute) | `CTRDGi_HasValidModuleInfo` | absolute aliases in modelled regions point at host storage; no GBA cartridge (0xffff) |
| 9 | stub `func_02009c4c` (`CARDi_ReadRomWithCPU`) | `CARD_Init` | runtime card reads from the ROM file (`khr_card.c`) |
| 10 | fault 0x02056f64 (`u32 value0 = 0x2056f64U;`) | `func_0200911c` | main-RAM literals equal to a data symbol become that global |
| 11 | hang: card chip-id transfer | `func_02009b38` (card thread) | patch: the runtime gives the chip id |
| 12 | hang: DMA busy bit | `StartWordDmaTransfer` (`GX_Init`) | DMA engine (`khr_dma.c`), patch `MIi_DmaSetParameters` to start it |
| 13 | fault 0x020d9c20 (main arena lo) | `InitializeHeapHead` | patch `OS_GetInitArenaLo/Hi`: host arenas (`khr_arena.c`) |
| 14 | fault writing through `vectorSlot & ~0x800000` | `OS_InitException` | patch out the mirror store |
| 15 | stub `GXi_NopClearFifo128_` | `G3X_Init` | HAL C for GX FIFO and MTX routines (`port/hal/gx_mtx.c`) |
| 16 | fault 0x01fffea0, then a jump into `khr_hw_itcm` | `func_01ffa1f4`, `InitVBlankInterrupt` | ITCM data and function addresses become their symbols |
| 17 | hang: PXI send fails (FIFO error bit from 0xc408) | sound init | PXI to the runtime's ARM7 services (`khr_pxi.c`), patches to send/receive |
| 18 | hang: touch panel reply | `TP_WaitBusy` | SPI-device replies (NVRAM, TP, PM, MIC) |
| 19 | fault in `PMi_InsertList` (struct across dsd symbols) | sound init | every module's data units in one image per module at DS offsets |
| 20 | jump to garbage | `FS_LoadOverlay` | overlay load = re-initialise the overlay's data image (`khr_overlay.c`) |
| 21 | hang: card DMA read never completes | `ReadFileSync` | reads always take the CPU path (`CARDi_IsDmaReadable` = 0) |
| 22 | stub `MI_ReadUncompLZ8` | `StartStreamUncompress` | HAL C translation of the streaming LZ77 decoder |
| 23 | fault 0x04001000 (`u32 value0 = 0x4001000U;`) | `func_0200672c` | leaf-unit register locals redirected |
| 24 | NULL archive | `LoadPanelBgGraphics` | open |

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
