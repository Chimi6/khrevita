# Fixed DS addresses in the game's C

The places where game C uses a fixed DS address as a pointer. The design
(Memory section of the spec) redirects these at build time to the runtime's
models, because the Vita cannot map memory at the DS's low addresses. This is the
input list for that work.

Decomp commit: `573efa6fd1f6ee10a2cf47d63593f8c7b9c24f06`. Regenerate with
`python3 -m tools.gen hwaddr` (writes `build/gen/hwaddr.json`:
`{"commit", "regions": {region: {address: ["source:line", ...]}}}`; the commit key
is an addition to the plan's format).

## What counts

Over the 11,837 C and data units (asm units excluded), with comments and strings
ignored:
- a hex literal right after a pointer cast, e.g. `*(vu16 *)0x04000304`, also
  `(vu16 *)(0x04001000 + 8)`; in a `#define` body it counts once, at the define;
- a `#define NAME 0x...` whose name appears right after a pointer cast (counted at
  the cast; the define alone does not count);
- each mention of a header macro (`include/**/*.h`) whose body casts an address,
  e.g. `REG_DIVCNT` (`(*(vu16 *)0x04000280)` in `nitro/hw.h`).

Plain integers do not count. Addresses outside the regions below (small offsets,
the GBA slot, the BIOS) are not reported.

## Uses per region

| Region | Range | Uses | Distinct addresses | Files | In data units |
|---|---|---:|---:|---:|---:|
| `io` | 0x04000000-0x04ffffff | 1,802 | 225 | 428 | 117 |
| `mainram` | other 0x02000000-0x02ffffff | 121 | 108 | 13 | 112 |
| `vram` | 0x06000000-0x06ffffff | 98 | 53 | 43 | 48 |
| `palette` | 0x05000000-0x05ffffff | 55 | 44 | 12 | 45 |
| `shared` | 0x027ff000-0x027fffff, 0x02fff000-0x02ffffff | 48 | 20 | 38 | 0 |
| `oam` | 0x07000000-0x07ffffff | 42 | 34 | 8 | 34 |
| `itcm` | 0x01ff8000-0x01ffffff | 2 | 2 | 2 | 0 |
| `dtcm` | 0x027e0000-0x027e3fff | 1 | 1 | 1 | 0 |
| total | | 2,169 | 487 | 477 | 356 |

## Most-used addresses

Register names are the NitroSDK's.

| Address | Register | Uses |
|---|---|---:|
| 0x04000000 | DISPCNT (main engine; also the I/O base in offset expressions) | 231 |
| 0x04001000 | DB_DISPCNT (sub engine; also the sub-engine base) | 131 |
| 0x0400000a | BG1CNT | 93 |
| 0x0400000c | BG2CNT | 71 |
| 0x0400000e | BG3CNT | 68 |
| 0x04000008 | BG0CNT | 60 |
| 0x0400100c | DB_BG2CNT | 59 |
| 0x0400100e | DB_BG3CNT | 54 |
| 0x04001008 | DB_BG0CNT | 48 |
| 0x0400100a | DB_BG1CNT | 48 |
| 0x04000060 | DISP3DCNT | 41 |
| 0x04000304 | POWCNT | 32 |
| 0x04000280 | DIVCNT | 30 |
| 0x04000014 | BG1HOFS | 26 |
| 0x0400001c | BG3HOFS | 26 |
| 0x04000208 | IME | 23 |
| 0x04000018 | BG2HOFS | 22 |
| 0x04000048 | WININ | 21 |
| 0x04000050 | BLDCNT | 21 |
| 0x04000600 | GXSTAT | 20 |

The most-used `shared` address is 0x02ffffa8 (13 uses: the ARM7's button and lid
word), then the vblank counter at 0x027ffc3c/0x02fffc3c and 0x02fffc00.

## Redirection each region needs (input to the runtime plan)

- `io`: an I/O register model in `port/runtime/`. Casts become accesses to a host
  register array; registers with side effects on write (DMA, divider and square
  root, IME/IE/IF, GX FIFO and geometry commands, POWCNT, VRAMCNT) become calls.
  The 2D and 3D engines read the array each frame. Offset expressions from
  0x04000000/0x04001000 mean the base itself must redirect, not only named
  registers.
- `shared`: a host struct for the shared work area, written by the runtime's ARM7
  services (buttons/lid at 0x02ffffa8, vblank count, boot and arena fields).
- `palette`, `vram`, `oam`: host arrays owned by the VRAM model; VRAM addresses go
  through the bank mapping set by VRAMCNT. Most of the palette and OAM uses are in
  data units (tables of destination addresses), so data tables need the same
  redirection, at link time or at start-up.
- `mainram`: 112 of 121 are in generated data words (`src/*/data/`), e.g. eleven
  `(void *)0x02020202` in arm9 rodata, which looks like a byte pattern rather than a
  pointer. Each needs a look: a real pointer to a game object becomes a symbol
  reference; a coincidental value stays an integer. The few in code (OS arena
  bounds such as 0x023e0000 and 0x02000000) come from the runtime's memory layout.
- `itcm`, `dtcm`: OS arena bounds only (`OS_GetInitArenaLo`, `InitVBlankInterrupt`);
  the runtime supplies them.
