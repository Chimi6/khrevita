# khReVita

Native port of Kingdom Hearts Re:coded (Nintendo DS, US `BK9E` rev 0) from the
matching decompilation, with our own platform layer. Linux (32-bit) first, PS Vita
next. Design: `docs/superpowers/specs/2026-12-20-linux-port-design.md`.

## Goals for the Vita version (set by the owner, 2026-12-21)
- 60 fps if at all possible (game logic at 30 Hz, 3D interpolated to the display rate).
- The 100-floor Avatar Sector working.
- Mod support (replaceable content, as khdays-port does).
- Visual validation: play tests save screenshots, and a local gallery page lets the owner click
  through them quickly to spot broken graphics. Screenshots are game data: never committed or
  uploaded; the gallery lives under a gitignored folder (e.g. `docs/generated/`) and opens locally.

## Start here
New session with no other instructions: read the Hard rules, then Status below,
then ask the user what to start.

## Status and next steps (as of 2026-12-22)
- Done: design approved; repository skeleton; plan 1 (foundation): build container
  (`tools/container.sh`), report tools (`python3 -m tools.gen ...`, tests in
  `tools/tests/`).
- US gaps (`docs/port/gaps.md`): 1,619,974 of 1,768,220 code bytes are C; gaps
  148,246 = 120,684 unidentified (mostly ov041 and ov022) + 22,966 asm (171
  functions) + 4,596 unmatched (15 functions).
- Compile survey (`docs/port/compile_survey.md`): 11,739 of 11,837 units compile
  natively as they are; 78 type-conflict (all fixed by `-fpermissive`), 15
  CodeWarrior-only syntax, 5 `.cpp` units not compiled (no C++ compiler in the
  container yet). Fixed DS addresses: 2,169 uses, 1,802 of them I/O
  (`docs/port/hwaddr.md`).
- Milestone 1, first slice (`docs/port/link.md`): 11,832 units compile and link
  into `build/linux/khrevita` (CMake + `tools.gen cmake`/`link`), 15 units through
  named patches in `port/patches/`, 144 function and 22 data stubs. Boot stops at
  the first stub, `OS_DisableInterrupts` in `OS_Init` (`docs/port/boot_log.md`).
- Boot bring-up (branch `boot-osinit`, `docs/port/boot_log.md`): HAL C for the
  asm SDK routines boot reaches (`port/hal/`), build-time redirection of fixed DS
  addresses to host storage (`tools/gen/redirect.py`, `docs/port/memory.md`), module
  data images at DS offsets, threads on ucontext, VBlank from the host clock, PXI
  ARM7 services, ROM card reads, DMA, overlay data re-init. Boot runs OS_Init, the
  engine init and the main loop into `InitTitleScreen` (overlay 0) and stops on a
  NULL archive in `LoadPanelBgGraphics` (a file open or allocation failed).
  Run: `build/linux/khrevita <rom.nds>`; `KHR_WATCHDOG=<s>` reports hangs.
- Title screen (branch `title-screen`, decomp at the fork's `us-ov041`,
  2600b3c70; `docs/port/boot_log.md`): the title screen shows in an SDL2 window
  (both screens stacked, 2x), from khdays-port's software 2D engines
  (`port/gpu/`) over the register/VRAM model (`port/render/khr_display.c`);
  keyboard and controllers drive the DS buttons (`port/host/sdl2/video.c`);
  save file backup memory, DS Protect stubbed genuine, sound alarms and OS tick
  on the host clock. A on the title starts a new game and stops at the opening
  movie's decoder (ov022 stubs).
  Headless check: `KHR_HEADLESS=1 KHR_DUMP_FRAME=1450 build/linux/khrevita <rom>`
  writes `build/frame_01450.ppm`; `KHR_INPUT="1700-1705:A"` scripts buttons.
- 3D (branch `render-3d`, `docs/port/render.md`): the game's GX commands reach a
  software geometry engine (`port/gfx/`, from khdays-port) through a GX register hook in
  `KHR_HW` (`port/render/khr_gx.c`), block sends and DMA; each SwapBuffers makes a
  polygon list, drawn by a GL ES 2 renderer (`port/render/khr_gl3d.c`) into engine A's BG0
  and composed by the 2D engine. The title's "Re:coded" logo (3D) shows. Window: GL ES 2
  context and presentation; headless: offscreen EGL (surfaceless), else the software
  reference rasteriser (`port/gpu/gpu3d.c`). `KHR_RENDER3D=soft|check`. Tests:
  `build/linux/g3d_test`. The last two lists are kept for 60 fps interpolation.
- Movie and New Game (branch `movie-newgame`, `docs/port/boot_log.md` stops 37-48):
  the five ov022 `.cpp` units compile with g++; MobiClip movies are decoded natively
  (khdays-decomp's portable decoder, `port/movie/`, tables from the ROM through
  `khr_romfill.c`, which fills every overlay's data stubs from its ROM image); OS
  alarms fire on the host clock (`khr_alarm.c`); x86 division by zero gives the DS
  result (`port/host/linux/div_fixup.c`). The opening movie plays with subtitles
  (START skips it), New Game loads the field session (ov001) and its Disney Castle
  movies play; the field mode switch builds the field HUD and stops in its menu. Decomp ABI fixes
  as named patches are listed for upstream in `docs/tech_debt.md`.
  Headless (now on the fast clock): see `tools/input/newgame_to_field.txt`.
- First field (branch `field`, `docs/port/boot_log.md` stops 48-69): headless runs use a
  fast deterministic clock (`KHR_FAST`, default headless; ~3,800 frames/s) and scripted
  input from files (`KHR_INPUT=@tools/input/newgame_to_field.txt`, format in
  `docs/port/input_scripts.md`); `KHR_WATCH` sets hardware write watchpoints. Fixes: DS
  division by zero (quotient = dividend, remainder 0), no `-malign-double` (mwcc aligns
  u64 to 4), struct returns made caller-pop for every aggregate-returning function, hand
  overlay loads, new redirect and link rules, an ITCM code table; register pass-through
  and wrong-overlay decomp bugs as named patches (listed for upstream in
  `docs/tech_debt.md`). New Game reaches the first field (~frame 8,500): field HUD and
  radar on the bottom screen, 3D on the top, though the 3D view is wrong (a striped
  surface fills it).
- Field drawn right (branch `field-fix`, `docs/port/boot_log.md`): the Station of Awakening's
  stained-glass platform, sky and Sora draw on the top screen; walking works
  (`tools/input/field_walk.txt`). Fixes: the GX hook takes a re-handed port word as fresh and the
  redirect maps `(base + offset)` inside a cast as one address (NNS G3D's skinning matrices); VRAM
  banks keep their contents when VRAMCNT moves them (`runtime/khr_vram.c`); two more register
  pass-through patches. Debug dumps: `KHR_TRACE_GX`, `KHR_DUMP_POLYS`, `KHR_DUMP_STATE`.
- Station of Awakening to the first battle (branch `event-combat`, `docs/port/boot_log.md` stops
  69-75): stop 69 was a register pass-through (the field objects' resource index never reached
  the object manager, so they all loaded one wrong model); 34 patches for such calls in ov001, ov016,
  ov021 (several were heap frees and destroys of a stale pointer: a double free broke the object
  heap), a redirect rule for register addresses named by a define. `tools/input/first_battle.txt`
  plays the centre event, the sword/shield/form choices, Disney Castle, the rainbow stair and the
  Shadows' Keyblade cutscene to the battle field (~21,080). New switch: `KHR_TRACE_SCRIPT`.
- First battle (branch `abi-battle`, decomp at the fork's `us-abi`, 8e842b87d; `docs/port/boot_log.md`
  stops 75-80): the fork fixes the register pass-through sites in the C, so the 46 port patches for
  them are gone. `tools/input/first_battle.txt` now plays the first battle: the Shadows spawn, Sora
  takes hits, combos defeat them (HP orbs, prizes), more waves with the command deck, stat matrix
  and clock level tutorials, a level up and the main menu tutorial (~26,600). Fixes: GCC built with
  `-fno-aggressive-loop-optimizations` (one-element arrays used as tables: the Shadows' stage object
  lookup), a zero-width bit-field after bit-field runs (mwcc's struct layout), host addresses for
  pointers in ROM-filled data stubs, CLZ HAL C, two decomp data/declaration patches.
- A full mission (branch `awakening`, `docs/port/boot_log.md` stops 81-88): `tools/input/awakening.txt`
  plays on from the first battle: the main menu, the Stat Matrix (Level Up chip installed, LV 2), the
  save point (a save in slot 1), the door opened with the Keyblade, and Destiny Islands to its field
  (~34,800). `tools/input/continue_awakening.txt` loads that save from the title (CONTINUE) and reaches
  the same field (~6,500). Fixes: the link follows the DS relocation and overlay overlap over a wrong
  overlay in a name, and binds calls that two loadable overlays share to run-time thunks
  (`khr_dispatch_*`, picks the overlay loaded last); the random seed's uninitialised words (runs
  differed with ASLR; now deterministic); the fast clock's VBlank-counter spin needs 256 reads (the
  Stat Matrix ran at a sixth of its speed); qsort (EU gap fill) and SHA-1 (HAL C) for the save; two
  wrong-overlay table patches in ov039.
- Destiny Islands (branch `islands`, `docs/port/boot_log.md` stops 89-91): runs no longer depend on
  the link's layout (a new worktree's build, `-falign-functions` or 4 KiB of padding used to change the
  first battle): the redirect had turned data-table words that look like hardware addresses (89 sine
  table entries, the bit-count table) into host addresses, and five data units name such words as
  symbols (patches; listed for upstream). Two layouts and a zero-initialised-locals build now give the
  same frames and save. The Stat Matrix's black CPU was highlight shading. `tools/input/islands.txt`
  (from the awakening save): Selphie's blox, Wakka's special block (HP +2 chip installed, Scan), "Track
  down Tidus!" and the Secret Place (~16,100). "The map" tutorial's black bottom screen is the event
  script's brightness hold (not a bug). Walking scripts: `KHR_TRACE_PLAYER`, `KHR_TRACE_ACTORS`;
  layout checks: `KHR_DUMP_ARENA` (`docs/port/input_scripts.md`).
- Destiny Islands to Traverse Town (branch `islands2`, `docs/port/boot_log.md` stops 92-93): `islands.txt`
  now plays the whole world from the awakening save: Tidus was a missed route, found with the trigger
  trace (`KHR_TRACE_TRIGGERS`; the field script's range triggers and the events bound to them): the
  shack's deck (the stranger, an invisible door), a portal into a system sector (two floors of Shadows,
  the rewards screen), the bridge it restores to the paopu islet, Tidus and his battle, the stranger and
  the keyhole in the Secret Place, the Darkside on the Storm-tossed Island and Traverse Town's First
  District (~89,500). Fixes: the unmatched ov034 results scene init (`func_ov034_020ba3e0`) is a gap fill
  from its EU C (patches can now target `eu/` sources); data-unit register-looking words stay numbers
  unless their table is all registers (NNS G2D's BG size tables). `python3 -m tools.gen datarelocs` checks
  every data-unit pointer against the ROM's relocations (none bogus left). `KHR_TRACE_ACTORS` adds scene
  objects, enemies and spawn groups. Two layouts give the same frames to 89,500.
- Traverse Town (branch `traverse`, `docs/port/boot_log.md` stop 94): enemies were invisible and not updated
  as on the DS wherever the view test ran: `MTX_Copy43To33_01ff913c`'s assembly transposes (NitroSDK's
  `MTX_Transpose43To33`) and the HAL copied, so the camera's frustum planes faced the wrong way. Fixed; the
  fights changed, so `awakening.txt` and `islands.txt` were re-walked (System Sector floor 2 by spawn group,
  jumps against the Darkside); `islands.txt` now goes on to the Second District and saves there (~92,260).
  `tools/input/traverse.txt` (from that save): Huey, the Shadow and Large Body waves (circling while
  attacking), "Head to the alleyway!", the Alleyway to the far end of its top corridor (~16,200, "Find
  Dewey and Louie!"). Two layouts give the same frames and saves.
- Play tests and gallery (branch `gallery`, `docs/port/playtest.md`): `python3 tools/playtest.py --rom <rom>` runs the
  input script chain, dumps the `# shot` checkpoints (85) and writes `docs/generated/playtest/latest/index.html`, a
  click-through screenshot gallery (OK/Problem marks, diff vs the previous run, optional build A and 3D check), and
  `gallery.html`, the same page with the pictures embedded (for Flatpak Firefox, which gets only the opened file).
- The Alleyway to Dewey (branch `traverse2`, `docs/port/boot_log.md`): no new stops. `traverse.txt` now ends with a
  save at the Alleyway's save point (~13,540); `tools/input/traverse2.txt` (from it): north up the walkway, a bug
  blox and the ledge of trigger `ev_vo3` ("Hey, over here!"), the raised walkway (y 5), Dewey's event and "Go after
  Dewey!" (~4,550), back down (~4,950). Room levels from `KHR_PROBE_FLOOR` (floor heights over a grid); `PLR` in
  `KHR_TRACE_ACTORS` gives the player's address for `KHR_WATCH`. 98 play-test shots, the same in two layouts.
- Traverse Town's Second District (branch `traverse3`, `docs/port/boot_log.md`): no new stops. The Alleyway's only
  exit is a collision-mesh door (`gate06`, beside the spawn point); doors are mesh faces linked to named entries,
  traced by the new `MSH`/`FCE` lines of `KHR_TRACE_ACTORS` (`KHR_PROBE_BOX` sets the floor-probe grid).
  `traverse2.txt` now goes on through that door to the Second District: Dewey, a fight, "Find the backdoor!" and a
  save at its save point (~12,150); `tools/input/traverse3.txt` (from it): the strange portal, its system sector (a
  walking tower of blox, cleared by circling and attacking), the rewards, "Take Dewey back to Cid's place!" and a
  save at the same save point (~20,640). 135 play-test shots, the same in two layouts.
- The First District and the backdoor (branch `traverse4`, `docs/port/boot_log.md`): no new stops. `tools/input/traverse4.txt`
  (from the `traverse3.txt` save): `gate02` to the First District, the Third District's locked door, Cid at his counter
  ("Search the Third District for Louie!"), the way back walled off ("Find the backdoor!") and a save at the First
  District's save point (~10,780); `tools/input/traverse5.txt` (from it): the backdoor portal in the terrace's door, its
  system sector's floors 1 (bounce blox) and 2 (ghost blox, timed with the new `KHR_PROBE_REPEAT`) and floor 3 to "3/9"
  (~11,950; no save yet). Attacking in place beats system-sector Shadow groups faster than circling. 175 play-test
  shots, the same in two layouts.
- The backdoor sector's end and the Third District (branch `traverse5`, `docs/port/boot_log.md`): no new stops.
  `traverse5.txt` now finishes floor 3 (a ghost blox column to the y 12 level, a platform of blox), the rewards and saves in
  the First District ("Search the Third District for Louie!", ~19,470); `tools/input/traverse6.txt` (from it): gate01 to the
  Second District, gate03 to the Third District, "Louie! Are you there?" and the first wave of its fight (~9,900; no save).
  GL 3D fix: non-planar polygons of four or more vertices are drawn in two-row bands interpolated along their edges, as the
  DS and the software reference do (a triangle fan shifted the system sectors' wall textures by up to 20 texels; far pixels
  in `traverse5` 10,300 -> 3,373). 197 play-test shots, the same in two layouts.
- The Third District, the stranger and the new backdoor (branch `traverse6`, `docs/port/boot_log.md` stop 95): Sora's damage
  matches the game's formula (difficulty index 1, defence 31; not a port bug). `traverse6.txt` now wins the second wave (the
  Large Body and Red Nocturnes) by circling while attacking, follows the stranger to the Second District and the First District
  ("Find the backdoor!") and saves there (~15,340); `tools/input/traverse7.txt` (from it): the strange portal at the plaza's
  north end and its system sector's first room (no save yet). Fixes: the ov024 board's random fill shifts as ARM does
  (`1 << -1`, a crash in the LZ decoder), the packed-bits writer's wide shifts, the ov034 stage table's bogus relocations
  (bonus bytes named as ov001/ov015 addresses: tile counts from pointer bytes, layout-dependent), and the link sizes a ROM-filled
  data stub past a bogus DS symbol inside a pointer word (ov001's controller state table). A shift-trapping build
  (`-fsanitize=shift-exponent -fsanitize-trap=shift-exponent`) runs the chain clean. 217 play-test shots, the same in two layouts.
- The Vita build, armhf and one screen (branch `vita-spike`, merged into main on branch `unify`; `docs/port/vita.md`,
  `docs/port/arm.md`, `docs/port/layouts.md`, `docs/port/render.md` "2D on the GPU"): `tools/vita.sh build` makes
  `build/vita/khrevita.vpk` with VitaSDK in podman (vitaGL with an explicit memory budget, ARMv7 context switch, DS division,
  context stacks carved from the runtime thread's stack and checked for overruns); `tools/vita_deploy.py` installs, launches
  and fetches logs over vitacompanion. ARM layout: 64-bit members 4-aligned by the redirect pass, `-fno-short-enums`,
  `-fpcc-struct-return`, bit-31 file-id tests through `khr_is_file_id`, section-relative link aliases. `tools/arm.sh` builds
  and tests an armhf Linux build under qemu-user with the Vita's flags (`awakening.txt` matches x86; `islands.txt` parts in
  Tidus's battle, open). x86 now builds with SSE arithmetic and has fixes found on ARM (the OSAlarm layout, the Newton solver's
  float calls, an unsequenced argument in `DrawRotatedImageQuad`). The 2D engines are composed with GL ES 2
  (`render/khr_gl2d.c`, `KHR_RENDER2D=gpu|soft|check`; 0 pixels differ from the software reference in every play-test shot);
  one-screen 960x544 presentation from `layouts/` chosen per scene (field: the upper screen widescreen through the game's
  camera aspect, never in headless runs; menus side by side), touch mapped through the layout (not yet given to the game);
  3D at 60 fps by interpolating the last two lists (`KHR_INTERP`, `gfx/g3d_interp.c`); compiled programs cached on the card.
  On the device: logos and title at 27-40 fps, fields ~18 fps; since the 2D upload, caching and 3D shader work
  (real clock, 444 MHz) the title holds 58 fps and the First District field 54 fps (Measurements in `docs/port/vita.md`).
- One codebase (branch `unify`): main and `vita-spike` merged; the SSE x86 build changed the fights, and every script still
  reaches its end and saves except where re-walked: `traverse3.txt`'s blox tower now falls at ~23,500 (was ~14,800), so the
  script attacks to 27,000, walks from the room's east corner and saves at ~33,040; `islands.txt`'s Darkside fight plays
  differently but ends as before (other prizes: 730 munny at its save, was 824). Linux, armhf (qemu) and Vita builds, tool
  tests and g3d_test pass; 219 play-test shots, each with its one-screen view, the same in two layouts with the same saves; `KHR_RENDER2D=check` 0 of 438 engine frames differ.
- The second backdoor's sector, Cid and the Second District's glitch (branch `traverse7`, `docs/port/boot_log.md`): no new
  stops. `traverse7.txt` now finishes stage 6 (four rooms; "ENEMIES x/3" counts bug baddies: room 1's Large Body and two on room 3's
  y 5 level), the terminal, the rewards and saves in the First District ("Go see Cid!", ~17,870); `tools/input/traverse8.txt` (from
  it): Cid ("Find Louie!"), gate01 to the Second District, glitch blocks and trigger `pop_dbg2` ("Find the backdoor!", ~7,600; no
  save). A game over in a system sector restarts the whole floor; the fights' patterns were found by a random search harness. The
  Avatar Sector's stage table group (0x1a) holds ten boss floors (levels 10-90, 99) and six random-floor variants; world 0x15's
  13-floor sector sets session bit 0x380c when cleared (likely the unlock). 250 play-test shots, the same in two layouts.
- Playable on the Vita (branch `vita-play`; `docs/port/vita.md` "How to play" and "Render thread", `docs/port/layouts.md`
  "Display modes", "Settings"): the drawing on a render thread on the second core (the game, which needs ~10 ms of
  each VBlank on the Vita, used to get ~1 ms and ran at ~2 frames a second in fields while the screen showed 56 fps;
  now ~47 game frames a second, fields and battles drawn at 37-40 fps with interpolation engaging, the title at 57);
  touch given to the game (the ARM7's auto sampling, PXI tag 6); the settings menu on Start+Select (display mode
  Widescreen / Original 4:3 / Stretch, the bottom screen box on/off, layout auto/locked, quit) kept in
  `settings.txt`; the box fades with a blanked lower screen; the play tests' one-screen views are 4:3, and
  `tools/playtest.py --wide` adds widescreen ones. Polygons inside the view skip clipping (play tests ~35 % faster).
- The stair lane's backdoor and the slider blox (branch `traverse8`, `docs/port/boot_log.md` stop 96): slider blox fell through
  every floor (`MoveFieldObjectWithCollision_020a34fc` kept the sweep's delta and swept box in locals that the collision query
  reads from the shape; mwcc's stack layout hid it): patched, listed for upstream. `traverse8.txt` now climbs the glitch blocks by
  the plaza's west wall onto the stair lane, enters the portal and clears its sector's floor 1 (sliders pushed into steps, the bug
  Soldier, the link) to floor 2's start (~13,000; no save). New debug aids: `KHR_DUMP_MESH` with `tools/meshmap.py`, multi-height
  and fine floor probes with `tools/levelmap.py`, `KHR_TELEPORT`, `KHR_FREECAM` (`docs/port/input_scripts.md`). 265 play-test
  shots, the same in two layouts.
- Vita fixes and the settings menu (branch `vita-ux`; `docs/port/vita.md` "How to play" and "Toward 60 in fields",
  `docs/port/layouts.md` "Settings menu"): skipping a movie with Start froze the game on the real clock (the movie loop
  waits for a VBlank-driven fade with no delivery point left; `khr_irq_async` at that loop and at OS tick reads, host clock
  only); Start reaches the game at once, only Select waits for the chord. One field layout in four field views (Widescreen,
  4:3 centred, 4:3 + side screen, Stretch), the bottom screen as an overlay box or hidden, filter, swap, Auto/Locked; the
  designed menu (Kingdom Hearts-like pages, Noto Sans bitmap fonts, live preview, minimap mover, fps counter);
  `KHR_HOST_INPUT` and `KHR_MENU_DUMP` script and picture it. Field 36.5 -> 50.8 drawn fps (Widescreen, minimap on),
  battle 43.5 -> 57: the minimap's screen drawn every 4th frame, a plain composition program when nothing blends.
- The pair blox, Louie and the Keyhole (branch `traverse9`, `docs/port/boot_log.md` stop 97): pair blox behave as the decomp
  designs them (each moves alone when hit; pushed into its partner they merge into a prize blox; traced with the new
  `KHR_TRACE_FOBJ`): not a port bug. Floor 2's wall is crossed by merging the pair whose green blox holds up a grey column, which
  then floats so Sora walks under it. `traverse8.txt` now clears floors 2 and 3, climbs to Louie on a roof ("Obtained Blizzard.")
  and saves in the Second District (~32,450); `tools/input/traverse9.txt` (from it): the stranger, the Mystery Pieces, the Keyhole
  and its side-scrolling stage 1 to stage 2's large Heartless (~23,600; no save). Fix: the game froze entering the Keyhole (a
  register pass-through in ov017's stage-object chain walk; ov020 has the same one): patched, listed for upstream. 289 play-test
  shots, the same in two layouts.
- 60 on the Vita (branch `vita-60`; `docs/port/vita.md` "60 in fields and battles"): the First District field and the
  backdoor sector's first battle, both in Widescreen with the minimap, draw every VBlank (59.8 fps; were 50.0 and
  51.4): the present's colour-key program ran on every screen pixel (now a keyless one), and the profile's report
  stalled the render thread ~0.4 s every 5 s (now written by a thread of its own). Linux frames, checks and
  g3d_test unchanged.
- The Keyhole, the Guard Armor and Wonderland (branch `keyhole`, decomp at the fork's `us-abi2`, 6ef5a07b5; `docs/port/boot_log.md`
  stop 98): stage 2's large Heartless was not a port bug (new `KHR_TRACE_HITS`, `KHR_TRACE_HP`, `KHR_TRACE_SCROLL`: hits land, its
  guarded front blocks most; rolling and jumping round it wins), and after it the stage climbs to trigger `scr1` before scrolling on.
  `traverse9.txt` now plays stage 2 (climb, rooftops, goal waves), stage 3, the Terminus (Wind Spin kept) and the Guard Armor,
  "World complete!" and Wonderland's Clearing to "Retrieve the Inkling!" (~69,500; no save yet; ~240 of the 512 script steps).
  Fix: a crash after the Guard Armor (`OpenFieldSubScreenLayer_02071d6c` named ov045's descriptor without its overlay, and the link
  took ov034's): patched, listed for upstream. us-abi2 fixes stop 97's chain walks in the C (their port patches dropped; saves
  unchanged). 302 play-test shots, the same in two layouts.
- Sound (branch `sound`, `docs/port/sound.md`): the ARM7 sound driver in C from khdays-port (`port/sound/`; Re:coded's
  ARM7 driver checked to be the same code: protocol, records and routines, tables found at Re:coded's addresses and read
  from the ROM), the DS's channels and a block mixer, bridged in `runtime/khr_sound.c`: music (sequences and streams),
  effects, voices and the movies' audio, through SDL2 audio on Linux and sceAudioOut on a thread on the Vita's third
  core. Headless runs stay deterministic (`KHR_SOUND_WAV` writes what would be heard); 289 play-test shots and the
  saves the same as before. Vita: fields and battles still 59.8 fps, 0 underruns, the audio thread ~24 % of core 2, the
  game's thread under 1 ms a second. Settings menu > Sound: master, music, effects and voices volumes.
- Wonderland (branch `wonderland`, `docs/port/boot_log.md`): no new stops. `traverse9.txt` now saves at the Clearing's save point
  (~75,230); `tools/input/traverse10.txt` (from it): the Hedge Maze past the Card Soldiers, an Inkling (02/15), the Bizarre Room's
  Large Body, the red liquid, the Doorknob ("Find the backdoor!") and a save there (~15,580); `tools/input/traverse11.txt`: System
  Sector A's three rooms to the bug baddies' fall and "Terminal open!" (~10,100; no save). Input scripts have no step limit and an
  `include` directive (`port/render/khr_script.c`, `script_test`); 64 dumped frames a run; `STG` lines carry the facing. Search
  tools checked in: `tools/khrun.py`, `fightsearch.py` (beam search over fight patterns), `sneak.py` (past patrolling guards),
  `walk.py` (over levels, jumps and ledge grabs), `flank.py` (a guarded enemy from behind). 345 play-test shots, the same in two
  layouts.
- Wonderland's end and Olympus Coliseum's turn battles (branch `wonderland2`, `docs/port/boot_log.md` stops 99-103): developer
  switches `KHR_CHEAT=god,strong` and a list of `KHR_TELEPORT` warps (`enemy` lands behind the nearest one), named in scripts by
  `# env` lines that `khrun.py` and `playtest.py` honour; with them `traverse11.txt` to `traverse17.txt` play System Sectors A and C,
  the Lotus Forest, the Tea Party and Rose Gardens, all 16 Inklings, the Queen's Castle, the Keyhole's shooter stages (ov059) with the
  Trickmaster, and Olympus's Layer 01 with seven turn battles (ov041, first run natively; no save yet). Not fair play-throughs: the
  paths they skip are listed in the boot log. Fixes: ov059's gauge thunk (register pass-through), MATH_QSort in C, ov041's state
  tables (functions as numbers), a wide shift, and the link's choice of overlay where no relocation says. The save bytes that changed with sound
  are the DS's (an event waits for its effects to end).
- The Avatar Sector (branch `avatar`, `docs/port/avatar_sector.md`): the title's Avatar Menu runs: Tag Mode with nobody near (balloon
  letters, scratch cards), the 100-floor sector, its rewards and saves. `avatar1.txt` to `avatar6.txt` play a letter and floors 1-6, 9, 10,
  95 and 100 (with cheats); a bot with warps cleared 98 of 100. New: `tools/savedit.py` (edits a copy of a save), `tools/floorbot.py`
  over live sessions (`KHR_LIVE`), stylus steps and `# savedit` lines in scripts, the real-time clock, a wireless manager that finds
  nobody, settings `tag_letters` and `player_name`. Not yet tried on the Vita.
- Checking builds (branch `sanitize`, `docs/port/sanitize.md`): the whole route under ASan and UBSan (the game's stacks and heaps
  covered), with two contents for uninitialised locals, and with every call recorded; `tools/sansweep.py` runs it and reports each site
  once, `tools/bisect_init.py` finds the unit behind an uninitialised read, `tools/romdis.py` shows the ROM's code. Fixed at the root and
  listed for upstream: 30 functions (results dropped by `void`, arguments not passed, two 64-bit arguments the ARM EABI places elsewhere:
  the random seed after a results screen, a message tag's frame time; one byte the ground mover left to the stack) and three redirect rules
  (variadic argument lists, a register base added to an integer: the record menu crashed; 8/16-bit results widened). The armhf build now
  plays `awakening`, `islands`, `traverse` and `traverse2` to the same saves as x86 (Tidus's battle no longer parts). x86 frames and saves
  unchanged (345 shots). Run the sanitizer sweep after new scripts or patches.
- Every room started one by one (branch `coverage`, `docs/port/coverage.md`, boot log stops 112-117): 88.1 % of the ROM's functions
  (92.0 % of its code bytes) have now run natively, 61.9 % before. New: `KHR_COVERAGE` with `tools/coverage.py` (functions entered, by
  one-shot breakpoints in the ordinary binary), `KHR_GOTO` and `tools/areasweep.py` (any room at any step of its story: 752 places, 731
  end well, 21 are states the game does not make), `KHR_CHEAT=clock`; nineteen play-test scripts (`reports1` ... `ending1`): the Debug Reports,
  the Theater, finish commands, Agrabah, Hollow Bastion with Donald and Goofy, Riku's data, Castle Oblivion, Olympus's lower layers,
  the ending. Not play-throughs. Fixes: "Title Screen" (the console's soft reset) hung for ever, a finish command and Sora's part in a party
  bound to the wrong overlay, five routines without native code. A timed-out search or play test now ends its game in the container.
  697 play-test shots, the same in
  two layouts with the same saves; the 515 older ones unchanged.
- The geometry engine on a thread of its own (branch `geometry-core`; `docs/port/vita.md` "The geometry engine on another core"): the game's words go through a queue, and a shadow of
  the matrices on the game's thread answers what the game reads back (`KHR_GEOMETRY_THREAD=0|1|check`). With it the DS's divider is no longer recomputed at each look. The game's core went from 71 to 42 % in the field and from 86 to 49 %
  in the heaviest fight measured, which 333 MHz did not hold before. 30 at 222 MHz should hold (a prediction): going below 333 is the owner's decision, and what it takes is written there.
- True 60, cheaper frames and power modes on the Vita (branch `vita-eff`; `docs/port/vita.md` "True 60, cheaper frames, power modes"): with the
  render thread no picture between two lists was ever drawn (the 3D moved at 30 while the counter said 60); fixed, and paid for by a helper thread
  on the third core that makes the 3D ready a VBlank ahead, NEON and fewer copies in the geometry engine (recorded streams replayed: `KHR_G3D_RECORD`,
  `g3d_replay`), programs without discard, short 2D compositions and BG layers redrawn only when what they show changed. Fields and the system
  sector's battle hold 59.8 with real motion at CPU 333 / GPU 111 (needed 444 / 222). Settings > Performance > Power: Auto, Performance, Balanced, Battery
  saver (30); FPS counter in a corner; the clocks the system grants an app (CPU 333 or 444 only); the owner's battery test
  (`tools/battery_test.py`). Fixed: an occasional crash as a field loads (a packed file id taken for a name). 515 play-test shots as main's.
- Mods (branch `mods`; `docs/mods.md` for players and makers, `docs/port/mods.md`): a `mods/` folder whose mods replace any file or packed
  entry, text as `key = text` lines, 3D textures as PNG up to 8x, 2D pictures, music, effects and streams (WAV, Ogg); a Mods page in the
  settings menu; `tools/mods.py` dumps, checks and packs; four examples in `examples/mods/`. Bad files are named in the log and the
  original is used. No mods: 697 shots unchanged. Not yet run on the Vita.
- Mods switched while the game runs (branch `mods-live`; `docs/port/mods.md` "Switching"): textures and sounds at once, text, pictures and files at a room, sets of files at a scene or by "Restart now".
- The oracle (branch `oracle`, `docs/port/oracle.md`): `tools/oracle.py` compares the port with an emulated DS (a GPL frontend over
  melonDS's core, outside this repository): `replay` has the DS draw the port's own frames, `follow` plays the scripts on the ROM, kept
  in step by the game's state, `sound` compares passages. Found: play is bit-exact outside fights that part, 12 of 29 scripts reach their
  end on the ROM, saves go both ways, the 2D is exact; four 3D drawing faults (two GL only) are listed there, not fixed yet.
  New: `KHR_DUMP_GX`, `KHR_TRACE_SYNC`, `KHR_FAST=2` (the DS's clock rate).
- The drawing bugs the oracle found (branch `render-fixes`; `docs/port/render.md` "Like the DS"): opaque texels of translucent textures, fronts
  over backs at equal depth, Sora's shadow on himself, the depth of twisted quads and stripes between two rows, each to be turned off with
  `KHR_3D_DS`; 427 of the 446 shots that changed are nearer to the DS. `tools/oracle.py redraw` draws the dumps again in half a minute. Quads lost their texture on
  NVIDIA's GL ES (16-bit floats): fixed. To measure on the Vita: `docs/port/vita.md` "To measure".
- Every fight to its end (branch `coverage2`, `docs/port/coverage.md` "Fights", "Blank screens"): `tools/fights.py` starts the 39 boss and
  forced fights at the story's step; each ends and the game goes on (with cheats and warps, in Hollow Bastion with the new `KHR_HIT`: not fair
  play). No game bug found: stalls and white or black screens came from `KHR_GOTO` entering a room at a step without its event, now
  explained place by place, and the area sweep no longer counts a paused or held Sora as ok: 634 of 752 places play on (`tools/roomscript.py` lists a room script, `tools/blankcheck.py` finds blank screens, `KHR_TELEPORT`'s `fight`).
  `olympus2` and `bastion2` corrected, `agrabah4`, `agrabah5`, `oblivion4` new: 737 play-test shots, the same in two layouts.
- The whole route on ARM (branch `arm-route`, `docs/port/arm.md` "The whole route"): `tools/playtest.py --arm` plays all 51 scripts on armhf beside x86:
  the same saves and the same 737 shots, after three fixes: enemies on the Vita never found their nearest companion (and drew other random
  numbers after it), a contact's order came from the stack, the turn battles' orbs flew another way on x86. `KHR_CALLLOG` with `sansweep.py part`
  finds the first call at which two builds part, `sansweep.py order` the calls GCC orders differently. The one-frame black flash as an event
  changes a pose is gone (`docs/port/render.md` "When a picture is drawn"): the 3D is drawn once the game has loaded that VBlank's textures.
- Olympus Coliseum to its end (branch `story`, `docs/port/boot_log.md`): `traverse18.txt` to `traverse23.txt` play on from Layer 01 without `KHR_GOTO`,
  a save after each: Layers 01 to 05, Cloud, Cerberus, Hades, the world's end, Agrabah to "Find Jasmine!" (cheats and warps inside rooms). No new stops.
- Agrabah to its end and Hollow Bastion to "Collect all the emblem pieces!" (branch `story2`, `docs/port/boot_log.md`): `traverse24.txt` to `traverse30.txt`,
  without `KHR_GOTO`, made with the new `tools/storybot.py` (a plan played over a live session, written as a script). No new stops; the green rooms are the ROM's.
- Sharper 3D (branch `upscale`; `docs/port/render.md` and `docs/port/vita.md` "Sharper 3D"): Display > 3D sharpness: Auto (by the power mode), Original, Sharp (twice the DS's
  size), Sharpest (the screen's own pixels); the 2D stays at its dots and is laid over it. On the Vita Sharp costs about what Original did and Sharpest holds a true 60 at 444 / 222 in
  the six scenes measured, so Performance has it. The battery test (`tools/battery_test.py`) takes any list of steps and ends each when its figure is good; the owner has still to run it.
  781 play-test shots unchanged at the original size.
- Hollow Bastion to Castle Oblivion's second room (branch `story3`, `docs/port/boot_log.md`): `traverse31.txt` to `traverse42.txt`, without `KHR_GOTO`:
  the emblem pieces, Pete, Riku, Riku's data, the Dragon, Sora's Heartless, the first card (cheats and warps inside rooms). Patched, for upstream: a door that opened
  or not by what the stack held, and a write past an array as Sora is pushed out of a box.
- Polish on the Vita (branch `polish`; `docs/port/vita.md` "More fights and rooms", "Loading a battle", "The first start"; `docs/port/layouts.md` "Widescreen"): the story's talk
  scenes have black bars in Widescreen (they are 2D; the blue was their backdrop colour); eight more fights and rooms hold 60 in Auto and Performance; a loading battle stops the
  picture for about two thirds of the time it did; a package built with the compiled shaders beside it (not in the repository) spares a first start 20 s (`tools/vita_shaders.py` after a change to a shader).
- The story to its end (branch `story4`, `docs/port/boot_log.md`): `traverse43.txt` to `traverse50.txt`, without `KHR_GOTO`: Castle Oblivion's other five
  rooms, Roxas, Namine, the ending, the credits, the clear save and a further visit of Traverse Town from it (cheats and warps inside rooms). No new stops:
  the whole story now runs from New Game to the clear save. Patched: a battle script command that read through a pointer made of the next command's bytes.
- Between the scenes (branch `side`, `docs/port/boot_log.md`): `matrix1.txt`, `shop1.txt`, `quest1.txt`, `score1.txt`, `gameover1.txt`: the three matrices with two cheats, the shop,
  a Questploration's quest to its reward, floor challenges, a Score Attack, Replay Episode, a game over. Fixed: skipping a talk in a field with START crashed. Olympus has no Score
  Attack in the ROM. Fair so far: New Game to Wonderland's Doorknob (`awakening.txt` to `traverse10.txt`).
- Random buttons (branch `side2`, `docs/port/boot_log.md`): `tools/mashbot.py` mashes over every save (START, menus, deck, touch at any moment) and reports crashes, hangs and blank screens; `deck1.txt`,
  `sector1.txt`, `score2.txt`, `pit1.txt`: every kind of command, a floor challenge won, an accessory, two Score Attacks. Fixed: a crash in Agrabah's Gauntlet when a fall and a door meet.
- Olympus's Layers 01 to 15 (branch `side3`, `docs/port/boot_log.md`): `olympus3.txt`, `olympus4.txt`, `quest2.txt`, `score3.txt`, `score4.txt`, `gauntlet1.txt`, `gauntlet2.txt`: Replay Episode
  to its end with the Rock Titan (the layers open only there, not in a Questploration: the ROM's script), Phil's first quest, the Score Attacks of Traverse Town and Wonderland, Agrabah's Gauntlet on foot
  without cheats. No port bug found.
- The whole route on the console (branch `vita-route`, `docs/port/vita.md` "The story on the console"): `tools/vita_playtest.py` plays the chain on the Vita: all 89 scripts leave Linux's save, byte for byte. On the real
  clock no underrun and no leak in 16 minutes. Fixed: a story movie kept a core at 96 %; Performance fell short on the Avatar Sector's floor of 99 Shadows (Sharp takes over there for a while).
- A film that stood still (branch `movie-freeze`; `docs/port/vita.md` "A film that stood still"): the ending's first film froze once on the console: the DS's own player counts past its empty
  queue after a stop and never decodes again; with it, a film's script that waited for captions after the film's end. Patched for every film; a sleep of the console no longer counts as the game's time; a film without a new picture for 5 s is reported in the log. The clear save is
  proven on the real clock. New: `KHR_STALL`, `KHR_SLEEP`, `KHR_JITTER`, `KHR_MOVIE_SLOW`.
- Wonderland played fairly (branch `fair`, `docs/port/boot_log.md`): `fair1.txt` to `fair6.txt`, from the save of `traverse10.txt` without cheats or warps, to the world's end and Olympus Coliseum's Vestibule,
  a save after each, made with the new `tools/fairbot.py` (walks with jumps, ladders and guards, fights, talks, system sectors; it only reads the game's state). No port bug found.
- Olympus Coliseum played fairly (branch `fair-olympus`, `docs/port/boot_log.md`): `fair7.txt` to `fair14.txt`: Layers 01 to 05, Cloud, Cerberus, Hades, then Agrabah: Jafar in the Alley and the first
  catch of Iago (no save after `fair13.txt`). `tools/fairbot.py` now fights turn battles by their prompts and breaks the blox that raise a room's bug level. No port bug found.
- The battery test and the owner's notes (branch `owner-notes`; `docs/port/vita.md` "Battery"): Auto 7.7 hours a charge, Sharp Auto 6.9, the savers 8.6 and 8.7 (field, ~75 % brightness); 222 MHz dropped by the owner (its
  PSVshell profile took the console down at the start). The settings menu draws six times faster and selects with the console's own button; the falling letters stand at the edges of the wide picture.
- The side content to its end (branch `side4`, `docs/port/boot_log.md`): `olympus5.txt` to `olympus9.txt`, `score5.txt`, `quest3.txt` to `quest16.txt`, `avatar7.txt` to `avatar10.txt`: Olympus's 30 layers with the
  Behemoth and the Ice Titan, the Score Attacks of Castle Oblivion and Hollow Bastion Part II, all 15 quests to their rewards (hidden backdoors, Riku's data replayed), the 13-floor sector with the Ultima Weapon, the
  Avatar Sector's floors 25 and 59, its clock challenges, a virus, a 91st letter. Cheats (new `KHR_CHEAT=sp`), warps and, for the quests, Scan chips put in a save; made with the new `tools/storyside.py`. No port bug found.
- Agrabah played fairly as far as the genie (branch `fair-agrabah`, `docs/port/boot_log.md`): `fair15.txt` to `fair20.txt`: the hunt for Iago, the Cave of Wonders' two system sectors, the Gauntlet, the lift, Jafar, the Keyhole and
  the genie's first stage; his second was not won (no save after `fair19.txt`). `fair21.txt` walks Hollow Bastion to the Waterway's first switches, from `traverse28.txt`'s cheated save. These run on the DS's clock (`KHR_FAST=2`). No port bug found.
- A player's README, one battery saver instead of two, and a start that says on the screen what is missing (branch `release`): the package installs and starts on the console without shaders beside it (18 s once).
- Shortcuts on the right stick (branch `hotkeys`; `docs/port/layouts.md` "Shortcuts"): swap screens (either screen alone over the picture in fields), next field view, minimap, fps counter, power mode, each
  direction to be set in Display > Shortcuts. The 3D's width now follows a change of the view at once, not at the next room. Not yet tried on the console.
- Controls and backups (branch `release`; `docs/port/layouts.md` "Shortcuts"): a Controls page (hot keys on the right stick, four more with Select held; what each button presses), the game at twice its speed,
  the last 8 saves kept and gone back to from Extras. Fixed: choosing "Right stick left" in the shortcuts' page read a missing text. An even 30 where a scene is too much for 60 (`docs/port/vita.md`).
- Menus as one screen (branch `onemenu`, `docs/port/one_screen_menus.md`): what every menu is made of, mockups of each (`tools/layers.py`, `tools/mockup.py`; the owner chose main menu A, shop B, title B). Built, and the
  default (`menus=one`; Side by side and Big and small stay): main menu, save point's menu, save and load, the three matrices, shop, config, tutorials, quests, worlds,
  rewards, title, the Avatar Menu, Tag Mode, the Avatar Sector's floors. The finished picture and the grounds are kept and only what changed is drawn again ("What they cost"). Still side by side: the Debug Reports, the Theater, the battle report.
  White marks over TIME on the console came from the sprites' shader (`docs/port/render.md`, `sprite_test`). Version 1.2 (branch `onemenu12`) has these menus without the Avatar Menu, Tag Mode and the Avatar Sector's floors.
- Toward 1.1 (branch `release`; `docs/port/layouts.md`): the player's cheats (Mods > Cheats), the HUD at the edges in Widescreen, a minimap that goes while people talk, R held to go through a talk, a hot key for the
  bottom screen's map and tree, a build with git and podman or docker alone (`tools/vita.sh`; Windows through WSL, not tried on a real one).
- Tag Mode over Wi-Fi (branch `tagwifi`; `docs/port/avatar_sector.md` "On air", "Over Wi-Fi"): two copies on the same local network meet in the game's own Tag Mode and swap avatar cards: the wireless manager
  (`runtime/khr_wm.c`) answers with what happens over UDP (`runtime/khr_air.c`, `host/net.h`). Setting `tag_wifi`, off in headless runs. `air_test` and `tools/tagtest.py` (two copies at once, losses, one that dies). A console and a PC met and saved each other's letter.
- Tag Mode over the internet (branch `tagserver`; `docs/tag_server.md` for hosts and players, `docs/port/avatar_sector.md` "Over the internet"): `server/khrevita_tag_server.py` (Python alone, one UDP port, a room password) keeps each
  player's latest card, and the game (`runtime/khr_post.c`, `khr_online.c`; off by default, Extras > Tag Mode online) makes ordinary meetings of them. `post_test`, `tools/tests/test_tag_server.py`, `tools/tagservertest.py`. Not yet tried on the console,
  nor over a real router.
- A friend's new note (branch `notes`; `docs/port/avatar_sector.md` "A new note"): a friend who has the letter gets a changed note on a balloon, once a day at most, over Wi-Fi or the server, and it goes into that letter
  (`runtime/khr_note.c`, four patches in ov015; no scratch card, no second floor). `note_test`, new trials in `tools/tagtest.py` and `tools/tagservertest.py` (also with 1.3.1's game and server). Version 1.3.2; the owner got a new note on the console, over the server.
- Lighter mod textures (branch `modspeed`; `docs/port/mods.md` "Light textures"): compressed, with smaller sizes, kept on the card; setting `mod_textures`. On the Vita a pack of 72 textures shows whole at the cost of no mods (`docs/port/vita.md`).
- Many polygons (branch `hipoly`; `docs/port/vita.md` "Many polygons: to measure"): the CPU's work for each polygon and vertex of the 3D is a fifth to a quarter less, counted under qemu, no picture changed. Not yet measured on the Vita.
- The right stick as the camera, and photo mode (branch `stickcam`; `docs/port/layouts.md`): Controls > Right stick: Camera (off by default) turns the game's own camera by the stick's amount, the hot keys then
  need Select (its four on the D-pad); Extras > Photo mode or a hot key: the game stands still and a free camera looks round its last 3D list (`render/khr_photo.c`). `tools/mashbot.py --sticks`. Not yet tried on the console.
- Next: the owner's own play-through on the console; whether to offer a ready package. Fair play from the genie's second stage (`fair20.txt`) and Hollow Bastion's Waterway (`fair21.txt`) on.
  Send the decomp fixes in `docs/tech_debt.md` to the
  fork (the stage table's and sine table's bogus relocations, the EU InitResultsScene as a US unit, the MTX_Transpose43To33 name,
  the OpenFieldSubScreenLayer overlay name among them).
  The Avatar Sector: a menu item for `tag_letters`, the unchecked parts listed in its document.
  Also: overlay `.sinit`; sound on the device: listen to movie audio and sync.
  Vita: the battery test in a fight (`--scene fight`), dimming and sleep after five idle minutes; a boss scene's load.

## Hard rules
- **Never commit, copy out or upload game data.** The ROM, anything extracted from
  it, saves, screenshots and dumps stay outside the repository or in gitignored
  paths. Generated docs that quote game data go in `docs/generated/` (gitignored).
- **No attribution trailers.** Never add `Co-Authored-By`, `Signed-off-by` or
  "Generated with" lines to commits, pull requests or docs. This overrides any
  tool default.
- Commit messages: one plain sentence saying what changed, one logical change per
  commit.
- Game code comes from the decomp submodule. Do not copy it into this repository
  and edit it; port changes are named build-time patches, and real decomp fixes go
  to the fork and upstream as pull requests (ask the user before opening any).
- Code taken from khdays-port (MIT) keeps a source note (path and commit) at the
  top of the file and a row in `THIRD_PARTY.md`.
- Keep the design Vita-ready: 32-bit, SDL2, GL ES 2 class drawing, no
  64-bit-only or desktop-GPU-only code.
- Never delete or overwrite something without looking at it first.

## Layout
- `external/kh-recoded-decomp/`: decomp submodule (the user's fork).
- `tools/`: build generation and helper scripts. `port/`: the runtime (hal,
  runtime, gpu, render, sound, mods, host/sdl2, host/linux, host/arm, host/vita). `layouts/`:
  one-screen layout files.
- `server/`: Tag Mode's server, for a player to run.
- `docs/`: `port/` (build, memory model, boot log, hooks), `tech_debt.md`,
  `future_features.md`, `references.md`, `superpowers/` (design and plans).

## Docs to keep current
`docs/tech_debt.md`, `docs/references.md`, `docs/port/boot_log.md` once booting
starts, and the Status section above.
