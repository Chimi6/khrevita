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
| `if [<condition> ...]` | the shapes from here to the next `if` are drawn only while the conditions (those of the rules, below) hold; `if` alone: always again. At most 15 with conditions |
| `include <layout>` | the lines of that file, here; after an `if` its shapes belong to that `if` |
| `designed` | Swap leaves this layout as it is, though it has no parts |
| `counter <right> <top>` | where the fps counter goes instead of a top corner, so that it covers no words |
| `columns <x> <y0> <y1>` | in the shapes after it, "Swap screens" exchanges what stands left and right of `x` between the heights `y0` and `y1`; another `columns` line holds from there on (a page of its own) |

Options: `fit` (the source's aspect kept, centred in the rectangle), `smooth` (linear filtering, else
nearest), `opacity <0-1>`, `key <rrggbb>` (up to 4: texels of that colour, compared in the DS's 5 bits a
channel, are left out), `wide` (upper screen only: the 3D is drawn wider than the DS's to fill the
rectangle's aspect, the 2D stays at its DS place in the middle; below), `overlay` (the bottom screen's box over
the picture: shown or hidden and placed by the settings, faded out with the lower screen; below), `only <layer>` and
`without <layer>` (`bg0` to `bg3` or `obj`: that layer of the screen by itself, or the screen without it, see-through where nothing of it shows; at most
4 different ones a screen), `slice <l> <t> <r> <b> <n>` (that many dots at the source's edges are drawn at `n` times their size and only what is
between them is stretched: a frame keeps its corners). `multiply` (its colours times what lies there, so white paper vanishes: the title's logo), `feather <dots>` (that many dots at its left edge
come in by steps). A layout file holds up to 96 shapes, a sliced one counting as nine. How the menus use them:
`docs/port/one_screen_menus.md`.

`layouts/rules.txt`: `rule <layout> [if <condition> ...] [hide-overlays]` lines; the first whose conditions all hold picks
the layout. A new choice is taken once it has held 8 frames (2 between layouts made of parts; 1 while both screens are dark, so a menu that fades in has its layout from its first lit frame). Conditions (`!` negates):

| Condition | Holds when |
|---|---|
| `movie` | a film plays (`khr_movie_shown`) |
| `title` | the title screen's overlay (0) is loaded |
| `3d-upper`, `3d-lower` | engine A shows the 3D on BG0 and is on that screen (POWCNT1 bit 15) |
| `playable` | the game's area state byte (0x0205a8c0 on the DS, KH Melon Mix's "is playable area") is 4: field and battles |
| `menu` | that byte is 1 or 2 (menus, the title, movies) |
| `world-select` | that byte is 3 |
| `cutscene` | 0x02056e90 is 3 |
| `pause` | 0x020569d0 is 1 |
| `one-menus` | the setting `menus` is `one` |
| `overlay:<n>` | that overlay of the game is loaded (80: the save and load screens, 74: the main menu, 73: the status page) |
| `menus:<n>` | the menus' state says which was opened: 0 the main menu, 1 the save point's (both are overlay 74) |
| `status:<n>` | the menus' status page shows page n: 0 Stats, 1 Command Deck, 2 Abilities, 3 Cheats, 4 Overclocks |
| `title-menu` | the title's menu shows (`khr_layout.c`) |
| `results:<n>` | the screens after a system sector's floor are at state n (3: the rewards; others: wager, outcome, questions) |
| `status-focus` | a list on that page has the buttons ("Toggle screens") |
| `tag:<n>` | Tag Mode shows page n: 0 its settings and "Save?", 1 the sky with the balloons, 2 a letter with its scratch card, 3 a letter with a new note |
| `sector:<n>` | the Avatar Sector shows page n: 0 the floors, 1 a floor's challenge before it or what it brought, 2 the floors with a tenth one chosen (nobody's: words in place of a card) |
| `lower-dark` | the game leaves the lower screen black beside a lit upper one |
| `always`, `never` | a rule with `never` only loads a layout (for `KHR_LAYOUT`) |

The bytes are read from the game's data image (`data_0205a8c0` etc.); `KHR_TRACE_LAYOUT=1` logs each scene
change and layout switch. Checked with `islands.txt`: the area byte is 4 in the fields and battles of
Destiny Islands and the System Sector and 2 in the main menu and Stat Matrix.

## The layouts shipped

One field layout, drawn in the field view the settings choose (the `view` setting; these files are its
variants, never chosen or cycled on their own):

| Field view | File | Picture |
|---|---|---|
| Widescreen (default) | `field.txt` | the upper screen over the whole picture, `wide`; the lower screen's map (8,24 240x128) as an overlay box at the top right (752,108 200x107), 85 % opaque, smoothed |
| 4:3 centred | `field43.txt` | the upper screen at the DS's aspect over the picture's height, centred (117,0 725x544), black bars at both sides; the same overlay box |
| 4:3 + side screen | `field43side.txt` | the upper screen 4:3 at the left edge at full height (725x544), the whole lower screen small at the right (235 wide, `fit`), where it can be touched; no overlay |
| Stretch | `fieldstretch.txt` | the 4:3 upper screen stretched over the whole picture (no widened camera); the same overlay box |

Where the 3D cannot be widened (headless runs, `KHR_WIDE=0`) Widescreen shows as 4:3 centred, so no picture
(the play tests' one-screen views among them) is ever stretched by accident. `menu.txt`: both screens side by
side at 2.5x (480x360 each), the upper on the left. Built in (no files found): both screens stacked.

Rules (`rules.txt`), used in the Auto layout mode: fields and battles (`3d-upper playable !cutscene`)
get the field view, also while paused (the Pause box is on the upper screen); cutscenes over the field (`3d-upper cutscene`) the field view full screen (the rule option
`hide-overlays`: no overlay box); films one screen, large; the title, whose picture spans both screens, side by side; everything else (menus,
the Stat Matrix, shops, saves) what the setting `menus` says.

| Layout | Files | Chosen by |
|---|---|---|
| menus | `menu.txt` (side by side), `menubig.txt` (725x544 and 235x176), `menufull.txt` (one alone) | the setting `menus` = `one` (the default: side by side for a menu without a designed screen), `side` or `big` (Display > Game menus; "Next view" there); "Full screen" for this run |
| designed menus (`docs/port/one_screen_menus.md`) | `onemain.txt`, `onesavemenu.txt`, `onesave.txt`, `onematrix.txt`; `onestatus.txt` is what the first three include | `menus` = `one`, by the overlay loaded |
| films | `movie.txt` (4:3, whole), `moviefull.txt` (the film's own 256x160 at 870x544: no black bars, "START Skip" cut off) | the setting `movie` = `whole` or `full` ("Full screen" or "Next view" while one plays) |
 In the Locked mode the field view is shown everywhere. `KHR_LAYOUT=<name>` forces
one layout (tests); F1 on Linux and the shortcut "Next view" step through the field views.

The bottom screen in Widescreen, 4:3 centred and Stretch: the overlay box (`bottom=overlay`, the default; its
place stored per layout file, moved in the menu) or hidden (`bottom=hidden`). Overlays (`overlay` shapes) fade
out with the lower screen: when its engine shows nothing (display off, forced blank) or the game darkens it to
black (master brightness, or a darkening of every layer by BLDY), so an event that blanks the bottom screen no
longer leaves a black box over the picture. A screen the layout does not show is not drawn; one shown only in
an overlay box is drawn every fourth frame (`KHR_2D_OVERLAY_EVERY`), and only the part the layout shows.

A touch stays with the shape it began on until the finger is lifted, also where it slides out of it (a scroll bar, a dial, the board pulled past
the edge); there it goes on to the DS screen's edge.

Swap screens: every shape shows the other screen in its place, whole and at its aspect, or stretched where the
layout stretches its own (Stretch); a `wide` shape loses its widening, and the overlay box is left out. So a field
view shows one screen alone, the upper one as usual or the lower one as large as its shape allows, and touches
reach the lower one wherever it is drawn; 4:3 + side screen and `menu.txt` have both screens change places. The two are apart:
the field's (the right stick) is not kept, each start shows the upper screen, and leaves the game's side-by-side menus alone; the
side-by-side one is the setting `swap` (Display > Swap screens, or the stick while both show). While
the game shows nothing on the lower screen (many events blank it) a swapped field view shows the upper one rather
than black. With `minimap=0` neither screen has anything over it. Filter: the shapes that
are not overlays drawn with nearest (Crisp) or linear (Smooth) filtering.

## Settings

`ux0:data/khrevita/settings.txt` on the Vita (Linux: `$KHR_SETTINGS`, else none): `KEY=VALUE` lines, written whole
by the app when a setting changes; unknown keys are kept, so the format grows without breaking older files
(`runtime/khr_settings.c`). Keys:

| Key | Values |
|---|---|
| `layout` | `auto` (default: by the rules) or `locked` (the field view everywhere; any older layout name reads as locked) |
| `view` | `wide` (default), `43`, `43side`, `stretch` (older files: `display=wide/43/stretch` is read when `view` is missing) |
| `bottom` | `overlay` (default) or `hidden` (older files: `overlay=1/0`) |
| `minimap` | 1 (default) or 0: the minimap overlay box |
| `minimap_talk` | 0 (default): the box fades out while a message stands over the field (BG1 or BG2 of engine A shows anything: `khr_hud_message`) and back a third of a second after, and likewise while a notice that slid in from the edge ("Gained a Level Up chip!", `khr_hud_notice`) lies where the box is; 1 (default in headless runs): it stays. Minimap > "Not in talks" |
| `overlay_pos_<layout file>` | `x,y`: the box's place in that file's picture (empty or missing: the file's own, top right) |
| `filter` | `sharp` (default) or `smooth` |
| `swap` | 0 (default) or 1: the menus' two screens change places |
| `menus` | `one` (default), `side` or `big` (the default of headless runs, whose pictures stay as they were) |
| `movie` | `whole` (default) or `full` |
| `stick_up`, `stick_down`, `stick_left`, `stick_right` | what a push of the right stick does ("Shortcuts" below): `none`, `swap`, `view`, `minimap`, `fps`, `power`, `full`, `speed`, `filter`, `interp`, `layout`, `menus`, `mute`, `tree`, `photo`; missing or unknown: `swap`, `minimap`, `full`, `view` |
| `select_up`, `select_down`, `select_left`, `select_right` | the same with Select held; missing or unknown: `speed`, `fps`, `tree`, `power` |
| `stick_camera` | 0 (default) or 1: the right stick turns the camera ("The right stick as the camera" below) |
| `button_circle`, `button_cross`, `button_triangle`, `button_square`, `button_l`, `button_r` | the DS button it presses: `a`, `b`, `x`, `y`, `l`, `r`, `start`, `select`, `none`; missing or unknown: `a`, `b`, `x`, `y`, `l`, `r` |
| `confirm_button` | `circle` (default; also missing or unknown) or `cross`, in the menu Japanese and Western: which button confirms in the game ("Confirm button" below) |
| `button_icons` | `vita` (default) or `ds`: whose buttons the game shows ("Button icons" below; headless runs show the DS's unless `KHR_ICONS=vita`) |
| `interp` | 1 (default) or 0: 60 fps interpolation (`KHR_INTERP` overrides it) |
| `fps` | 0 (default) or 1: the fps counter |
| `hud` | `edges` (default) or `middle`: Widescreen's commands, health and counters at the picture's edges, or where the DS has them (Display > HUD and text > HUD) |
| `hud_size` | `normal` (default), `large` or `xl`: Widescreen's HUD at the edges, larger ("Text and HUD size" below; Display > HUD and text > HUD size) |
| `talk_text` | `normal` (default) or `large`: speech bubbles and messages, in every field view (Display > HUD and text > Talk text) |
| `tag_letters` | seconds a balloon letter takes on average in Tag Mode with nobody near (50 at least); 0: the DS's odds, some 40 minutes; missing: 300 (0 in headless runs). Extras > Avatar letters: Original 0, Faster 300, Fast 60 (`docs/port/avatar_sector.md`) |
| `cheat_god`, `cheat_strong`, `cheat_clock`, `cheat_sp`, `cheat_exp`, `cheat_munny` | 1: that cheat is on (Mods > Cheats; `runtime/khr_cheat.c`): no HP lost, 50 times the damage, the clock gauge filled a level a hit, SP prizes x10, EXP x4, munny prizes x10. Missing or 0: off. They count at once |
| `tag_wifi` | 1: Tag Mode finds other copies of khReVita on the local network and swaps avatars with them; 0: it uses no network; missing: 1 (0 in headless runs). Extras > Tag Mode Wi-Fi (`docs/port/avatar_sector.md` "Over Wi-Fi") |
| `tag_online` | 1: Tag Mode also swaps cards over the server below; 0 or missing: no (`docs/tag_server.md`). Extras > Tag Mode online |
| `tag_server`, `tag_password` | the server's address (a name or an IPv4 address, `:port` behind it unless 27260) and the room's password, as typed (63 characters) |
| `tag_key` | made by the program at the first use: how the server knows this player again. Whoever has it is this player there |
| `tag_known1` to `tag_known8` | made by the program: the Tag Mode servers met so far, the latest first: 16 digits for address and port, then the server's own key. A server with another key at that address is told nothing until Trust the server anew forgets the line |
| `tag_forget` | 1 while the server has still to delete this player's card (Delete my card) |
| `player_name`, `player_message` | the DS owner's nickname (10 characters, default Sora) and message (26); Extras > Avatar name, Avatar note |

A tap in the rear touch pad's top right corner shows or hides the bottom screen (`bottom`).

## Shortcuts

The Vita's right stick, which the game does not know, has an action for each of four directions
(`render/khr_shortcuts.c`; Settings menu > Controls > Hot keys), and four more with Select held (2x speed, FPS counter, map or tree, power mode):

| Right stick | Default | |
|---|---|---|
| up | Swap screens | the bottom screen instead of the top one in fields, and back; side by side they change places |
| down | Minimap | the overlay box |
| left | Full screen | the menus' big screen alone; a film without its black bars; a field without the minimap |
| right | Next view | Widescreen, 4:3 centred, 4:3 + side screen, Stretch, and round again |

A Select held for a hot key never reaches the game.

Also to choose from: Speed 2x, FPS counter (off, or on in the corner it had last; top right at first) and Power mode (the next one).
What a push changes is kept in `settings.txt` like the menu's choices. One push is one action: the stick has to go well out in
one direction (88 of 128; slanted pushes do nothing) and come back near the centre (40) before the next. The game never gets it,
and with the settings menu open it does nothing. The action is done when the render thread has finished a frame, so no picture
is half before and half after it. A note says what was done for 1.25 seconds at the bottom ("Bottom screen", "4:3 centred"): a
texture of 320x40, drawn once, as the fps counter's. On Linux: I, K, J, L or a controller's right stick; in scripts `RS_UP`,
`RS_DOWN`, `RS_LEFT`, `RS_RIGHT` in `KHR_HOST_INPUT`. Test: `build/linux/shortcuts_test`; `build/linux/menu_test` presses at random through every page of the
settings menu and checks that each row fits, is reached and has its description whole.

### The right stick as the camera

Controls > Right stick: Camera (`stick_camera=1`; off by default, and then nothing here applies). The stick turns the field's camera by as much as it is out: nothing up to 24 of
128, the whole of the game's own step at 116, finer near the centre. It is the game's own turning, by its camera speed and inverted axes: two patches (`port/patches/ov047`) let the
stick give the direction and a part of the step where the D-pad with R held or a drag over the touch screen would. So the camera goes as far up and down as it does there, it keeps its own
distance from walls, and the 60 fps interpolation has nothing new to know. Where that code does not run the stick does nothing: side-scrolling, turn battles, fixed cameras, events, and while a target is
locked on (L + R). As Sora walks the game would bring the camera back to its own height; it stays where the stick put it. (R alone still brings it behind Sora.)

The hot keys then need Select. **Select + right stick** is the same four as ever, and the stick's own four are on **Select + D-pad** (the menu's labels say so). A push is what it was as it
began: with Select held a hot key, else the camera's. The D-pad counts only when pressed after Select, and not the left stick, so Select pressed while Sora walks is the map's zoom as before.
In the aiming view of a finish command (D-Fira; ov048's camera, on the D-pad) the stick moves the sight.

### Photo mode

A hot key action (`photo`, on no key by default) and Extras > Photo mode, in fields and battles. The game stands still, the HUD and the minimap are gone, and a free camera looks round: left stick or
D-pad moves, right stick turns, L and R go down and up, Square puts it back, Triangle hides the line of help, circle or cross leaves. The console's own screenshot takes the picture.

The game draws nothing for it. A 3D list keeps its polygons as they were sent, before clipping, with the cameras they were drawn by (`gfx/g3d.h`), so `render/khr_photo.c` takes each one back to the world and puts
it before the free camera, once for each picture in which the camera moved. What is flat on the screen (markers over heads, plates) is left out. The game leaves out what its camera does not see, so for the four lists before
it stops everything counts as in view (`khr_view_all`, two patches in `port/patches/ov021`): the game runs on for about 8 VBlanks after the button. Nothing of its memory is changed.

The camera stays within 12 units of what the game's looked at and above the ground there; it goes through walls. Sparks and other pictures that always face the camera
stay turned to the game's, and beyond the edge of a room there is nothing. Not in events, menus, side-scrolling stages or painted rooms: a note says so.

It turns by the game's inverted axes too (Config): the same way as the right stick turns the game's camera. To try them without the menu, set them in a copy of a save:
`savedit.py edit --bits 0x143da:1=1` for up and down, `0x143d9:1=1` for left and right.

**Buttons** (Controls > Buttons, `khr_buttons_map`): which DS button each of circle, cross, triangle, square, L and R presses. Applied after the menu's chord and the hot keys; the
settings menu keeps its own. A DS button that nothing presses any more is named under the list.

**Confirm button** (Controls > Confirm button, `confirm_button`): Japanese or Western. With Western, circle and cross trade what they press in the game, whatever their
settings say, so at first cross is A and circle B. The settings of the buttons
themselves are not touched, and the Buttons page shows what each really presses (a change made there goes to the setting that counts for that button).
The system can swap the two for every app (Settings > Accessibility > Button Assignment): `khr_host_buttons_swapped` reads that at the start from the registry
(`/CONFIG/ACCESSIBILITY`: `keyremap_enable`, and `keyremap_data`, a byte for each button with the number of the one it presses, circle 11 and cross 12), and
`khr_host_poll` gives the button really pressed. Other
changes made there are not looked at: the icons then show the button the system tells of.
Japanese (circle) is the default, whatever the console's region: the names are only those of the two habits. With the two swapped in the system's settings and nothing
chosen here it is Western: those players have confirmed with cross all along, so an update changes nobody's controls. The settings menu's own buttons go by the console, and by cross once Western is chosen here.

**Button icons** (Controls > Button icons, `button_icons`; `render/khr_icons.c`): the game's A, B, X and Y become the symbol of the Vita's button that
really presses them, by the two settings above (`khr_buttons_presser`: the button in the same place if it does, else the first that does). L and R stay
letters unless another button presses them. A letter that nothing presses stays too, and so do START, SELECT and the D-pad. The symbols are drawn by the port:

- Texts: the fonts have a character for each button (U+3349 A, U+3314 B, U+3322 X, U+334D Y, U+3318 L, U+3327 R). `G2D_DrawCharGlyph` (a patch) draws ours in its place,
  so a change shows with the next text drawn; words already on the screen stay as they are.
- The HUD (`ui/btl/btl_*.p2`): the X and A discs of the command list, its "L+", and the small yellow L, A, B, X and Y beside the arrows.
- The prompts, 32x32 textures: the ring of the finish commands (`btlui.p2` 108 to 111, A, B, X, Y) and the turn battles' (`w_*.p2` 13 and 14, Y and A).

The last two are changed in VRAM, where every layout and HUD size takes them from. Once a VBlank the pieces written since the last one are looked through for a word of
each picture's frame, then compared by checksum; a change of the settings looks through all of it, so it shows as the menu closes. What is not the game's own picture (a mod's font or
sheet) has another checksum and is left alone, and a texture that a mod replaces keeps the game's texels, by which the mod's is found. `KHR_ICONS=vita|ds` goes
before the setting. `port/tests/icons_test.c` tests all of it on made-up pictures. The page tabs "L" and "R" in the menus' pictures always stay letters.

**Map / tree** (`tree`): a tap of the game's own TREE / MAP button (224, 150 on the bottom screen, 6 VBlanks), so it does what the button does and nothing while the game hides it.
With the bottom screen out of sight it is shown first.

**R held in a talk** (`khr_rush`, `render/khr_display.c`): the DS finishes a page of text and turns it at a press of A, L or R, in the talk scenes (ov036) and in a field's balloons (ov001). Three patches take R held for
20 VBlanks as a press every 8. Questions look at other buttons and wait.

**Twice the speed** (`khr_speed_set`, `runtime/khr_irq.c`): the host's counter, by which the game, its alarms and the sound's driver all go, runs twice as fast. The sound's samples lie
twice as far apart in the game's time (an octave up, no more mixing); the pictures between lists rest and only the game's own (60 a second then) are drawn; the clocks are at their top. A film
plays at its own speed. Not kept in the settings. "2x" stands in a corner meanwhile. `clock_test` covers it. Three and four times were tried on the Vita at 444 MHz
and left out: the clock and the music kept up, the game did not. By its own lists it ran 1.9 times as fast in the First District and 2.2 in the Lotus Forest's fight at 3x, 1.8 at 4x, against a true 2.0 at 2x.

**Save backups** (`runtime/khr_saves.c`; Extras > Save backups): before the first write of a save (none for ten seconds before it) the save as it was goes to `<save>_backups/<number>_<date>_<time>.sav`,
the last 8, none twice in a row, no blank one. Going back keeps the present save first and starts the program again. Headless runs only with `KHR_SAVE_BACKUPS=1`. Test: `build/linux/saves_test`. The save itself is written once, six frames after the last of the
game's 122 writes (`khr_backup_flush`), or before the program ends; a file written after each held the Vita's picture for 8 seconds.

**The HUD at the edges** (`render/khr_hud.c`, `khr_gl2d_plan_hud`; Widescreen only). In fields and battles the HUD is engine A's BG3, messages are BG1 and BG2, and the plates behind the
commands, their recharge bars and the counters at the top left are flat 3D of the game's own (the same w, 1024.0, at every vertex). Before a picture is drawn the 32x24 cells of the
screen that hold anything are gathered into parts that touch: one at the left edge moves out by the picture's extra columns with it, one at the right edge likewise, one in the middle or
with a message in it stays. A small one just beside a part that moves goes with it (the "LV" mark of a command that went up a level, what a partner thinks). A room's name long enough to touch the
health (white writing, palette 15) is a part of its own, so that the health need not wait in the middle until the name has gone. The 2D is composed by the same programs in pieces, each reading the layers from its place (`draw_pieces`); the 3D's plates go with the part they lie under, its counters with
the left edge, marks over people stay. The wipe the HUD comes with (a window over the 2D alone) goes with it. Scenes with sprites, a window over the 3D or a see-through rear plane are left as they are. The plates a finish command's ring touches
("Combo limit", an ability's name) go to the edge from under it (`from_under`): they are the HUD's own BG, so their old place is drawn once without that BG and their new one with it alone. Under the box
INFORMATION, across the whole top, the counters stay in the middle, where it covers them as on the DS. Test: `build/linux/hud_test`.
`KHR_TRACE_HUD=1` logs each change of its place, `KHR_TRACE_HUD=2` the cells of every plan too (headless runs then draw every frame).

**Text and HUD size** (`render/khr_hudsize.c`; test: `build/linux/hud_test`). A DS dot is 2.83 pixels of the Vita's screen. Large draws the HUD's dots 4 pixels large, Extra large 5: whole
pixels, so every dot is as large as the next. Where only less fits a part takes 4 or 3.5.
- *What grows.* The parts at the edges, from their own corner: commands, health, an enemy's name and health, counters and gauges at the top left, notices, the party's
box of turn battles. The partners' faces go beside the health, which grows into their place. The line of information across the top is 3.5 pixels a dot, all that fits across; the counters wait under it,
as on the DS. A room's name stands between the commands and the health, or over the health. The minimap's box is 1.25 or 1.31 times as large and 14 pixels lower; a place the player gave it keeps
its share of the room at each side. Marks over people, the reticles and what else belongs to a place in the 3D stay.
- *What slides in from the left* (`slid_in`) has places of its own, so that the commands keep their size: "Obtained" (rows 5 to 8) and a counter command's name (rows 10 to 12) stand over
the commands at Large; at Extra large, where nothing is free there, the name stands beside the commands and "Obtained" at the top beside the counters, at up to 3.5 and else their normal size.
- *The counters* have the 39 dots from the top to themselves, for what they gain or lose appears under them, and a floor challenge's gauge pushes the points down. So they are 4 pixels a dot at Large and at
Extra large (there the commands leave no more). At Normal the points under a gauge, and a gain or loss while it is still large, stay in the middle.
- *A finish command's ring* takes the picture's whole height: all is at its normal size until it is over; the minimap alone stays large.
- *Nothing over another.* The parts are placed one after the other (the minimap, messages, commands, health, ...), each at the largest step at which it is inside the picture and over nothing it was not
over before; where one finds no place, all go a step down. So Extra large is Large for a moment while a long room name shows.
- *Bubbles* (Talk text) grow about the end of their tail (the narrow rows beyond the body, `bubble_tip`), without one about their middle, and are pushed back into the picture. Where that would push a
bubble down by more than 32 pixels, away from the mouth, it is 3.5 pixels a dot instead of 4. In the story's talk scenes the bubble is the one text BG before the 3D (`plan_talk`); it stays inside the 4:3
picture. If the minimap stays in talks and a bubble needs the room, the box is at its normal size meanwhile.
- *How it is drawn.* The 2D is composed as before, at the DS's dots, apart from the 3D ("Sharper 3D", docs/port/render.md; with a part enlarged always so). The last step, which lays it over the 3D on the
screen, is cut into rectangles that cover the picture once (`khr_hudsize_pieces`); each reads the 2D from its place. The flat 3D's plates and bars are moved and enlarged as their vertices are made
(`hud_larger`). The filter is the player's.
- *What it costs.* The last step fills 960x544 = 522,240 pixels at every size, with the same two texture reads. More are only the 3D's plates (opaque) and the minimap's box (blended):

| Pixels | Normal | Large | Extra large |
|---|---|---|---|
| plates, Traverse Town's sector (commands, health, counter) | 29,200 | 58,100 | 77,700 |
| plates, an Avatar Sector fight | 25,100 | 49,900 | 71,400 |
| plates, a turn battle | 8,000 | 16,000 | 16,000 |
| the minimap's box | 21,400 | 33,500 | 36,700 |

So 8 % of a screen more at Large and 12 % at Extra large. The places are worked out again only when the HUD's cells, the settings or the view change.

After a change to or from Widescreen the 3D may stand squeezed or stretched for about three VBlanks, until the pictures the
game had under way are through.

## Settings menu

Opened with Start and Select together on the Vita (F2 on Linux). Start reaches the game at once; Select is held
back for 15 VBlanks (a shorter press reaches it afterwards) so that Start joining it makes the chord, or the right stick a hot key, which the game never sees (`render/khr_display.c`,
`host_buttons`); pressing Start first and Select then opens the menu too, but the game has had that Start. The
buttons held when the menu closes reach the game only after they are released. The game is paused while the menu
is open (its clock held) and its last picture stays visible around the menu's panel, presented with the settings
as they change: field view, bottom screen, filter and swap show at once over a field (the Minimap page and the
box mover show the field view whatever the scene).

Design (`render/khr_menu.c`, fonts from Noto Sans in `render/khr_font.h`): Kingdom Hearts-like deep blue panels
with a light edge and a title band, the chosen item on a bright blue command bar, its current value at the right
with arrows, a one-line (at most two) description of the chosen item under the list, and a button legend at the
bottom (circle: select or change, cross: back, left/right: change). The panel sits at the left (36,36, 452 wide),
so most of the picture stays visible. Text at 16-27 px, drawn on the CPU into a 960x544 picture sent to a texture
only when the menu changes.

| Page | Items (value, what the description line says) |
|---|---|
| Settings (main) | Resume; Display >; Controls >; Sound >; Performance >; Extras >; Mods >; Quit game |
| Display | Layout mode (Auto / Locked); Field view (Widescreen / 4:3 centred / 4:3 + side screen / Stretch); HUD and text >; Minimap >; Game menus (One screen / Side by side / Big and small); Swap screens (Off / On); Filter (Crisp / Smooth) |
| HUD and text (under Display) | HUD (At the edges / In the middle); HUD size (Normal / Large / Extra large; greyed but in Widescreen with the HUD at the edges); Talk text (Normal / Large) |
| Extras | Avatar name; Avatar note (typed; the DS had both in its own system settings; `player_name`, `player_message`; the Avatar Menu takes them as it opens); Avatar letters (Original / Faster / Fast: how often Tag Mode finds a letter with nobody near; `tag_letters`); Tag Mode Wi-Fi (On / Off; `tag_wifi`); Tag Mode online >; Game speed (Normal / 2x); Photo mode; Save backups > (the last 8, the newest first; choosing one asks first) |
| Tag Mode online (under Extras) | Online (On / Off; how the connection stands); Server; Password (each typed: the Vita's keyboard dialog, the keyboard on Linux); Delete my card; Trust the server anew (only when another one answers at the address) |
| Controls | Right stick (Hot keys / Camera; `stick_camera`); Hot keys >; Buttons > (circle, cross, triangle, square, L, R; Reset buttons); Confirm button (Japanese / Western; `confirm_button`; says which button confirms and which goes back); Button icons (Vita / DS; `button_icons`) |
| Hot keys (under Controls) | Right stick up, down, left, right, and the same with Select held: Nothing / Swap screens / Next view / Minimap / FPS counter / Power mode / Full screen / Speed 2x / Smooth or crisp / Interpolation / Layout mode / Game menus / Mute sound (not kept) |
| Minimap (under Display) | Minimap (On / Off: `bottom` and `minimap` together); Move minimap (the D-pad moves the box 8 dots a press over the live picture, a gold frame round it and a small bar at the bottom; circle or cross when done); Reset position |
| Sound | Master volume, Music, Effects and voices (0-100 %, steps of 10; `volume`, `volume_music`, `volume_sfx` in `settings.txt`; greyed with the sound off; heard when the menu closes: the game, and so its sound, is held while it is open; docs/port/sound.md "Volumes") |
| Performance | Power (Sharp Auto / Auto / Battery Saver / Max Performance; `power`, docs/port/vita.md "Four modes"; the 3D's sharpness goes with it, seen at once behind the menu); 60 fps interpolation (On / Off; greyed in the Battery Saver modes); FPS counter (Off / Top right / Top left / Bottom right / Bottom left: drawn and game frames a second, in a film the film's own, which are 15 at most; it moves off the minimap's box) |
| Mods | Cheats > (No damage, Strong attacks, Fast clock gauge, Extra SP, EXP x4, Munny x10; all off); each mod found, by name: On / Off (`mod:<folder>` in `settings.txt`; docs/mods.md). Below: its description, or once something was changed "Start khReVita again to use the changes." Seven rows, scrolling, with the place in the list in the title band; "No mods found" when there is none |
| Quit game | "Quit Kingdom Hearts Re:coded?": No, keep playing (first) / Yes, quit |

**Which button selects** is the console's own setting (`SCE_SYSTEM_PARAM_ID_ENTER_BUTTON`): cross in America and Europe, circle in Japan, or cross once Controls > Confirm button is Western; the legend
shows it (below, circle selects). `KHR_CONFIRM=cross|circle` sets it for a run. **The menu's picture** takes the Vita 21-34 ms a press (was 125-185):
a panel's row is one colour over mostly one colour, so each blend is worked out once and kept while the pixel under it stays the same. `KHR_TRACE_MENU=1` times it.

Controls: up/down choose, left/right change the value, circle selects (enters a page, toggles, runs), cross goes
back (on the main page: resume), Start closes the menu from any page.

Pictures for review: `KHR_MENU_DUMP=N[,N...]` writes the one-screen picture with the menu at those host polls
(`menu_<N>.ppm`), `KHR_HOST_INPUT` scripts the player's buttons through the same chord and menu path
(`docs/port/input_scripts.md`), and `tools/vita_gallery.py --remote <folder> --menu-labels "N=Name,..."` puts the
pages in the Vita gallery. `KHR_MENU_TEST=N` still shows the menu over frame N of a headless run.

## Widescreen

The game's cameras take their aspect ratio (fx32 4:3, 0x1555) from `LoadDefaultProjectionValues_0202a7b4`;
a port patch (`port/patches/arm9/LoadDefaultProjectionValues_0202a7b4.patch`) reads it from
`khr_projection_aspect`. While the active layout has a `wide` upper shape the display (`render/khr_display.c`)
sets it to 0x1555 x (256 + 2c) / 256, c the extra DS columns each side the rectangle's aspect asks for (41
for 960x544), draws the 3D into a framebuffer that much wider (`khr_gl3d_set_columns`) and composes engine A
over (256 + 2c) columns with the 2D only in the middle 256 (`khr_gl2d_frame`'s `columns`). A camera takes the aspect
as it is made (a room or event change), and follows a later change of the view as it is used (`khr_projection_follow`,
called by the port patch of `camera_commit_projection_0202a814`). Orthographic polygons (the same w, 1.0 or 1024.0,
at every vertex: the HUD's screen-space 3D such as the command deck's backings) are kept at their DS place.
**Talk scenes** (the story's scenes with balloons) are 2D: a 256-dot background with the people laid over it as flat 3D, so nothing exists
beyond the DS's columns, and the 2D's backdrop colour (a bright blue in every one) showed there. Such a picture is shown at the DS's 4:3 with
black bars, its size unchanged, also under its Pause box (Continue / Skip). What tells them apart, frame by frame: the 3D's rear plane is see-through (CLEAR_COLOR's alpha 0) or the 3D is off. In
the 838 `--wide` pictures of all worlds that holds for all 118 with the blue strips (and one black one), none of which has a perspective polygon, and
for no field, battle or event acted out in 3D (529; those fill the width). The side-scrolling stages (a 2D background, an opaque
black rear plane) have black sides as before.
**The falling letters and blue squares** over a field with a backdoor to find are a flat model the game draws along the DS screen's edges
(`FieldObject_DrawTargetView_02081cbc`). In the wider picture they go to its edges: the port patch `DrawNodeWithExplicitProjection_0202f1b0.patch`
marks them while the picture is wide (w is 4097 for 4096, `khr_projection_to_edges`), and the 3D's drawing moves the DS's outer quarters out as
they are and stretches what is between (`edge_x`, `render/khr_gl3d.c`). Other flat 3D (the deck, the side-scrolling stages) stays where it was.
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
