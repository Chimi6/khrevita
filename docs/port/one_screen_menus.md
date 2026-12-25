# Menus as one screen

The DS's menus are made for two screens: the list on one, the status on the other. The one-screen view shows one large and the other
small beside it (`menubig.txt`). The goal here: every menu looks like one 960x544 screen, made of the game's own art at the DS's dots
scaled up. This document says what each menu is made of, how a layout takes it apart, what was proposed and what is built.

Built so far, behind the setting `one_menus=1` (default 0): the save and load screens. The rest are mockups.

## Tools

| Tool | What it does |
|---|---|
| `python3 tools/layers.py <script> <frame>[,...]` | plays a script to those frames and writes every layer of both engines as a picture (`build/layers/<script>_<frame>/`: a layer alone, the screen without it, the registers and sprites, `sheet.png` with all of it) |
| `python3 tools/mockup.py` | draws every `tools/mockups/*.txt` (layout files with a `#!` head) from those folders and writes `build/mockups/index.html`, today's picture beside each proposal |
| `KHR_TRACE_OVERLAYS=1 KHR_TRACE_LAYOUT=1` | which overlays a menu loads, which layout is chosen |

All pictures are the game's: they stay under `build/`. The frames the mockups use are named in their `#! from` lines; they need the
layer folders of those frames first.

## What the menus are made of

**In nearly every menu BG3 is only the ground and its glowing frame, opaque, and all else lies on see-through layers over it.** So a menu
taken apart is two pictures: BG3 alone, which can be cut in nine and drawn out to any size, and the screen without BG3, whose parts can
be placed anywhere over it. No menu looked at uses windows. The cursor is always a sprite beside its row, and moves inside the list's
rectangle, so nothing has to follow it.

Dots below are x, y on the DS screen named. "Status page" is the page most menus have on the other screen (below).

| Screen | Overlay | Upper screen | Lower screen | Exceptions |
|---|---|---|---|---|
| Main menu | 74 | engine A: header (0-20: name at the left, place at the right), list at the left, Sora in 3D on BG0, help line 164-192 | status page | |
| Save, load | 80 | engine A: header, "Save" or "Load" (2-112, 22-42), slots with cursor and questions (20-244, 42-160), help line 164-192 | status page; in CONTINUE always Stats, with "Delete data in this slot" as its hint | the slots fade by BG1 blended over BG2, so both must be in one part |
| Stat, Command and Gear Matrix | 75 | engine B: status page; its bar (from 146) is the chosen chip's text | engine A: the board, chips in 3D on BG0, header, the category tabs (174-256, 0-16), hints or the memory gauge (176-192) | the Gear Matrix's hints are drawn in the lower BG3; the page's text starts at 164 on Overclocks, at 149 elsewhere |
| Shop | 83, 85 (84 before the list) | the goods, header, help line | what the chosen one changes, or the status | |
| Config, tutorials | 81, 82 | list, header | the status, or the tutorial's text with "Page 1/1" (172-246, 2-20) | the tutorials' list goes down to 184, over where the help line is elsewhere |
| Quest list | not looked up | the quests, the worlds along the bottom | status page | the world's banner and the box of character and reward are in BG3 |
| Select a World | 86, 87 | BG0 is opaque scenery | the records of the chosen world | no ground of its own on the upper screen |
| Rewards | not looked up | the rewards, their panel in BG3 (in the Redeem question in BG1) | floor, enemies, map, information | |
| Layer Review | not looked up | text on black | black | one screen already |
| Title | 0 | the logo on BG1, "Re:coded" in 3D on BG0 | the people on BG1, the menu's bars as sprites with the picture already blended in | bars and picture cannot be parted: they move together |
| Theater | not looked up | ground on BG2, list on BG0 | | another set of layers than the rest |

**The status page** (overlay 73) is one of five, turned with L and R or a touch: 0 Stats, 1 Command Deck, 2 Abilities, 3 Cheats, 4 Overclocks. The title pill
is at 3-106, 3-19; the tabs at 154-243, with a red L and R beside them (to 254) while it has the buttons; Stats at 19-239, 24-138; the lists at 48-235 with a scroll
bar to 247. X ("Toggle screens") gives it the buttons and darkens the other screen by half. What moves then:

- Stats, or any page without the buttons: munny and time at 8-72, 152-185, the hints from 92, 156.
- A list with the buttons: the whole bar, 0-256 from 150, is the description of the chosen row.
- Overclocks: BG3 is a blue pattern without a frame (it comes again every 24 dots down), the list takes the whole width, there is no munny; its
  hints start at the left edge.

The game's own state says which: the menus' state (`data_ov039_020bea00` + 0xc99c) points to the page's, with the page's number at 0 and
"its list has the buttons" at 0x14 (`InitStatusMenu`, `AddStatusMenuFlags` in the decomp).

**Touch.** The lower screen takes it, as on the DS. On the status page any touch gives it the buttons; then the tabs (160-240, 4-20) and
the rows answer. The save slots, being on the upper screen, never answer. In the matrices the board is the lower screen.

## How a layout takes a screen apart

Three options of a `shape` line (`docs/port/layouts.md` has the syntax):

- `only bg3`: that layer alone, the ground. It takes no touch.
- `without bg3`: everything else, see-through where the ground was.
- `slice <l> <t> <r> <b> <n>`: the source's edges stay `n` times their size, only the middle is drawn out.

A layout with any of them is "designed": the setting for swapped screens does not apply to it, Full screen still shows one screen alone.
The conditions `one-menus`, `overlay:<n>`, `status:<n>` and `status-focus` choose it. Between two designed layouts the change is
taken after 2 frames instead of 8, which is when the game's new page is on the screen.

On the GPU (`khr_gl2d_set_parts`, `khr_gl2d_part`) each part is one more run of the 2D composition over the layers' textures that are there
already, with the layers left out empty and the see-through dots as alpha: windows, blending and fades as in the whole. The save screen needs two parts a screen, so four
256x192 passes, made only when a layer or a register changed. The program for it is made when a layout first asks; nothing of it exists with
`one_menus=0`. In software (`khr_gpu2d_part` in `port/gpu/parts.c`) the engine draws a part over a white and over a black backdrop, and
a dot that differs is see-through.

## The save and load screens

`layouts/onesave.txt` and three more for the states above:

| Layout | When |
|---|---|
| `onesave.txt` | the slots or the Stats page have the buttons |
| `onesave_focus.txt` | a list of the status page has them: the bar at the bottom is its description |
| `onesave_clocks.txt` | the Overclocks page, on its blue ground |
| `onesave_clocks_focus.txt` | the same with the buttons |

The slots stand at the left and the status page at the right at twice the DS's size (the status was 0.9x), the help line at three times.

Checked: `port/tests/layout_test.c` (rules, parts, touches, software drawing); 24 frames of the save screen through all five pages
drawn on the GPU and in software, 0 pixels different; pictures of loading, an empty slot, deleting (No, Yes, under way, done), saving,
overwriting, and every page with and without the buttons.

Known: on the first frame of a turned page the DS itself shows half of the old page; that frame looks so here too.

## The mockups

`tools/mockups/` holds one or two for each screen; the owner chooses. Where there are two: main menu A (the list large) or B (Sora large), shop
A (both at 2x) or B (the goods at 3x), title A (side by side) or B (the people large). What building each takes beyond the layout file:

| Screen | Beyond layout files |
|---|---|
| Main menu | nothing new; the 3D of Sora is drawn at the DS's dots in a part (sharp 3D would need the 3D laid in by itself) |
| Matrices | one layout for each kind of status page; the hints of the Gear Matrix are cut out of the ground as a rectangle |
| Shop, config, tutorials | their states have to be walked through as the save screen's were |
| Quest list | the banner and the box are cut out of the ground |
| Rewards | a condition for its overlay, and for the Redeem question |
| Title | nothing new; a seam of the gold pattern shows faintly where the halves meet |

## To measure on the Vita

- The save screen with `one_menus=1` against 0: milliseconds of the render thread and the GPU, most of all while the chosen slot
  pulses (a register changes nearly every frame, so all parts of that screen are drawn again).
- The first time it opens: the new program is compiled then (it is not among the compiled shaders a package can bring along).
- Touch on the status tabs and rows.
