Third-party code
================

The game code comes from the Kingdom Hearts Re:coded matching decompilation, used
as a git submodule (`external/kh-recoded-decomp`, the owner's fork of
https://github.com/kh-recoded-decomp/kh-recoded-decomp). Its original code and
tooling are MIT; its `eu/` tree is CC0. It is not copied into this repository.

Code adapted from khdays-port (https://github.com/Yokimitsuro/khdays-port,
MIT, Copyright (c) 2026 Yokimitsuro and contributors) is listed below with the
source path and commit it came from. Each such file also keeps a source note at
its top.

| File here | Source in khdays-port | Commit |
|---|---|---|
| `port/hal/os_cpu.c` | `port/hal/sdk_os.c` (interrupt bits, lock ids) | 2037f79a171524eafcf40a1d641b16da14667a64 |
| `port/hal/os_irq.c` | `port/hal/sdk_irq.c` (IRQ dispatch and thread-switch return path) | 2037f79a171524eafcf40a1d641b16da14667a64 |
| `port/hal/os_context.c` | `port/hal/sdk_thread.c` (OS_InitContext register image) | 2037f79a171524eafcf40a1d641b16da14667a64 |
| `port/runtime/khr_backup.c` | `port/runtime/core/arm7.c` (backup memory service: request protocol, identify) | 2037f79a171524eafcf40a1d641b16da14667a64 |
| `port/gpu/gpu2d.c`, `port/gpu/gpu2d.h` | `port/gpu/gpu2d.c`, `port/gpu/gpu2d.h` (the 2D engines; names changed only) | 2037f79a171524eafcf40a1d641b16da14667a64 |
| `port/gpu/vram_map.c`, `port/gpu/vram_map.h` | `port/gpu/vram_map.c`, `port/gpu/vram_map.h` (VRAM bank placement; names changed only) | 2037f79a171524eafcf40a1d641b16da14667a64 |
| `port/gfx/g3d_geometry.c`, `port/gfx/g3d.h` | `port/gfx/g3d_geometry.c`, `port/gfx/g3d.h` (the geometry engine; mod models, shadows, HUD and draw keys left out) | 2037f79a171524eafcf40a1d641b16da14667a64 |
| `port/gpu/gpu3d.c`, `port/gpu/gpu3d.h` | `port/gpu/gpu3d.c`, `port/gpu/gpu3d.h` (the software 3D rasteriser, the reference; marker and mod cases left out) | 2037f79a171524eafcf40a1d641b16da14667a64 |
| `port/gpu/texdecode.c`, `port/gpu/texdecode.h` | `port/gpu/texdecode.c`, `port/gpu/texdecode.h` (the DS texture formats; names changed only) | 2037f79a171524eafcf40a1d641b16da14667a64 |

SDL2 (https://github.com/libsdl-org/SDL) is used under the zlib licence.
