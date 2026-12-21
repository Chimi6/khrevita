# One-screen layouts

The Vita has one 960x544 screen; the DS has two of 256x192. The host presents both DS screens through a
layout: rectangles cut from either screen and placed in a 960x544 picture, chosen per scene by rules.
Code: `port/render/khr_layout.c` (parser, scene rules, GL ES 2 presenter, software renderer for dumps,
touch mapping). Files: `layouts/` (the Vita's package has them as `app0:layouts`; a mod can put its own in
`ux0:data/khrevita/layouts`, which is read first; on Linux `./layouts` or `$KHR_LAYOUTS`).

## Files

`layouts/<name>.txt`, one layout:

| Line | Meaning |
|---|---|
| `fill <rrggbb>` | the picture's ground (default black) |
| `shape <upper\|lower> [<sx> <sy> <sw> <sh>] to <dx> <dy> <dw> <dh> [options]` | a rectangle of a DS screen (DS dots; the whole screen when left out) into a rectangle of the 960x544 picture; later shapes are drawn over earlier ones |

Options: `fit` (the source's aspect kept, centred in the rectangle), `smooth` (linear filtering, else
nearest), `opacity <0-1>`, `key <rrggbb>` (up to 4: texels of that colour, compared in the DS's 5 bits a
channel, are left out), `wide` (upper screen only: the 3D is drawn wider than the DS's to fill the
rectangle's aspect, the 2D stays at its DS place in the middle; below).

`layouts/rules.txt`: `rule <layout> [if <condition> ...]` lines; the first whose conditions all hold picks
the layout. A new choice is taken once it has held 8 frames. Conditions (`!` negates):

| Condition | Holds when |
|---|---|
| `3d-upper`, `3d-lower` | engine A shows the 3D on BG0 and is on that screen (POWCNT1 bit 15) |
| `playable` | the game's area state byte (0x0205a8c0 on the DS, KH Melon Mix's "is playable area") is 4: field and battles |
| `menu` | that byte is 1 or 2 (menus, the title, movies) |
| `world-select` | that byte is 3 |
| `cutscene` | 0x02056e90 is 3 |
| `pause` | 0x020569d0 is 1 |
| `always`, `never` | a rule with `never` only loads a layout for choosing by hand |

The bytes are read from the game's data image (`data_0205a8c0` etc.); `KHR_TRACE_LAYOUT=1` logs each scene
change and layout switch. Checked with `islands.txt`: the area byte is 4 in the fields and battles of
Destiny Islands and the System Sector and 2 in the main menu and Stat Matrix.

## The layouts shipped

- `field` (rule: `3d-upper playable !pause`): the upper screen over the whole picture, `wide`; the lower
  screen's map (8,24 240x128) at the top right (752,108 200x107), 85 % opaque, smoothed. The lower
  screen's information box (tutorials during battles) is not shown in this layout: switch by hand.
- `menu` (everything else): both screens side by side at 2.5x (480x360 each), the upper on the left.
- `stacked` (by hand): both screens stacked, as large as fits (362x272 each).
- Built in (no files found): stacked.

By hand: F1 on Linux, a tap on the Vita's rear touch pad, or `KHR_LAYOUT=<name>` (env.txt on the Vita)
cycles field, menu, stacked, then back to the rules.

## Widescreen

The game's cameras take their aspect ratio (fx32 4:3, 0x1555) from `LoadDefaultProjectionValues_0202a7b4`;
a port patch (`port/patches/arm9/LoadDefaultProjectionValues_0202a7b4.patch`) reads it from
`khr_projection_aspect`. While the active layout has a `wide` upper shape the display (`render/khr_display.c`)
sets it to 0x1555 x (256 + 2c) / 256, c the extra DS columns each side the rectangle's aspect asks for (41
for 960x544), draws the 3D into a framebuffer that much wider (`khr_gl3d_set_columns`) and composes engine A
over (256 + 2c) columns with the 2D only in the middle 256 (`khr_gl2d_frame`'s `columns`). The aspect takes
effect at the next camera reset (a room or event change). Orthographic polygons (the same w, 1.0 or 1024.0,
at every vertex: the HUD's screen-space 3D such as the command deck's backings) are kept at their DS place.
Known: a perspective HUD effect at the command deck's left (a green swoosh) is stretched to the far left.

The game's view tests follow the projection (enemies are updated where they are in view), so widescreen
changes how the game runs: headless runs never widen (their frames stay the DS's and match the input
scripts); `KHR_WIDE=0` turns it off with a window, `KHR_WIDE=2` forces it headless (pictures only).

## Touch

A touch on the picture maps through the active layout's topmost `lower` shape to the DS's lower screen
(`khr_layout_touch`): the Vita's front touch pad and the mouse on Linux fill `khr_touch` (x, y, down). The
game does not get it yet: the ARM7's touch-panel auto sampling (`TP_RequestAutoSamplingStartAsync`, PXI tag
6) is not modelled (`runtime/khr_pxi.c` answers "not touched").

## Pictures

Each frame dump (`KHR_DUMP_FRAME`) also writes `frame_N_one.ppm`, the 960x544 view: read back from GL when
the frame was composed on the GPU (widescreen and filtering as shown), else drawn by the software renderer
from the DS screens. `tools/playtest.py` turns them into `_one.png` beside each shot (the gallery's `v` key
shows both, the DS screens or the one-screen view); `tools/vita_gallery.py` does the same for dumps fetched
from the Vita (`docs/port/vita.md`).
