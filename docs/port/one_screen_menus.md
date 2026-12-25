# Menus as one screen

The DS's menus are made for two screens: the list on one, the status on the other. The one-screen view shows one large and the other
small beside it (`menubig.txt`). The goal here: every menu looks like one 960x544 screen, made of the game's own art at the DS's dots
scaled up. This document says what each menu is made of, how a layout takes it apart, what was proposed and what is built.

Built so far: the main menu, the save point's menu, the save and load screens and the three matrices. They are the default
(`menus=one`, Display > Game menus: One screen); a menu without one is shown side by side. The other two choices never use them. The rest are mockups.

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
| The save point's menu | 74, `menus:1` | engine A: header, list over a picture on BG3 (the console on green), help line | status page | BG3 is no ground here but the picture |
| Save, load | 80 | engine A: header, "Save" or "Load" (2-112, 22-42), slots with cursor and questions (20-244, 42-160), help line 164-192 | status page; in CONTINUE always Stats, with "Delete data in this slot" as its hint | the slots fade by BG1 blended over BG2, so both must be in one part |
| Stat, Command and Gear Matrix | 75, 76, 77 | engine B: status page; its bar (from 146) is the chosen chip's text | engine A: the board, chips in 3D on BG0, header, the category tabs (174-256, 0-16), hints or the memory gauge (176-192) | the Gear Matrix's hints are drawn in the lower BG3; the page's text starts at 164 on Overclocks, at 149 elsewhere |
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

A layout with any of them is "designed". Swap screens exchanges its two columns (`columns`), Full screen shows one screen alone. A rule picks it by
the overlay (`overlay:<n>`, `menus:<n>`), and inside it `if` lines pick the shapes for the status page's state (`status:<n>`, `status-focus`).

**No flashes.** Going from one menu to another passes through black, where a new layout is taken after 1 frame (2 between designed ones), so
the first lit frame has it. As a page turns, the DS shows half of the old page for a frame; when a shape group or the page changes, the
picture before stays for 3 VBlanks (`khr_layout_frozen`), so that frame is never seen. The layout belongs to the frame drawn, not to the
moment it is shown (`khr_layout_latch`).

On the GPU (`khr_gl2d_set_parts`, `khr_gl2d_part`) each part is one more run of the 2D composition over the layers' textures that are there
already, with the layers left out empty and the see-through dots as alpha: windows, blending and fades as in the whole. It is made only when a layer or a register changed. The program for it is made when a layout first asks; nothing of it exists with
`menus=side` or `big`. In software (`khr_gpu2d_part` in `port/gpu/parts.c`) the engine draws a part over a white and over a black backdrop, and
a dot that differs is see-through.

## The screens built

| Layout | What it shows |
|---|---|
| `onestatus.txt` | included by the next three: ground, header, bar, and the status page at the right at 2x (it was 0.9x) with munny, time and hints; the Overclocks on their blue ground; the chosen row's description in the bar while a list has the buttons |
| `onemain.txt` | the list at 3x, Sora beside it, the help line at 3x |
| `onesavemenu.txt` | the console's picture as a panel, the list over it |
| `onesave.txt` | the slots at 2x, with their questions |
| `onematrix.txt` | the board's whole screen at 2x at the left, the status page at the right, the chosen chip's text at 3x along the bottom |

**What they cost.** A picture is drawn again only when a layer or a register changed, each pass 256x192:

| Layout | 2D passes when everything changed (upper + lower) | Drawn to the 960x544 screen, in screens |
|---|---|---|
| Big and small | 1 + 1 | 1.0 |
| `onemain.txt`, `onesavemenu.txt` | 2 + 2 | 1.7-1.8 |
| `onesave.txt` | 2 + 2 | 1.6-1.7 |
| `onematrix.txt` | 2 + 1 (the board, which moves, is not taken apart) | 1.2-1.35 |

The whole screen, which such a layout does not show, is not put together (`khr_gl2d_parts_alone`; it still is where the DS's pictures are written: headless
dumps, `KHR_RENDER2D=check`; `KHR_2D_WHOLE=0|1` sets it). 24 pictures with and without it: 0 pixels differ.

Checked: `port/tests/layout_test.c` (the three kinds of menus, rules, parts, touches on every screen, slides, swapped columns, software drawing);
`awakening.txt` and `matrix1.txt` looked through at every press (tutorial balloons, chip lists, questions, dials, full map, every status page with and without the
buttons, entering and leaving frame by frame); fingers on the 960x544 picture (`TOUCH` in `KHR_HOST_INPUT`): tabs and rows of the status page, chips,
categories, a scroll bar, the difficulty dial; hot keys (Next view, Full screen, Swap) and the settings menu over them; GPU and software alike, 0 pixels.

Two things to mind in a layout: a part of a screen faded to black altogether is empty, not black (`khr_part_dark`: the text of the menu before
stood as black dots on the other screen's ground); and a source of 256 dots over 448 pixels has pixels exactly between two dots, which GPUs round either way: 255 has none.

**Dragging the Stat Matrix's board** works as on the DS, which starts it only once the finger has moved 4 dots both across and down
(`UpdateMatrixMenu`: `distX >= 4 && distY >= 4`): a drag dead level or upright does nothing there either. After that it follows in any direction.

## The mockups

`tools/mockups/` holds one or two for each screen; the owner chose main menu A (the list large), shop B (the goods
at 3x) and title B (the people large). What building each takes beyond the layout file:

| Screen | Beyond layout files |
|---|---|
| Shop, config, tutorials | their states have to be walked through as the save screen's were |
| Quest list | the banner and the box are cut out of the ground |
| Rewards | a condition for its overlay, and for the Redeem question |
| Tag Mode, the Avatar Menu | not looked up or drawn yet; asked for by the owner |
| Title | nothing new; a seam of the gold pattern shows faintly where the halves meet |

## To measure on the Vita

- Each built screen with `menus=one` against `big`: milliseconds of the render thread and the GPU, most of all the main menu (Sora's 3D and four
  parts every frame), the save screen while the chosen slot pulses, and the Stat Matrix scrolling.
- The first time it opens: the new program is compiled then (it is not among the compiled shaders a package can bring along).
- Touch: the status page's tabs and rows, chips, the board dragged, dials, scroll bars, a drag past the board's edge.
