# Rendering: the 3D pipeline

The DS's 3D in three parts, each usable on its own:

    game C --(GX register hook, block sends, DMA)--> geometry engine --(polygon lists)--> renderer
           render/khr_gx.c                           gfx/g3d_geometry.c                    render/khr_gl3d.c (GL ES 2)
                                                                                           gpu/gpu3d.c (software reference)

The 3D picture is engine A's BG0: the 2D engine composes it with the BG and OBJ layers by the DS's
priority, window and blending rules, on the GPU from the 3D's own texture (below, "2D on the GPU") or in
software from a read-back (`KhrGpuInput.layer3d`), so the 3D sits under or over each 2D layer as on the DS.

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
  (Since 2026-12-24 only in headless runs, or with `KHR_3D_LIMIT=1`: played, every polygon is drawn, `khr_g3d_unlimited`. With a high-poly Sora in Castle Oblivion the White
  Rabbit and a card soldier came and went: the limit left them out of every second picture.)
  Polygons beyond the DS's 2048-polygon / 6144-vertex RAM are kept and marked
  `KHR_G3D_BEYOND_DS`; both renderers leave them out as the DS does.
- `pre`/`pre_verts`/`pre_info`: the same polygons before clipping, in clip space, with a key
  (material hash and place among that material's polygons), so that a picture between two lists
  can be made by placing vertices between them and finishing again (`khr_g3d_finish`).

A vertex is 24 bytes in either list (four floats or integers for its place, a byte for each colour, 16 bits for each texel coordinate), a polygon 28: 7,500 to 15,000 vertices a
list pass through the A9's caches several times, and what is not in them is what costs most. `khr_g3d_list_hash` hashes them as they lay before (40 and 36 bytes), so that old hashes still hold.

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
| Edge-then-row interpolation of polygons with four or more vertices | A polygon whose attributes over w are not one plane on screen (a texture on a trapezoid, non-planar vertex colours) is drawn by a second program section by section (between its vertices' rows, where its left and right edges are single edges; indexed, two corners a row): each corner carries the left and right edges' values at its row (x, 1/w, attributes over w, z), drawn with w = 1 so GL interpolates them linearly by row, and the fragment interpolates between them by its x and divides by 1/w, as the reference does. Exact (`g3d_test`: 0 pixels differ at tolerance 0; two-row bands 1,487, a fan 11,240); planar polygons stay one fan. `KHR_BAND=1` bands, `0` fans (measuring) |
| Z-buffer (z/w) | GL depth, 24 bits; the rear plane's clear depth mapped the same way |
| W-buffer (SwapBuffers bit 1) | Depth from w, interpolated linearly in screen space (the DS interpolates it per pixel): approximated |
| Depth test less / equal (POLYGON_ATTR bit 14) | GL_LESS, a front over an opaque back also at equal depth (below); "equal" (the DS's +-0x200 window) as GL_LEQUAL: approximated |
| Translucent depth write (bit 11) | glDepthMask |
| Texture formats (all seven), colour 0 transparent, palettes | Decoded on the CPU (`gpu/texdecode.h`) from the VRAM texture and palette slots as VRAMCNT maps them; cached by parameters and a hash of the bytes read, uploaded again only when they change |
| Repeat, flip, clamp | GL_REPEAT, GL_MIRRORED_REPEAT, GL_CLAMP_TO_EDGE (DS textures are powers of two) |
| Modulate, decal, toon, highlight, shadow colour | The DS's integer formulas on 6-bit values in the fragment shader; toon table as a 32x1 texture. Toon: texel times the toon colour; highlight: texel times the vertex colour, plus the toon colour (DeSmuME's rasteriser; the earlier form, toon colour in place of the vertex colour, turned the Stat Matrix's CPU black: boot log stop 90). Both renderers |
| Alpha test (DISP3DCNT bit 2) | discard at alpha <= ALPHA_TEST_REF (alpha 0 always) |
| Alpha blending (bit 3) | Premultiplied alpha: a translucent pixel over the transparent rear plane keeps its colour (the DS's rule), over opaque pixels blends by its alpha. The DS keeps the larger alpha; here alphas combine as a + d(1 - a): approximated (differs only over translucent pixels) |
| Translucent polygon IDs (no blending twice over the same ID) | Stencil bits 0-6 |
| Shadow volumes (mode 3) | Stencil bit 7: mask polygons mark where their depth test fails, shadow polygons draw there and clear it: approximated. Not on opaque pixels of the shadow's own ID (below) |
| Fog (bit 7, alpha-only bit 6, shift, offset, density table, colour) | Per fragment by its own depth (the DS fogs the finished picture by its frontmost depth): differs only under translucent polygons |
| Rear plane colour, alpha, depth, fog bit | glClear (the fog bit of the rear plane is not used) |
| Rear plane bitmap (bit 14) | Not drawn: the plain clear colour stands for it |
| Edge marking (bit 5) | Not drawn (needs a polygon-ID pass) |
| Anti-aliasing (bit 4) | Not drawn |
| Wireframe (alpha 0) | GL_LINES along the edges, opaque |
| Lines and dots (polygons with no area) | Not drawn |
| 1-dot polygon depth threshold (0x610), polygon RAM overflow flags | Not modelled |

### Like the DS (`KHR_3D_DS`)

Five things the DS does that GL does not do by itself, found by the oracle (`oracle.md`). `KHR_3D_DS=<sum of the bits>` leaves the
others out, for comparing and measuring (default 31, all; 0 none):

| Bit | What the DS does | How | Cost |
|---|---|---|---|
| 1 | A pixel of alpha 31 of a polygon with a translucent texture (A3I5, A5I3) is an opaque one: it writes depth, covers pixels of its own ID and belongs to no translucent ID | Known once per texture (`Texture.full`, `partial`) and batch: only opaque pixels, drawn as an opaque batch; none, as before; both, drawn twice: first the opaque texels (the alpha test at 30), then the whole batch, whose opaque pixels fail GL_LESS against themselves. No shader changed | 6.6 more draw calls a frame on average over the 697 shots (median 4, 9 in 10 at most 16, most 49, in system sectors full of prizes) on ~83. Looking only at the texels a polygon uses saves none (6.22 -> 6.18), leaving out batches nothing translucent touches a fifth, for a comparison of all pairs: not done |
| 2 | A front-facing polygon covers an opaque back-facing one at the same depth | Backs that can write opaque pixels are drawn 2^-20 (z/w) farther; `gpu3d.c` keeps the facing of a pixel's last opaque polygon | One area a two-sided polygon |
| 4 | A shadow leaves opaque pixels of its own polygon ID alone (Sora, ID 63: his legs were in his own shadow) | Opaque batches of ID 63 mark the stencil 0x7f when the list has shadows of ID 63 (the only ID used); those test bit 6 too | Stencil writes for Sora |
| 8 | The depth inside a quad goes by edge and row, as its colours do | The quad program's colours did, but the depth test uses GL's two triangles, up to a quarter of the fourth corner's distance from the plane off. Sections more than 4 steps (of the 15-bit depth) off are cut into bands | 23 vertices a frame (1 %) |
| 16 | Every polygon gets at least one row, and a row whose centre lies on its upper edge | A polygon between two rows is made a pixel thick, an upper edge on a centre moved up by 1/128 pixel | Two comparisons a polygon |

Not done, tried over all shots:
- Whole-pixel vertices for flat polygons (constant z and w): sampled at the pixel's corner the title's logo becomes exact (1,006 far pixels to
  0), but the side-scrolling stages get up to 4,018 more; sampled at its centre the Stat Matrix, exact now, gets up to 632. And moving
  pieces would go in steps.
- One column at least for a polygon between two columns: 1,200 far pixels more in all.
- The DS's blend weights, (alpha + 1) / 32: 224 shots nearer, 97 farther, 0.2 % of the far pixels; what is left is that the DS cuts
  each blend to whole 6-bit steps (glows of many layers come out lighter here: `traverse9` 4800, `continue_awakening` 3000).

The readback unpremultiplies to the layer format (6-bit RGB, 5-bit alpha); very low alphas lose
colour precision.

## The software reference (`gpu/gpu3d.c`)

khdays-port's rasteriser of the same lists, GBATEK's arithmetic. It draws the 3D when there is no
GL ES context, and it is what the tests and `KHR_RENDER3D=check` compare the GL renderer with.

## When a picture is drawn

On the DS a SwapBuffers takes effect at the next VBlank (line 192), and the list is drawn from line 214 on with the texture and
palette memory of then. Between the two the game loads what the list needs: its main loop sleeps in `OS_WaitVBlankIntr` and, woken,
empties the queue of VRAM loads (`func_02014008`; not its VBlank interrupt handler, as was thought first). The port drew at line 192,
before both, so what came in that VBlank was a frame late: in Castle Oblivion's event 28 Sora was a black silhouette for one frame.

Now `khr_display_vblank` only begins the picture (registers, 2D memory, the list), and `khr_display_loaded` draws it: called at the
end of `func_02014008` (a patch), right after the handler when the game was at work and not asleep as the VBlank came (it does not get
to its loads before the DS draws either), and otherwise at the game's next sleep or the next VBlank. The 2D stays that of the VBlank, so no
picture moves: 0 of 737 play-test shots changed, and of event 28's frames 5190-5215 only 5,200. With the render thread the game
hands over twice, the 2D and the list at the VBlank, the textures after the loads; the thread sleeps in between (42 us on average on a PC,
host clock; the Vita's is not measured).

Checked on the oracle: the ROM, sent to the same event by writing what `KHR_GOTO` writes, changes Sora's picture from one frame to
the next without a black one, and in the 3,500 frames from there on no frame is darker than both its neighbours by 400 pixels.
To see it: `KHR_GOTO=2200:800,0+2400:0,40,1,-1,28` with `oblivion2.txt`'s keys from the save of `traverse16.txt`, frames 5199 to 5201.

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

Command streams: `KHR_G3D_RECORD=<file>:<frame>:<vblanks>` records what the game sends the geometry engine (with a snapshot of its
state); `build/linux/g3d_replay <file>` (and `tools/arm.sh test`, on `build/g3d/*.g3d`) replays it through the C and the NEON paths and compares every
list; `KHR_G3D_BENCH=<file>[,<reps>]` times it on the Vita. The recordings hold game data: never committed.

## Title screen check

    KHR_HEADLESS=1 KHR_RENDER3D=check KHR_DUMP_FRAME=1450 KHR_DUMP_DIR=build/dumps build/linux/khrevita <rom>

Frame 1450: the "Re:coded" part of the logo, under the 2D "KINGDOM HEARTS", is 3D and now shows
(yellow lettering on a dark plate, as on the DS). GL and the reference differ in 3 pixels of 49,152 (none by more than 4 steps); during
the fade-in (frames ~1100-1220) a few hundred pixels differ by rounding of translucent blending.

## 2D on the GPU (`render/khr_gl2d.c`)

The software engines (`gpu/gpu2d.c`) took 98-115 ms a frame on the Vita; the 2D is now composed with GL ES 2
from the same register, palette, OAM and VRAM model, following the reference's rules step by step:

- What a sprite's corners hand to its dots has to be small numbers: the Vita's GPU seems to pass them on with some 16 bits (inferred from
  pictures of the console). A palette's address (21 bits) came out a whole palette too low in some triangles: white marks over TIME in the menus.
  `KHR_GL_COARSE=1` cuts them so on the PC, and `sprite_test` compares random sprites with the software engine both ways.
- Memory: every 2D VRAM area as the engines see it through VRAMCNT's page tables, the extended palettes and
  the standard palettes, end to end in one LUMINANCE_ALPHA texture of 512 x 1122 (two bytes a texel, 1 KiB
  a row; the OBJ extended palettes take a 16 KiB page as in `vram_map.c`). Each frame only the 16 KiB pages
  whose bytes changed are sent. Which bytes may have changed comes from the write paths (`khr_vram_written`: the
  HAL's copies, clears and decompressors, DMA, VRAMCNT bank moves, the movie blit, the SDK's BG pointer getters
  and two NNS screen writers, as patches): only those 1 KiB granules, pages whose storage moved, and a sixteenth
  of the rest each frame (stores the game's C makes through pointers of its own; a granule found that way is
  then looked at every frame for 600 frames) are compared, and the sprites' extended palettes always (the game fades single colours there with plain writes). `KHR_RENDER2D=check` (and `KHR_DIRTY=0`) compares
  everything and reports changes no write announced (none left in the scripts). On the Vita the texture is a
  ring of four written in place (`vglGetTexDataPointer`, checked at start): vitaGL copies a whole texture the
  GPU may still read at every `glTexSubImage2D` (7 ms a frame for 1.1 MiB).
- Each engine's four BG layers and its OBJ layer have targets of their own, kept between frames: a layer is
  drawn again only when its uniforms or the memory it reads (rows of the texture, the palette's quarters, OAM)
  changed, and a screen composed again only when a layer, its uniforms or the window lines changed or the 3D is
  in it (`KHR_2D_CACHE=0` draws everything; the profile counts passes and compositions). The BG layers are drawn by one small
  program per kind (text 16/256 colours, affine, extended affine, 256-colour and large bitmaps, direct
  bitmaps), with mosaic; each texel holds the 5-bit colour times 8 and whether it is opaque. The OBJs are
  quads in reverse DS priority order (attribute 2's priority, then the OAM index), so that the one the DS
  shows is drawn last; a texel's colour shares its bytes with its priority and mode, and the OBJ window's
  sprites mark the alpha channel in a second pass.
- One composition program per engine: the windows (per-line vertical flags from
  `khr_gpu2d_window_lines`, x ranges as uniforms), the first two layers by priority under the window mask,
  BLDCNT's blending, brightening and darkening, the 3D's own alpha over a second target and the master
  brightness, all in the DS's integer steps (floats holding integers, exact below 2^24). Picks and effects
  are weights (step, mix), never branches: the Vita's shader compiler failed on branches on uniforms.
- A second composition program for screens where nothing blends (BLDCNT with no effect and no second target, the
  master brightness off): the front layer's colour only, which is what the full one gives then; about half the
  GPU work, and most fields and battles qualify (`KHR_2D_PLAIN=0`: always the full one; docs/port/vita.md
  "Toward 60 in fields").
- The 3D layer is the 3D renderer's colour texture itself (premultiplied), turned into the layer's 6-bit
  colour and 5-bit alpha as the read-back did; with `KHR_SCALE=N` the 3D and the composition are drawn
  N x 256x192 (the 2D at the DS's dots). The read-back of the 3D is gone from the GPU path.
- Not modelled, as in the reference: OBJ mosaic, a bitmap OBJ's alpha. The VRAM and main-memory display
  modes go to the software engine for that engine (its picture uploaded); so does engine A when the 3D
  could only be drawn in software.
- The programs (OBJ, composition, five BG kinds, the 3D, the layout) are made once at start; on the Vita
  their compiled binaries are kept in `ux0:data/khrevita/shaders` (`render/khr_glcache.c`,
  `KHR_SHADER_CACHE`): the first start compiles them (~6 s each), later starts load them. The watchdog
  waits while the compiler runs.

`KHR_RENDER2D=gpu|soft|check`: the GPU (the default with a window and on the Vita), software (the default
headless), or both with the GPU's picture used and each engine's differing pixels reported
(`khrevita: 2D check frame N engine A: D of 49152 pixels differ (largest d of 255)`); `KHR_CHECK_PERIOD=N`
composes and checks every Nth frame of a headless run, not just the dumped ones. Check mode draws at scale
1 and never widens.

Result (2026-12-21, Linux, offscreen EGL on Mesa): all eight input scripts with `KHR_CHECK_PERIOD=15`,
25,150 engine frames from the boot logos, title, movies, fields, battles, menus, the Stat Matrix, saves and
loads to Traverse Town: **0 pixels differ** in every frame (no tolerance needed). `tools/playtest.py
--render2d check` reports the same for its 98 shots.

## Sharper 3D (it goes with the power mode, docs/port/vita.md "Four modes"; `khr_sharp`, `khr_layout_sharp_size`)

The DS's vertices have fractions of a pixel, so the same list can be drawn at any size. Three levels:

| Level | The 3D's picture (Widescreen field) | Shown |
|---|---|---|
| Original | 338 x 192, the DS's own | as before, byte for byte |
| Sharp | 676 x 384, twice that | scaled to the screen with linear filtering |
| Sharpest | 960 x 544: one pixel for each the layout shows (725 x 544 in 4:3, 480 x 360 in menus) | as it is |

- **The 2D stays at the DS's dots and is laid over it.** Engine A's screen is then not put together at the 3D's size (the full composition
  costs the Vita ~8 ms for 65,000 pixels): the compositor makes a 2D-only picture of 256 (338) x 192, `rgb` what the 2D adds and `alpha` how much
  of the 3D comes through (`split_*` in `khr_gl2d.c`), and the layout draws `rgb + alpha x 3D` straight to the screen (`khr_gl2d_lay`). Windows, blending,
  brightness and master brightness are all linear in the 3D's colour, so one factor says it all. It is drawn again only when the 2D changes, not for every 3D picture.
  Where the rear plane is not opaque (menus, the title) a second picture holds what lies behind the 3D.
- **Short programs** ("3D lean"): modulated polygons without the DS's 6-bit steps, the fog's table read ready mixed. Decals, toon and fog on alpha alone keep the
  full programs. `KHR_3D_LEAN=0` draws all with the full ones.
- Rows: the "at least one row" rule (`fix_rows`) goes by the larger picture's rows, wire frames are as thick as before.
- Not for screens shown in a see-through or keyed box, the software 3D, or `KHR_RENDER2D=check`.
- `KHR_SHARP=0|1|2` or `<w>x<h>` sets it for a run (headless with `KHR_RENDER2D=gpu`).

Checks: `g3d_test` draws every case at 2x and 3x too (inside areas of one colour no pixel differs). With the 3D at 256x192 and the full programs, the laid picture
against the play tests' 781 shots: 757 have no pixel more than 12 of 255 off (the 3D keeps 6 bits a colour here, the DS's composition 5); of the other 24 the worst are
edges of translucent 3D over a screen that is no blending target (230 pixels round the title's logo), which the DS shows unblended.
All 781 were drawn at Sharpest and compared: what differs is finer edges and textures. Lines and slivers the DS's dots fell between now show (the First District's falling
letters have a thin vertical line). The picture is 1 of 255 darker on average.

**Multisampling**: vitaGL has `GL_EXT_multisampled_render_to_texture` only when built with `HAVE_ACCURATE_MSAA=1`; VitaSDK's package is not, so its MSAA is for every
target or none, from the start on (`KHR_VITA_MSAA=2|4`, measuring; figures in `vita.md`).

## 60 fps (`gfx/g3d_interp.c`, adapted from khdays-port)

The game sends a 3D list every other VBlank. With `KHR_INTERP` (on with a window and on the Vita; off
headless so dumps stay the game's), on the VBlank a new list arrives the picture halfway between it and the
one before is drawn (polygons matched by material key and order, vertices placed between in clip space,
texture coordinates the newer's, polygons that moved more than an eighth of the view drawn where the newer
list has them), and on the next VBlank the new list itself: the 3D moves every VBlank, half a game frame
(17 ms) late. Lists that come every VBlank, or further apart, are drawn as they are. The 2D is composed
every displayed frame from the game's state (it changes at the game's rate).

With a render thread (the Vita, `render/khr_display.c`: docs/port/vita.md "Render thread") the frame is drawn
from copies taken at the VBlank: the registers, palettes and OAM, the VRAM page table, and the 3D list handed over
(`khr_g3d_take_shown`); a helper thread makes the in-between picture and both pictures' vertices as soon as the game closes a
list (`Ahead` in `khr_display.c`; the render thread keeps the last two lists and makes what the helper was not asked for). What reads
the game's memory (the 2D sync, the 3D textures: `khr_gl3d_prepare`) runs while the game waits. Headless runs and
dumps draw on the game's thread, so their frames do not change.

## Next

- Faster on the Vita (`docs/port/vita.md`, Measurements): the GPU time of the composition and layer
  passes, the per-frame page comparison (dirty tracking from the VRAM write paths instead), the
  interpolation's CPU cost (finishing a whole list again).
- Edge marking (a polygon-ID target), the rear-plane bitmap, lines and dots, W-buffer depth per
  pixel (`GL_EXT_frag_depth` where present).

## The picture between two lists: the camera's way (2026-12-23, `gfx/g3d_interp.c`)

A polygon used to be drawn halfway between its place and that of its partner, the polygon with the same place among its material's in the list before, and
as it is where the two lay more than an eighth of the view apart. The owner saw what that does: black cracks in the stained-glass platform, boxes on
Destiny Islands that tore and flickered, holes in the land as the camera turned. Three causes: corners beside the view run many views' widths in a step
(the floor under the camera); a box that leaves the view shifts all like it by one, so each was drawn between itself and its neighbour; and a polygon
drawn as it is lies beside one drawn halfway.

Now the camera's way is worked out first: for what stands still, one list's clip space is a linear map of the other's, found from four pairs of corners
that most others agree with (weighted by distance: Sora has more polygons than the room, and the camera goes with him). What stood still is known by there
having been such a polygon where the map takes it back to, whichever its place in the list; without a partner it is placed by the map. The rest moves with its
partner, a run of one material as a whole; polygons without a partner that touch a moving thing go with it. At a cut the newer list is drawn as it is. Where the map
cannot be found (flat scenes) the old way stays.

`KHR_TRACE_BETWEEN=1` counts, for each picture between, corners that meet in the newer list and lie more than a pixel (of 960) apart in it, "wide" more than five.
`KHR_CHECK_PERIOD=1 KHR_INTERP=1 KHR_WIDE=2 KHR_RENDER2D=gpu` makes them for every frame of a script. Pictures with wide ones, before and after: Destiny Islands
by the boxes, turning the camera 134 and 10 of 3,624; the backdoor's sector 359 and 20 of 3,719; the First District 27 and 0 of 1,325; the Lotus Forest 68 and 34 of 2,023 (a
flat mark on the screen); the stained-glass platform 9 and 0 of 1,564. What is left: a few very fast body parts, water.

Lists that come late (`khr_display.c`, `in_step`): on the console one in some thirty comes a VBlank late as the owner plays and the next at once (a sound read from the card).
Such a list used to be shown as it is, so that the whole view went a full step and stood: seen as a flicker of the screen in jumps. It gets its picture between now too.

## The picture between two lists: the game's own cameras (2026-12-24, `gfx/g3d_interp.c`, `know_cameras`)

The camera's way was still a guess, and it failed where it is seen most: the R button brings the camera behind Sora at up to 53 degrees a list (30 a second). That was taken
for a cut or not found at all, and each picture between then tore blox, floors and walls. Now it is known.

**Where from.** The game loads its camera again before each model it draws, as geometry commands: the projection (MTX_LOAD_4x4), then the view, as the position matrix
(MTX_LOAD_4x3) or multiplied into the projection. The geometry engine keeps it (`camera_command` in `gfx/g3d_geometry.c`), so nothing in the game is patched, it is right whichever
thread runs the engine, and recordings have it. A list holds its cameras (`cameras`, eight at most; a list may have two that differ by a step, as what is drawn before the game moves its
camera has that of the frame before), and each polygon before clipping which one it was drawn with and which model it is part of (`KHR_G3D_CAMERA_OF`, `KHR_G3D_MODEL_OF`).

**What it is used for.** (1) What stood still is placed exactly, and tells a right partner from a neighbour that looks the same. (2) From two degrees a list on, halfway is what a camera
sees that made half the motion, about the same axis in space: the mean of two places on the screen cuts the corner (at 53 degrees everything came a tenth nearer). (3) A cut is told by the
cameras: what is seen went far, and the camera neither swung round something nor was shoved less than three units. (4) Sparks and prizes, which face the camera, go on in the world. Lists without
a camera, and `KHR_INTERP_CAMERA=0`, take the old way.

**Measured** with `build/linux/interp_error [--list] [--moves] <recording>...` (`port/tests/interp_error.c` says how) on recorded play. What stands, against its place exactly halfway, as the
game is played (pictures 544 high):

| Recordings | polygons | mean error, before > after | 99 % within | off by more than 2 pixels |
|---|---|---|---|---|
| walking about with R pressed every 46 frames: three system sectors, Wonderland's Sector A, the Second District, Destiny Islands (where the camera turns) | 488,004 | 13.46 > 0.26 | 220 > 0.8 | 56,817 (11.6 %) > 1,314 (0.27 %) |
| 16 passages of the scripts, no R (where the camera moves at all) | 1,966,281 | 0.22 > 0.17 | 1.0 > 0.95 | 7,695 (0.39 %) > 5,193 (0.26 %) |

What is left is mostly real cuts, drawn as they are, and parts of Sora that lie by chance where his other side was. Against the game's own list, with that one left out and the picture made from its two neighbours,
the first row's error is 25.7 > 10.3 for what stands and 8.5 > 6.7 for what moves; the camera speeds up and slows down as it swings, so exactly halfway is itself 9.8 off there.
Corners torn more than 5 pixels apart (`KHR_TRACE_BETWEEN`) in whole runs of three of these: 1,780 > 537.

Instructions a picture, planned, placed and finished (armhf under qemu, 8 pictures each): the Core Blox sector 713,000 > 535,000, with the camera swinging 629,000 > 642,000; Destiny Islands 986,000 > 947,000.
