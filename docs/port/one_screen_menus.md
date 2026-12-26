# Menus as one screen

The DS's menus are made for two screens: the list on one, the status on the other. The one-screen view shows one large and the other
small beside it (`menubig.txt`). The goal here: every menu looks like one 960x544 screen, made of the game's own art at the DS's dots
scaled up. This document says what each menu is made of, how a layout takes it apart, what was proposed and what is built.

Built so far: the main menu, the save point's menu, save and load, the three matrices, the shop, config, the tutorials, the quest list, Select a World, the rewards and system
sector questions, the title, the Avatar Menu with Customize Avatar, Tag Mode and the Avatar Sector's floors. They are the default
(`menus=one`, Display > Game menus: One screen); a menu without one is shown side by side. The other two choices never use them. Not built: the Debug Reports, the Theater, a battle's report.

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
| Config, tutorials | 79, 81 | list, header | the status, or the tutorial's text with "Page 1/1" (172-246, 2-20) | the tutorials' list goes down to 184, over where the help line is elsewhere |
| Quest list | 78 | the quests, the worlds along the bottom | status page | the world's banner and the box of character and reward are in BG3 |
| Select a World | 86, 87 | BG0 is opaque scenery | the records of the chosen world | no ground of its own on the upper screen |
| Rewards | 34 | the rewards, their panel in BG3 (in the Redeem question in BG1) | floor, enemies, map, information; black after a floor of the Avatar Sector | |
| Layer Review | not looked up | text on black | black | one screen already |
| Title | 0 | the logo on BG1, "Re:coded" in 3D on BG0 | the people on BG1, the menu's bars as sprites with the picture already blended in | bars and picture cannot be parted: they move together |
| Avatar Menu | 2 (with 27, 73) | the logo, a sky on BG1 | the menu, the avatar, the help line (from 160) | upside down against the other menus: the menu is below |
| Customize Avatar | 14 | the categories, their ground on BG1 | the parts and the avatar, ground on BG1 | |
| Tag Mode | 15 | the player's card (settings: a sky with a box of words; letter: the other's card, gifts, a message) | settings, the sky, the scratch card | one overlay, three pages: `tag:<n>` |
| Avatar Sector | 13 | the card of the chosen floor's avatar, a tenth floor's words; a floor's challenge | the floors | `sector:<n>` |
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

**No flashes.** Going from one menu to another passes through black, where a new layout is taken at once, also in the first lit frame after it
(2 frames between designed ones that are lit), so the first lit frame has it. As a page turns, the DS shows half of the old page for a frame; when a shape group or the page changes, the
picture before stays for 3 VBlanks (`khr_layout_frozen`), so that frame is never seen. The layout belongs to the frame drawn, not to the
moment it is shown (`khr_layout_latch`). With the render thread the pictures behind a held one are drawn all the same, so what changed is not all left to the first one shown.

On the GPU (`khr_gl2d_set_parts`, `khr_gl2d_part`) each part is one more run of the 2D composition over the layers' textures that are there
already, with the layers left out empty and the see-through dots as alpha: windows, blending and fades as in the whole. It is made only when a layer or a register changed. The programs are made at the first start with all the others and kept on the card (they were made as the first
menu opened, which stopped the game for 12 seconds); the textures when a layout first asks. In software (`khr_gpu2d_part` in `port/gpu/parts.c`) the engine draws a part over a white and over a black backdrop, and
a dot that differs is see-through.

## The screens built

| Layout | What it shows |
|---|---|
| `onestatus.txt` | included by the next three: ground, header, bar, and the status page at the right at 2x (it was 0.9x) with munny, time and hints; the Overclocks on their blue ground; the chosen row's description in the bar while a list has the buttons |
| `onemain.txt` | the list at 3x, Sora beside it, the help line at 3x |
| `onesavemenu.txt` | the console's picture as a panel, the list over it |
| `onesave.txt` | the slots at 2x, with their questions |
| `oneshopfront.txt`, `oneshop.txt` | the shop's front and its goods (both on `oneshopframe.txt`) |
| `oneconfig.txt`, `onequests.txt` | config and the quest list, on `onestatus.txt` |
| `onetutorials.txt`, `oneworlds.txt`, `onerewards.txt` | the tutorials; Select a World; the screens after a system sector's floor |
| `oneavatar.txt`, `onecustomize.txt` | the Avatar Menu (the menu at 2.5x, the logo beside it, the help along the bottom); Customize Avatar at 2.5x with the categories beside it |
| `onetag.txt` | the settings at 2.5x with their words at the left; the sky at the picture's full height (2.83x) beside the player's card (`onecard.txt`); the letter beside its scratch card at 2.25x, the message along the bottom; a letter with a friend's new note at 2.5x, the other screen small beside it |
| `onefloors.txt` | the floors at full height beside the card of the chosen one's avatar; a floor's challenge or what it brought at full height, the list's rows beside it |
| `onelogos.txt`, `onetitle.txt` | the logos and the title |
| `onematrix.txt` | the board's whole screen at 2x at the left, the status page at the right, the chosen chip's text at 3x along the bottom |

**What they cost.** On the console the first build drew every piece anew for every picture: 43 to 44 pictures a second in the main menu, `present` 16 to 20 ms
(Big and small: 59.8, under 1 ms). Now there are two things kept:

- *The grounds* (`only bg<n>`: frames, patterns, empty boxes). Twelve textures of 256x192 hold them from one opening to the next, each known by a hash of all it shows (map, tiles,
  palettes, scrolling). A mod, another language or another version shows something else, so it is another ground and is made anew; nothing has to be dropped by hand. They are in memory
  and not in a file: making one costs one layer pass, less than reading it from the card would, and a file could be stale or broken.
- *The finished picture*, 960x544. Only the rectangles whose dots changed are put together again (`khr_gl2d_take_changed`: text cell by cell, sprites by their
  boxes, the 3D by its polygons' box), opaque pieces without blending. A picture shown is one opaque copy of it. A fade between menus is put on in that copy, so a fading
  menu is not drawn again (the title's excepted: its logo is multiplied onto the picture, and two pictures fading to white are not their product fading). The settings that change the layout (Swap, Full screen, filter, view) make all of it anew.

Thousands of pixels a frame, the average over `matrix1.txt`, `shop1.txt` and `quest1.txt` (`KHR_TRACE_FILL=1`). "Before" is the same build with `KHR_LAYOUT_KEEP=0`; what it laid on
the screen is not counted there (about 520 opaque and 420 blended in the main menu):

| Layout | BG layers | Whole composition | Cheap composition | Laid, opaque | Laid, blended | Before: BG layers, whole, cheap |
|---|---|---|---|---|---|---|
| `onemain` | 3.1 | 0.0 | 4.9 | 532 | 23 | 3.7, 4.7, 55.7 |
| `onematrix` | 4.0 | 4.8 | 0.2 | 542 | 1.3 | 4.0, 31.3, 7.8 |
| `onesave` | 1.2 | 3.3 | 0.3 | 485 | 14 | 1.2, 59.3, 0.2 |
| `onesavemenu` | 4.7 | 0.2 | 2.0 | 524 | 5.2 | 5.6, 6.7, 54.8 |
| `oneshop` | 3.1 | 0.0 | 2.6 | 534 | 17 | 3.3, 2.2, 52.3 |
| `oneshopfront` | 6.0 | 0.0 | 7.4 | 510 | 22 | 7.8, 14.3, 47.7 |
| `onequests` | 5.2 | 3.0 | 0.2 | 549 | 15 | 5.2, 49.9, 8.1 |
| `oneworlds` | 1.3 | 24.9 | 0.2 | 692 | 5.1 | 1.3, 29.7, 48.7 |
| `onerewards` | 3.0 | 0.1 | 2.3 | 527 | 11 | 3.0, 5.8, 46.1 |
| `onetitle` | 0.9 | 6.3 | 0.0 | 564 | 10 | 0.1, 32.6, 0.0 |
| `oneavatar` | 35.1 | 16.9 | 34.8 | 676 | 52 | 35.1, 30.8, 88.9 |
| `onetag` | 80.4 | 58.8 | 6.0 | 844 | 7.4 | 80.4, 72.9, 7.0 |
| `onefloors` | 69.2 | 55.4 | 0.0 | 818 | 0.0 | 69.2, 73.5, 0.0 |

The last three are over `avatar1.txt`. Tag Mode and the Avatar Sector are the dearest: their skies and grounds move in every frame, so the large screen is composed whole each time, on the DS's
scale little more than one engine's picture (49 thousand dots). Then Select a World: one whole screen of it is composed every second frame.

Kept against drawn afresh, every frame of `matrix1.txt`, `shop1.txt`, `quest1.txt`, `sector1.txt`, `avatar1.txt` and `avatar2.txt`, and `matrix1.txt` again with Swap and Full screen pressed and with the example mods
switched at random; Swap also over the shop's and both Avatar scripts, mods over the shop and `avatar1.txt`: 0 pixels differ but in the save screen's frame 2182, where the game has all layers off within a white fade (kept: white, as in software; afresh: a black flash), and in twelve frames
of the quest list closing and three of the save point's menu closing with Swap (all of them held against software: the kept picture is the same as it). With the smooth filter the frames of a fade differ, since it filters before the fade instead of after.

On the console (build 3f74a21, Performance, the save of `traverse50.txt`):

| | `one` | `big` |
|---|---|---|
| Main menu and Stat Matrix, standing | 59.8 fps, `present` 0.5 ms (main menu 16 to 20, Stat Matrix 3 to 13 before), 14 ms idle a frame | 59.8 fps, `present` 0.3 to 0.7 ms |
| A cursor move, longest frame | 17 to 18 ms, no VBlank missed | |
| Main menu to matrix | 29 to 30 ms, none missed | 33 ms, one missed |
| Back to the main menu | 32 ms, none missed | |

No program was compiled in play. Not measured yet: the main menu's opening from a field, the save screens, Select a World, Auto's clocks.

Memory: the picture 2 MiB, the grounds 2.25 MiB, the parts up to 1.5 MiB, all on the GPU and made when a layout first asks. They are not given back in fields. With `menus=side` or `big` there is none of it.

Switches to compare with: `KHR_LAYOUT_KEEP=0` (everything anew, as before), `KHR_LAYOUT_GROUNDS=0` (no grounds kept). `KHR_PROF` adds the pixel counts to each report
and one line for every opening, page turn and cursor move, in all three kinds of menus: `khrevita: menu opened: N frames from F on, longest X ms, M VBlanks missed, H held`.
"Held" are VBlanks for which the layout lets the picture before stand on purpose; they are taken out of the longest frame.

Checked: `port/tests/layout_test.c` (the three kinds of menus, rules, parts, touches on every screen, slides, swapped columns, software drawing);
`awakening.txt` and `matrix1.txt` looked through at every press (tutorial balloons, chip lists, questions, dials, full map, every status page with and without the
buttons, entering and leaving frame by frame); fingers on the 960x544 picture (`TOUCH` in `KHR_HOST_INPUT`): tabs and rows of the status page, chips,
categories, a scroll bar, the difficulty dial; hot keys (Next view, Full screen, Swap) and the settings menu over them; GPU and software alike, 0 pixels.

Two things to mind in a layout: a part of a screen faded to black altogether is empty, not black (`khr_part_dark`: the text of the menu before
stood as black dots on the other screen's ground); and a source of 256 dots over 448 pixels has pixels exactly between two dots, which GPUs round either way: 255 has none. At 2.5x, 2.25x,
1.25x or 17/6x every few pixels are such ties unless the piece is moved by less than half a step (`0.2`, `0.12`, `0.1`, `0.08`): the picture kept and the one drawn afresh differed there.

Touch by finger against the DS's stylus: Tag Mode from its settings to "Exit Tag Mode?" and a whole scratch card, each finger put where a layout shows the dot
that a stylus step of a second run touches: the same DS pictures in every frame compared (12 and 4). The Avatar Menu's rows, Customize Avatar's arrows, R and the
way back, the floors' rows answer. The shop takes no touch on the DS: 143 taps over the whole lower screen at
its list, and 132 each at its front page, the quantity and "Complete this purchase?", change nothing.

After a floor of the Avatar Sector the game leaves the lower screen black; the rewards then stand in the middle (`lower-dark` in `onerewards.txt`).

**Dragging the Stat Matrix's board** works as on the DS, which starts it only once the finger has moved 4 dots both across and down
(`UpdateMatrixMenu`: `distX >= 4 && distY >= 4`): a drag dead level or upright does nothing there either. After that it follows in any direction.

## The mockups

`tools/mockups/` holds one or two for each screen; the owner chose main menu A (the list large), shop B (the goods
at 3x) and title B (the people large). Tag Mode and the Avatar Menu were built without a mockup.

## To measure on the Vita

- Each built screen with `menus=one` against `big`: milliseconds of the render thread and the GPU, most of all the main menu (Sora's 3D and four
  parts every frame), the save screen while the chosen slot pulses, and the Stat Matrix scrolling.
- The `khrevita: menu ...` lines with `one` and with `big`, the first opening after a start and later ones. The five new programs are compiled at the first start;
  `tools/vita_shaders.py make` puts them into a package's compiled shaders.
- Tag Mode's sky with balloons and the Avatar Sector's floors: they are composed in every frame, and nobody has seen them on the console yet.
- Touch: a balloon, a scratch card; the status page's tabs and rows, chips, the board dragged, dials, scroll bars, a drag past the board's edge.
