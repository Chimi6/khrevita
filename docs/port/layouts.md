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
rectangle's aspect, the 2D stays at its DS place in the middle; below), `overlay` (the bottom screen's box over
the picture: shown or hidden and placed by the settings, faded out with the lower screen; below).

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

- `field` (rule: `3d-upper playable !pause`), drawn in the display mode's variant (the `display` setting):
  - Widescreen (`field.txt`, the default): the upper screen over the whole picture, `wide`; the lower screen's
    map (8,24 240x128) at the top right (752,108 200x107), 85 % opaque, smoothed, `overlay`.
  - Original 4:3 (`field43.txt`): the upper screen at the DS's aspect, 725x544 at the left; the whole lower
    screen in the bar at the right (232 wide, `fit`, `overlay`), where it can be touched.
  - Stretch (`fieldstretch.txt`): the 4:3 upper screen stretched over the whole picture (no widened camera),
    the map box as in Widescreen.
  Where the 3D cannot be widened (headless runs, `KHR_WIDE=0`) Widescreen shows as Original 4:3, so no picture
  (the play tests' one-screen views among them) is ever stretched by accident. The lower screen's information
  box (tutorials during battles) is shown only in 4:3 and in the side-by-side layout.
- `menu` (everything else): both screens side by side at 2.5x (480x360 each), the upper on the left.
- `stacked` (by hand): both screens stacked, as large as fits (362x272 each).
- Built in (no files found): stacked.

By hand: the settings menu's Layout item (Auto: the rules; or one locked, kept as `layout=`), F1 on Linux, or
`KHR_LAYOUT=<name>` (env.txt on the Vita).

## Display modes and the bottom screen box

Measured in the First District (real clock, 444 MHz, render thread): Widescreen 36.7 drawn fps, Original 4:3
39.3 (the widened 3D target and composition are 338 columns instead of 256). The 4:3 bar shows the whole lower
screen, so its 2D is drawn whole; Widescreen and Stretch show only the map box, and only that part of the lower
screen is drawn (scissored); with the box off the lower screen is not drawn at all.

Overlays (`overlay` shapes) fade out with the lower screen: when its engine shows nothing (display off, forced
blank) or the game darkens it to black (master brightness, or a darkening of every layer by BLDY), so an event that
blanks the bottom screen no longer leaves a black box over the picture.

## Settings

`ux0:data/khrevita/settings.txt` on the Vita (Linux: `$KHR_SETTINGS`, else none): `KEY=VALUE` lines, written whole
by the app when a setting changes; unknown keys are kept, so the format grows without breaking older files
(`runtime/khr_settings.c`). Keys now:

| Key | Values |
|---|---|
| `display` | `wide` (default), `43`, `stretch` |
| `overlay` | 1 (default) or 0: the bottom screen box |
| `overlay_pos_<layout>` | `x,y`: the box's place in that layout's picture (default: the file's, top right) |
| `layout` | `auto` (default: by the rules) or a layout's name, locked |

The settings menu (`render/khr_menu.c`): Start and Select pressed together on the Vita (the game uses each alone,
never both: they reach the game 50 ms late so the chord can be told apart), F2 on Linux. The game waits while it
is open (its clock held). A placeholder: Resume, Display, Bottom screen box, Layout, Quit game (asked again). A tap
in the rear touch pad's top right corner toggles the box too. The designed menu comes separately.

Planned (the owner's set, 2026-12-21), for the designed menu: layouts Side by side, Original 4:3, Widescreen and
Stretch, each of the last three with the bottom screen as an overlay or hidden ("full screen"); a Swap screens
binding; auto-per-scene vs locked layout; the box's position chosen with the D-pad; a Sharp/Smooth filter; the 60
fps interpolation on/off and an fps counter. Keys for them go into the same file (`swap`, `filter`, `interp`,
`fps`, `overlay_<layout>`).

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

A touch on the picture maps through the active layout's topmost `lower` shape (a hidden box takes none) to the
DS's lower screen (`khr_layout_touch`): the Vita's front touch pad and the mouse on Linux fill `khr_touch` (x, y,
down). The game gets it as the ARM7 gives it: while the game runs the touch panel's auto sampling
(`TP_RequestAutoSamplingStartAsync`, PXI tag 6: command 1 on, 2 off; the game asks for 4 samples a frame into a
ring of 5), each VBlank writes the reading to the shared area (`HW_TOUCHPANEL_BUF`, 0x027fffaa) and sends that many
"sampled" messages (command 0x10), which `TPi_TpCallback` copies into the ring (`runtime/khr_pxi.c`). The raw
reading is the one the game's own calibration (the user settings' two points, `TP_CalcCalibrateParam`) turns back
into the touched dot. Headless runs send none (their frames stay the same).

## Pictures

Each frame dump (`KHR_DUMP_FRAME`) also writes `frame_N_one.ppm`, the 960x544 view: read back from GL when
the frame was composed on the GPU (widescreen and filtering as shown), else drawn by the software renderer
from the DS screens. Headless runs never widen, so their field views are Original 4:3 (never stretched);
`tools/playtest.py --wide` adds widescreen views from runs of their own (`_wide.png`, docs/port/playtest.md).
`KHR_MENU_TEST=N` shows the settings menu over frame N (to check its picture). `tools/playtest.py` turns them into `_one.png` beside each shot (the gallery's `v` key
shows both, the DS screens or the one-screen view); `tools/vita_gallery.py` does the same for dumps fetched
from the Vita (`docs/port/vita.md`).
