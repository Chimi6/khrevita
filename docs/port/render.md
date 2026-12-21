# Rendering: the 3D pipeline

The DS's 3D in three parts, each usable on its own:

    game C --(GX register hook, block sends, DMA)--> geometry engine --(polygon lists)--> renderer
           render/khr_gx.c                           gfx/g3d_geometry.c                    render/khr_gl3d.c (GL ES 2)
                                                                                           gpu/gpu3d.c (software reference)

The 3D picture is engine A's BG0: the 2D engine (`gpu/gpu2d.c`) composes it with the BG and OBJ
layers by the DS's priority, window and blending rules (`KhrGpuInput.layer3d`), so the 2D
composition path is unchanged and the 3D sits under or over each 2D layer as on the DS.

## Getting the commands: the GX register hook (`render/khr_gx.c`)

The I/O registers are plain memory (`docs/port/memory.md`), so a store to a geometry command port
does nothing by itself. `KHR_HW` (`port/include/khr_hw.h`), which the build puts around every fixed
DS address in the game's C, sends the addresses 0x04000400-0x040006a3 to `khr_gx_reg`:

- A command port or GXFIFO address hands out its word in `khr_hw_io`, which holds a marker value,
  and arms it. The game's store replaces the marker. At the next use of any geometry register, a
  block send or VBlank, every armed word that changed goes to the geometry engine in the order the
  words were handed out (GXFIFO words 0x400-0x43f as packed FIFO words, 0x440-0x5ff as port stores)
  and gets its marker back. `reg_G3_X = v` evaluates the address at each store, so runs of stores
  arrive one by one, in order.
- An armed word still holding the marker stays armed (up to 32): pointers formed at the top of a
  function (`SetupDisplayRegs`) are delivered when stored through. When a word handed out since the
  last delivery was not stored to, the store went beside it (the SDK's `G3_Direct1` adds the
  command's offset to MTX_MODE's address): every port word is then looked at and the changed ones
  delivered.
  A word handed out again counts as a fresh hand-out (NNS G3D's NODEMIX names MTX_MODE's word
  and stores at offsets from it several times in a row: MODE, STORE, IDENTITY, MODE must arrive in
  that order).
- The build maps a constant offset added to a base inside the cast with the base
  (`(0x04000000 + 0x440)` becomes `KHR_HW(0x04000000 + 0x440)`, a hooked port) rather than as the
  I/O block plus 0x440, which the hook would only see in a later scan.
- `NNSi_G3dFuncSbcNODEMIX` stores through a struct of registers several times; a port patch
  (`port/patches/itcm/NNSi_G3dFuncSbcNODEMIX_01ffec28.patch`) names the registers at each use.
- Status and result reads (GXSTAT, RAM_COUNT, the position/vector test results, the clip and vector
  matrices) find their words brought up to date first; a GXSTAT store (stack error acknowledge,
  FIFO IRQ mode) is seen at the next use.
- Block sends: `MIi_CpuSend32`, `MIi_CpuCopy32`, `MI_Copy36B/48B/64B`, `GX_SendFifo48B`,
  `GXi_NopClearFifo128` (`port/hal/`) and word DMA (`runtime/khr_dma.c`) to a GX address go to the
  engine as words.
- At each VBlank `khr_gx_check` reports (on stderr, the first 16) any port word that changed and was
  not delivered: a store path the hook misses.

## The geometry engine (`gfx/g3d.h`, `gfx/g3d_geometry.c`)

Adapted from khdays-port (`THIRD_PARTY.md`): every command (matrices and stacks, lighting, texture
coordinate generation, polygon attributes, the four primitive types, box/position/vector tests,
viewport, SwapBuffers) in the DS's fixed point as GBATEK gives it. Plain C, no host dependencies.
Commands run at once (no FIFO, never busy). Each SwapBuffers closes a list:

- `polys`/`verts`: clipped polygons through the viewport (screen x, y in pixels, z/w, w, 6-bit
  colours, texel coordinates with 4 fractional bits, POLYGON_ATTR/TEXIMAGE_PARAM/PLTT_BASE), in
  drawing order (opaque, then translucent, Y-sorted unless SwapBuffers asked for manual order).
  Polygons beyond the DS's 2048-polygon / 6144-vertex RAM are kept and marked
  `KHR_G3D_BEYOND_DS`; both renderers leave them out as the DS does.
- `pre`/`pre_verts`/`pre_info`: the same polygons before clipping, in clip space, with a key
  (material hash and place among that material's polygons), so that a picture between two lists
  can be made by placing vertices between them and finishing again (`khr_g3d_finish`).

At VBlank the oldest closed list becomes the one shown (`khr_g3d_shown`), and the one shown before
is kept (`khr_g3d_previous`): the last two frames' lists for 60 fps interpolation (milestone 5;
khdays-port's `gfx/g3d_interp.c` is the model, not ported yet).

## The GL ES 2 renderer (`render/khr_gl3d.c`)

Draws a list into a framebuffer object of its own (RGBA8 colour, 24-bit depth and 8-bit stencil
through `GL_OES_packed_depth_stencil`, else 24/16-bit depth without stencil) and reads it back as
the 2D engine's 3D layer. Only GL ES 2.0 core features plus that common extension, so vitaGL runs
it. Polygons are fanned into triangles and drawn in batches of polygons that share texture and
state, one vertex buffer upload per frame.

| DS feature | Here |
|---|---|
| Perspective-correct colours and texture coordinates | Exact in kind (GL interpolates over 1/w): vertices are multiplied back by w in the vertex shader |
| Edge-then-row interpolation of polygons with four or more vertices | A polygon whose attributes over w are not one plane on screen (a texture on a trapezoid, non-planar vertex colours) is cut into bands of at most 2 pixel rows between its vertices' rows, the cut points interpolated along its edges as the DS does; planar polygons stay one fan. Approximated (bilinear across a band against the DS's per-row linear): a fan put the system sectors' wall textures up to 20 texels off |
| Z-buffer (z/w) | GL depth, 24 bits; the rear plane's clear depth mapped the same way |
| W-buffer (SwapBuffers bit 1) | Depth from w, interpolated linearly in screen space (the DS interpolates it per pixel): approximated |
| Depth test less / equal (POLYGON_ATTR bit 14) | GL_LESS; "equal" (the DS's +-0x200 window) as GL_LEQUAL: approximated |
| Translucent depth write (bit 11) | glDepthMask |
| Texture formats (all seven), colour 0 transparent, palettes | Decoded on the CPU (`gpu/texdecode.h`) from the VRAM texture and palette slots as VRAMCNT maps them; cached by parameters and a hash of the bytes read, uploaded again only when they change |
| Repeat, flip, clamp | GL_REPEAT, GL_MIRRORED_REPEAT, GL_CLAMP_TO_EDGE (DS textures are powers of two) |
| Modulate, decal, toon, highlight, shadow colour | The DS's integer formulas on 6-bit values in the fragment shader; toon table as a 32x1 texture. Toon: texel times the toon colour; highlight: texel times the vertex colour, plus the toon colour (DeSmuME's rasteriser; the earlier form, toon colour in place of the vertex colour, turned the Stat Matrix's CPU black: boot log stop 90). Both renderers |
| Alpha test (DISP3DCNT bit 2) | discard at alpha <= ALPHA_TEST_REF (alpha 0 always) |
| Alpha blending (bit 3) | Premultiplied alpha: a translucent pixel over the transparent rear plane keeps its colour (the DS's rule), over opaque pixels blends by its alpha. The DS keeps the larger alpha; here alphas combine as a + d(1 - a): approximated (differs only over translucent pixels) |
| Translucent polygon IDs (no blending twice over the same ID) | Stencil bits 0-6 |
| Shadow volumes (mode 3) | Stencil bit 7: mask polygons mark where their depth test fails, shadow polygons draw there and clear it: approximated |
| Fog (bit 7, alpha-only bit 6, shift, offset, density table, colour) | Per fragment by its own depth (the DS fogs the finished picture by its frontmost depth): differs only under translucent polygons |
| Rear plane colour, alpha, depth, fog bit | glClear (the fog bit of the rear plane is not used) |
| Rear plane bitmap (bit 14) | Not drawn: the plain clear colour stands for it |
| Edge marking (bit 5) | Not drawn (needs a polygon-ID pass) |
| Anti-aliasing (bit 4) | Not drawn |
| Wireframe (alpha 0) | GL_LINES along the edges, opaque |
| Lines and dots (polygons with no area) | Not drawn |
| 1-dot polygon depth threshold (0x610), polygon RAM overflow flags | Not modelled |

The readback unpremultiplies to the layer format (6-bit RGB, 5-bit alpha); very low alphas lose
colour precision.

## The software reference (`gpu/gpu3d.c`)

khdays-port's rasteriser of the same lists, GBATEK's arithmetic. It draws the 3D when there is no
GL ES context, and it is what the tests and `KHR_RENDER3D=check` compare the GL renderer with.

## Contexts and switches

- Window: `host/sdl2/video.c` asks SDL for a GL ES 2.0 window context; the 3D draws with it and
  the finished picture is presented as one textured quad (`render/khr_gl_present.c`). Without one
  (or with `KHR_NO_GL=1`) SDL's software renderer presents and the 3D gets an offscreen context.
- Headless (`KHR_HEADLESS=1`) and fallback: `host/linux/gl_offscreen.c` makes an EGL context on
  Mesa's surfaceless platform, else the default display with a pbuffer, else Mesa's software EGL
  device. Without any, the 3D is drawn by the software reference.
- `KHR_RENDER3D=soft`: always the software reference. `KHR_RENDER3D=check`: both, the GL picture
  used, the differing pixels reported per frame.

## Tests

`build/linux/g3d_test` (`port/tests/g3d_test.c`, also `ctest` in `build/linux`): hand-written
command streams (ports and packed FIFO words) through the geometry engine and the GX hook
(including the base-plus-offset and early-pointer forms), checked as lists and as pixels of the
reference rasteriser, and every picture also drawn by the GL ES 2 renderer and compared with the
reference (skipped, and said, when no offscreen context can be made).

## Title screen check

    KHR_HEADLESS=1 KHR_RENDER3D=check KHR_DUMP_FRAME=1450 KHR_DUMP_DIR=build/dumps build/linux/khrevita <rom>

Frame 1450: the "Re:coded" part of the logo, under the 2D "KINGDOM HEARTS", is 3D and now shows
(yellow lettering on a dark plate, as on the DS). GL and the reference differ in 3 pixels of 49,152 (none by more than 4 steps); during
the fade-in (frames ~1100-1220) a few hundred pixels differ by rounding of translucent blending.

## Next

- Scaled 3D: the renderer already draws at `scale` x 256x192; the 2D composition then needs the
  composition records (`khr_gpu2d_frame_ex`, khdays-port's approach) applied on the GPU instead of
  the 256x192 readback. That also removes the readback, which matters on the Vita.
- 60 fps: interpolate between `khr_g3d_previous()` and `khr_g3d_shown()` (port khdays-port's
  `gfx/g3d_interp.c`).
- Edge marking (a polygon-ID target), the rear-plane bitmap, lines and dots, W-buffer depth per
  pixel (`GL_EXT_frag_depth` where present).
