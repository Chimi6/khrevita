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

`port/third_party/monocypher.c` and `.h` (4.0.2, by Loup Vaillant), unchanged, from https://monocypher.org/download/monocypher-4.0.2.tar.gz
(its published SHA-512 begins bf275d4c53ff94af; both files compared byte for byte with `src/` in that archive and in the same release on GitHub, 24 December 2026: SHA-256
afe2b098c8569577a84488e0b98d276d1fba6506adea68bb9241a52111734c59 and f78bb31255cfb7beba66afd2137f5194c8a025cf40488b6cc1e295234d43f374), BSD 2-Clause or CC0 (`port/third_party/monocypher_LICENCE.md`, in the package `licenses/monocypher.txt`): X25519 for
Tag Mode's server (`port/runtime/khr_post.c`).

The mods' folder layout, `mod.ini`'s fields and the names of files, 2D pictures and sounds follow khdays-port's (its README.md);
no code of it is used in `port/mods/`.

SDL2 (https://github.com/libsdl-org/SDL) is used under the zlib licence, by the Linux build only.

The settings menu's bitmap fonts (`port/render/khr_font.h`, made by `tools/gen_font.py`) are printable
ASCII rasterised from Noto Sans (Bold, SemiBold, Medium; Copyright 2022 The Noto Project Authors), under the
SIL Open Font License 1.1, whose text is in `port/render/fonts/OFL.txt`.

In the Vita package
-------------------

`khrevita.vpk` holds this file and the licence texts in its `licenses` folder (on the console: `ux0:app/KHRV00001/licenses`; here: `licenses/`).
Beside the code above, these libraries of VitaSDK are linked into its program, unchanged:

| Library | Version | Licence | Text |
|---|---|---|---|
| [vitaGL](https://github.com/Rinnegatamante/vitaGL), Copyright 2017-2023 Rinnegatamante | a226645aa83088ec6824b3e2c695c9bdf5b51217 | LGPL 3.0 or later | `LGPL-3.0.txt`, `GPL-3.0.txt`; parts by others: `vitaGL-parts.txt`, `Apache-2.0.txt` |
| [vitaShaRK](https://github.com/Rinnegatamante/vitaShaRK), Copyright 2017-2020 Rinnegatamante | v.1.7 | LGPL 3.0 or later | `LGPL-3.0.txt`, `GPL-3.0.txt` |
| [math-neon](https://github.com/Rinnegatamante/math-neon), Copyright (c) 2015 Lachlan Tychsen-Smith | 0faab814782c071ff4015527f1ca955ab1ccc470 | MIT | `math-neon.txt` |
| [newlib](https://github.com/vitasdk/newlib) (the C library) | 64aa7aa33d4f380451a1f100d19589226cdad334 | BSD and similar | `newlib.txt` |
| [vita-headers](https://github.com/vitasdk/vita-headers) (the system's import stubs) | ebc8f4f7ac8313fe4f74ca95724116b224bad184 | MIT | `vita-headers.txt` |
| libgcc and libstdc++ of GCC 15.2.0 | with VitaSDK | GPL 3.0 with the GCC Runtime Library Exception | (the exception lets a program carry them under any terms) |

khReVita uses vitaGL and vitaShaRK, which are covered by the GNU Lesser General Public License. You may change them and build khReVita again with
your own versions: this repository has all of its source and build steps (docs/port/vita.md), and the sources of both libraries are attached to each
release as `library-sources.tar.gz`. Nothing in khReVita's own terms forbids taking the program apart to do so.

Two GPL parts that come with those libraries are left out of the program: SceShaccCgExt and vitaGL's GLSL preprocessor. Code of ours takes their
place (`port/host/vita/shacccg_ext.c`, `port/render/khr_glslpp.c`).
