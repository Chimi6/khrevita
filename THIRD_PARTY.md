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
| `port/gpu/gpu2d.c`, `port/gpu/gpu2d.h` | `port/gpu/gpu2d.c`, `port/gpu/gpu2d.h` (the 2D engines; names changed, `khr_gpu2d_window_lines` added) | 2037f79a171524eafcf40a1d641b16da14667a64 |
| `port/gpu/vram_map.c`, `port/gpu/vram_map.h` | `port/gpu/vram_map.c`, `port/gpu/vram_map.h` (VRAM bank placement; names changed only) | 2037f79a171524eafcf40a1d641b16da14667a64 |
| `port/gfx/g3d_geometry.c`, `port/gfx/g3d.h` | `port/gfx/g3d_geometry.c`, `port/gfx/g3d.h` (the geometry engine; mod models, shadows, HUD and draw keys left out) | 2037f79a171524eafcf40a1d641b16da14667a64 |
| `port/gfx/g3d_interp.c`, `port/gfx/g3d_interp.h` | `port/gfx/g3d_interp.c`, `port/gfx/g3d_interp.h` (a 3D picture between two lists, for 60 fps; matched by material key alone, no model-draw groups, mods or markers) | 2037f79a171524eafcf40a1d641b16da14667a64 |
| `port/gpu/gpu3d.c`, `port/gpu/gpu3d.h` | `port/gpu/gpu3d.c`, `port/gpu/gpu3d.h` (the software 3D rasteriser, the reference; marker and mod cases left out; highlight shading fixed) | 2037f79a171524eafcf40a1d641b16da14667a64 |
| `port/sound/snd7.h`, `snd7_internal.h`, `snd7_native.h`, `snd7_os.h`, `snd7_alarm.c`, `snd7_bank.c`, `snd7_channel.c`, `snd7_command.c`, `snd7_driver.c`, `snd7_hw.c`, `snd7_os.c`, `snd7_seq.c`, `snd7_tables.c` | `port/sound/` (same names: the ARM7 sound driver in C; names changed, Re:coded's ARM7 table addresses and volume table, unmodelled cases logged instead of ending the process, `khr_snd7_channel_players` added) | 2037f79a171524eafcf40a1d641b16da14667a64 |
| `port/sound/channels.c`, `port/sound/channels.h` | `port/sound/channels.c`, `port/sound/channels.h` (the DS's sixteen sound channels; names changed, a per-channel block renderer added for the mixer) | 2037f79a171524eafcf40a1d641b16da14667a64 |
| `port/gpu/texdecode.c`, `port/gpu/texdecode.h` | `port/gpu/texdecode.c`, `port/gpu/texdecode.h` (the DS texture formats; names changed only) | 2037f79a171524eafcf40a1d641b16da14667a64 |

The MobiClip frame decoder comes from khdays-decomp
(https://github.com/Yokimitsuro/khdays-decomp, CC0 1.0), copied unchanged with a
source note at the top of each file:

| File here | Source in khdays-decomp | Commit |
|---|---|---|
| `port/movie/mobiclip_frame_core.cpp`, `.h`, `port/movie/mobiclip_reference.cpp`, `.hpp` | `libs/mobiclip/video/portable/` (same names) | 93535afd7ca082f3d856bbf1cadae65be16d44ba |

`port/third_party/stb_image.h` (v2.30) and `port/third_party/stb_vorbis.c`, unchanged, from https://github.com/nothings/stb at
2c980bb59875b0d32144a71867fbdebb2f77cd20, public domain or MIT (`port/third_party/stb_LICENSE.txt`): mods' PNG and Ogg Vorbis files.

The mods' folder layout, `mod.ini`'s fields and the names of files, 2D pictures and sounds follow khdays-port's (its README.md);
no code of it is used in `port/mods/`.

SDL2 (https://github.com/libsdl-org/SDL) is used under the zlib licence.

The settings menu's bitmap fonts (`port/render/khr_font.h`, made by `tools/gen_font.py`) are printable
ASCII rasterised from Noto Sans (Bold, SemiBold, Medium; Copyright 2022 The Noto Project Authors), under the
SIL Open Font License 1.1, whose text is in `port/render/fonts/OFL.txt`.
