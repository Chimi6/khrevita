# Tech debt

Shortcuts taken and things left open, newest first.

- Decomp note for the fork (ov041 `StageStateFinish_020c07cc`, port patch): `totals` is uninitialised for fighters not in the battle, in the ROM too; the 0 the port
  puts there changes the ROM's bytes, so it stays a port patch.

- Mods (branch mods, `docs/port/mods.md`):
  - Never run on the Vita: the start's time with many files, a PNG's decoding beside the game, long sounds from the card.
  - 2D pictures stay at the DS's size and are tile sheets as they lie in the file; higher resolutions would need the GPU 2D to look tiles up
    (khdays-port's `tiles2d.c`), and whole screens would need the dump to put the tiles together.
  - What a model, map or script holds past its header is not checked: a wrong one can stop the game.
  - Textures the game makes while it runs (13 of 519 seen in the play tests) are not in the dump; `KHR_TEX_DUMP` has them.
  - Text lengths are limited by rules that held in the play tests (`docs/port/mods.md` "Text"); each message's own buffer and box are not looked up.
  - Letters outside ASCII in a mod's name show as "?" on the Mods page (the menu's font).

- The decomp submodule is on `us-port-fixes` (153233a04, `docs/PORT_FIXES_US.md` there): the port's own corrections now live in the decomp, which
  still builds the ROM byte for byte. 72 patches and 6 gap fills removed; entries below that say "to send to the fork" for these are done in the fork, not upstream. Still patches here, as they
  change the ROM's bytes: shifts of 32 or more, `MoveActorAndSnapToGround_02037870`, `UpdatePanelEditInput_0206d2e8`'s out-parameter (not looked at there yet).
  106 `PXI_Init` names in the decomp are not reviewed. The redirect pass reads `external/kh-recoded-decomp/include` whatever `KHR_DECOMP` says.

- The geometry engine on its own thread (branch `geometry-core`, `docs/port/vita.md` "The geometry engine on another core"):
  - The GPU is the next limit on the Vita: large fights (Lotus Forest, three-fighter turn battles) take 9-11 ms a picture at 222 MHz and some
    50 at 111, so they cannot use a low GPU clock. Not profiled there.
  - Single game frames of 60-100 ms in fights at any clock; the card's reads are suspected, not looked into.
  - Battery saver still records each polygon before clipping, which only the in-between pictures need.
  - `khr_g3d_set_widen` does not go through the queue; only tests call it.
  - `band_ys` (`khr_gl3d.c`) is shared by the helper and the drawing's own builds; it is used only with `KHR_BAND=1`.
  - A CPU below 333 MHz is the owner's decision (what it takes is in the same section); its figures there are predictions.

- The route on ARM (branch arm-route, `docs/port/arm.md` "The whole route"): port patches where the C leaves open what the ROM does, for the fork to look at:
  `FindNearestCommandEntry_02096a04` (`best` unset: the caller's r5 in the ROM), `ResolveCollisionTreeContacts_01ffb4f8` (a contact's `time` after a static test: the
  stack's, in the ROM too), `SetStageOrbPhase_020cdfe4` (two random numbers in one argument list: the ROM draws the yaw first).
  `func_02014008` is a hook of the port's (when the textures of a VBlank are loaded). `ChooseEntryMainTarget_020c3ae8` leaves `target` unset for an action of kind 2 by
  an entry not of kind 0x17: the ROM's own, not met on the route, not patched.

- Coverage (branch coverage, decomp us-abi2 6ef5a07b5, `docs/port/coverage.md`, boot log stops 112-117):
  - Decomp fixes to send to the fork and upstream, each a port patch: `src/ov021/data/Rodata_ov021_020b4ff4.c` (0x020d8549 is
    ov066's `CreateOv066SceneObject`, not ov061's bytes), `src/ov051/data/Rodata_ov051_020c73d0.c` (0x020d21e0 is
    `func_ov054_020d21e0`), `src/ov001/unclassified_helpers/func_ov001_02062bf4.c` (0x020baadc is ov029's
    `InstallOv029SceneHandlers`). US units for `func_ov077_020c5c1c`, `func_02016cac` and `func_02017a58` from the EU sources (their
    inline CLZ keeps two from compiling natively).
  - The 2D of a picture is that of the frame before the VBlank, the 3D beside it the list that VBlank shows: by the DS's order of
    things the 2D of after the VBlank belongs to that list, so ours should be a frame late against the 3D. Not checked on the oracle, never
    seen as a fault; moving it moves every dumped picture's 2D by a frame.
  - The Vita's `khr_host_restart` (`port/host/vita/main.c`: `sceAppMgrLoadExec`, for "Title Screen" and the mods' "Restart now") has
    not been tried on the device.
  - `KHR_GOTO` and the sweeps make states the story does not; the 21 places that stop are listed in `docs/port/coverage.md`.
  - `finish1.txt` to `finish4.txt` and the room scripts are random fights, not recordings of a route: after a change that moves a
    fight only their pictures change.

- Found by random buttons (branch side2), a named port patch: `GetMenuItemWorldMarker_02067fa4` uses the marker without a check, as the ROM does; a door
  touched during an event's fade to another room leaves a number that room has no marker for (boot log, 2026-12-22).
- Found on the story's way to Castle Oblivion (branch story3), named port patches: `UpdateTriggerWallContact_0206ce78` reads `facing.y`, which nothing
  sets (the ROM neither); `ResolveContactPushOut_020382b0`'s `history` is written up to index 5 and declared as 4.
- `ScriptOp_ApplyStageEventOutsideModeSeven_020b2550` (battle script command 77) resolves four operands where the command has two, and drops the last three
  values (the ROM too: a game bug, not a decomp one); patched here, since a stray reference makes it read through a made-up pointer.
- The checking builds' findings (branch sanitize, decomp us-abi2 6ef5a07b5, `docs/port/sanitize.md`): decomp fixes to send to the fork and
  upstream, each a named port patch whose first line has the ROM evidence (`tools/romdis.py` prints the code):
  - Results the C drops (the ROM leaves them in r0, a caller uses them through a table or a forwarder): `func_0200cc40`, `func_0200cd70`
    (ROM archive open procedures), `func_0202178c` (stream read), `DispatchCommandHandler_020ad508` (cue factory),
    `ScriptCmd_BindActorTarget_0208ddc8`, `ScriptCmd_ResetAndDispatch_020bdcc8`, `ScriptCmd_ResetAndDispatch_020be53c` (script commands),
    `TestCapsuleAgainstCylinder_02040548`, `TestCylinderAgainstSegment_0203b5d4`, `func_02041064` (shape tests), `func_ov025_020b6310`
    (party size), `_fp_init_02029570` (returns its argument) and the twelve session init handlers (`func_ov022_020a77f0`,
    `func_ov028_020bafc8`, `func_ov029_020ba9b0`, `func_ov033_020ba8d4`, `func_ov036_020bc384`, `func_ov037_020bab78`, `func_ov038_020ba5fc`,
    `MobiClip_SrcOpen` in overlays 30, 31, 32, 34 and 35). The fork's `abi_scan.py` does not follow indirect calls.
  - Arguments the C drops: `func_ov059_020cbe80` (the gauge's owner, r1), `func_ov040_020bda6c` (the entry, r0) and
    `NNS_SndPlayerPause_0202a280`, which is the engine heap's resize under a wrong name (heap, block, size).
  - 64-bit arguments declared as words on one side: `CloseResultsSession_020bae34` (the random seed), `func_ov027_020b7828` (a tag's frame time).
  - Uninitialised: `MoveActorAndSnapToGround_02037870`'s first query leaves the byte at +0x3e unset; the ROM does too. The port sets the 0 the
    second query sets. What the DS's stack holds there was not measured (it needs an emulator). Up to `traverse11.txt` the 0 changes nothing on
    x86; after the merge with main it changes 12 of 515 shots (`avatar4` 8,300, `traverse14` 5,970, ten of `traverse16` from 42,000: the shooter
    stage plays a little differently, all scripts still end). A 13th, `traverse12` 7,750 (341 pixels of floor shading), has another cause, not traced.
  - An out-parameter too narrow: `UpdatePanelEditInput_0206d2e8`'s `messageResult` is s16, the handlers store a word (found on `avatar1.txt`).
  - Not patched, wrong declarations only: `audio_flush_reserved_commands_0200f080`'s ring has 9 slots, `MapLayout.groupCells` is [12][16].
  - Port debt: arguments narrower than the caller declares them (`sansweep.py prototypes --narrow`, ~500 sites): ARM callees trust the
    whole register as the ROM's do, x86 ones cut it. No value out of range is known; one would play differently on the PC only.

- The Avatar Sector (branch avatar, decomp us-abi2 6ef5a07b5, `docs/port/avatar_sector.md`):
  - Decomp fixes to send to the fork and upstream: US units for `func_ov015_02075034` and `func_ov015_02073e1c` from the EU sources
    (same addresses and relocations; gap fills in `port/gapfill.json`); address suffixes on the data globals that lack them (ov002
    `gMenuStateTable`, `gMenuStateCallbackTail`, `gMenuIntroUpdateCallback`, `gMenuCursorNextPoint`, `gMenuCursorState`; one each in
    ov004, ov014, ov104).
  - Misleading decomp names met: `LayoutEntry` in `SetupStageParams_020bdf10.c` is a floor challenge (number, rule), not a layout, and
    `layoutIndex`/`variant` are the letter's challenge and floor code.
  - Headless runs have no real-time clock unless `KHR_RTC` is set, to keep the older saves byte for byte; on the DS every save
    carries the date. Turning it on for all is one line in `khr_rtc.c` once those saves may change.
  - `avatar2.txt` to `avatar6.txt` are long recordings of a bot's holds: after a change that moves a fight they must be made again.
  - Tag Mode over Wi-Fi (branch tagwifi, "Over Wi-Fi" there): `host/vita/net.c` compiles and has never run; two machines on a real
    Wi-Fi and three copies in the game were not tried. A copy that finds no network as the wireless starts reports it once in the log.

- Wonderland's end and Olympus Coliseum (branch wonderland2, decomp us-abi2 6ef5a07b5, `docs/port/boot_log.md` stops 99-103):
  - Decomp fixes to send to the fork and upstream: `src/ov059/constant_variants/func_ov059_020cbe80.c` drops the second argument of
    `GaugePanel_Update_020cfd1c` (the actor, `data_ov001_020cffa4`; in r1 in the ROM); `src/ov041/data/Data_ov041_020cf8c0.c` and
    `Data_ov041_020cf958.c` write 53 functions as numbers, and `config/.../ov041/relocs.txt` lacks those entries and some literals'
    (the one in `UpdateStageShadowActor_020c23cc`); ov035's calls to 0x020bd15c and 0x020bd284 are `module:none` and are ov041's.
    Port patches in `port/patches/ov059/` and `ov041/`.
  - `src/ov001/shared_engine/GetRouteWaypointPlacement_0209661c.c` shifts by an index of 32 or more (port patch in `port/patches/ov001/`);
    `HitTestRoutePoints_02096234.c` has the same test, by a count of real points that never trapped: not patched.
  - The link's 79 `problems` were the port's own GL names, not guesses; the references whose relocation names several overlays are
    listed as `ambiguous` in `build/linux/link/link_report.json` and have all been read (branch coverage).
  - `traverse11.txt` to `traverse17.txt` use cheats and warps, so the paths they skip are untested (list in the boot log).

- The Keyhole's stages, the Guard Armor and Wonderland (branch keyhole, decomp us-abi2 6ef5a07b5, `docs/port/boot_log.md` stop 98):
  - Decomp fix to send to the fork and upstream (wrong overlay in a name): `src/ov001/overlay_handling/OpenFieldSubScreenLayer_02071d6c.c`
    names the ov045 layer descriptor `data_020c0800`; the relocation is ambiguous (overlays 34 and 45) and a native link takes ov034's
    word (a NULL constructor after the Guard Armor). Its siblings (`OpenResultScreen_02071aac`, `ReopenFieldScoreScreen_02071be4`,
    `OpenOverlayWidgets_02071cd4`) name `data_ov045_020c0800`. Port patch in `port/patches/ov001/`. Worth a scan: other data names
    with no overlay for a relocation the DS marks `overlays(...)` (the ones checked here, in ov046 and ov081, are their own overlay's).
  - Port debt: input scripts hold at most 512 steps (`SCRIPT_MAX` in `port/render/khr_display.c`, left alone while the Vita work owns
    that file); `traverse9.txt` uses ~240 by searching periodic patterns per leg. Raising it (or an include) would let searches keep
    finer patterns.
  - Port debt: `traverse9.txt` ends with no save (none offered from the Keyhole to Wonderland's Clearing), so the next script needs
    it extended to Wonderland's first save point; its fights (the Guard Armor at 7 HP at the lowest) hold only while the game plays
    as it did when they were found.
  - Debug hooks (not fixes): `port/patches/ov021/ApplyHitToTarget_020ac33c.patch`, `port/patches/ov052/ApplyIncomingHit_020ce2e8.patch`
    (`KHR_TRACE_HITS`).
- Sound (branch sound, `docs/port/sound.md`):
  - The mixer takes ~24 % of the Vita's third core in a battle (~90 cycles a channel sample); NEON over the block or
    fixed point would cut it. Channels are read linearly between samples there (cubic on Linux).
  - Not modelled: the capture units, SOUNDCNT's output selectors (channels 1 and 3 routed apart), READ_DRIVER_INFO (each
    logged once if the game ever uses it); the voices past sixteen khdays-port can add are left off.
  - The fast clock counts bus cycles at twice the VBlank rate's (`CYCLES_PER_VBLANK`), so headless sound (WAVs) runs at
    half the frames' speed; the play tests' frames depend on it, so it stays (`KHR_FAST=2` gives the DS's rate, on which
    the scripts from `first_battle.txt` on need walking again).
- Differences from an emulated DS (`docs/port/oracle.md` "Results"): opaque texels of translucent textures drawn as translucent in
  GL, equal depth over a back face, vertices not cut to whole pixels, thin parts under their neighbours in GL.
  - The volume categories rest on this ROM's sound archive player numbers and on NitroSystem's sequence player layout
    (`data_0205d8b8`, `data_0205dcf8`).

- The pair blox floor, Louie and the Keyhole (branch traverse9, decomp us-abi 8e842b87d, `docs/port/boot_log.md` stop 97):
  - Done in the fork (`us-abi2`, 6ef5a07b5): the two chain walks that called `func_ov001_0208635c(pool, index)` with the pool
    alone (`func_ov017_020a51c8`, which froze the game entering the Keyhole, and `func_ov020_020a2878`) and
    `func_ov001_020691d4`'s `ReleaseTaskNode_02069030(node)`; the port patches for the first two are gone (branch keyhole).
  - Port debt: the fight and side-scroller legs of `traverse8.txt` and `traverse9.txt` are patterns from a random search
    (`build/`-local harnesses, not checked in); they hold only while the fights go as they did when found.

- The stair lane's backdoor and its sector's first floor (branch traverse8, decomp us-abi 8e842b87d, `docs/port/boot_log.md`
  stop 96):
  - Decomp fix to send to the fork and upstream: `MoveFieldObjectWithCollision_020a34fc` (ov016) keeps the sweep's delta and
    swept box in locals (`sweepDelta`, `swept`) apart from the 0x20-byte `CollisionShape`, but `SweepWorldCollision_020364a0`
    reads them from the shape (+0x20 delta, +0x2c box), as `SweepActorMove_02097dc8`'s `SweptShape` has them. mwcc's stack
    layout puts the locals right after the shape, so the ROM matches; any other compiler sweeps garbage. The C should use one
    struct (port patch `ov016/MoveFieldObjectWithCollision_020a34fc`). Worth a search for other units that build a box or
    sphere shape and a swept box in separate locals.
  - Port debt: `camera_commit_projection_0202a814` carries a debug hook (`KHR_FREECAM`) as a port patch; it costs one call
    a frame when unset.

- The Third District and the new backdoor (branch traverse6, decomp us-abi 8e842b87d, `docs/port/boot_log.md` stop 95):
  - Decomp fixes to send to the fork and upstream:
    - Bogus relocations in ov034's stage table (`data_ov034_020bf970`, StageEntry 0x28 bytes, typed as a 2-byte string
      ","): `Data_ov034_020bf972` and `Data_ov034_020bfc80` name byte data (03 03 0a 02, 04 04 0a 02, 03 03 08 02, 05 06 08
      02) as `data_ov001_020a0303`, `data_ov001_020a0404`, `data_ov015_02080303`, `data_ov015_02080605`; `relocs.txt` has the
      same false entries (0x020bfb6c, 0x020bfcfc, 0x020bfedc, 0x020c001c, 0x020c010c, ...), so `datarelocs` cannot catch
      them. The data units should hold the words, and the table should be one StageEntry array.
    - `FillRandomEmptySlots_020b6188`: `1 << -1` when the fill outruns the free kinds; the DS gives 0. A guard keeps the
      C defined.
    - `WritePackedBits_0202d560`: `value >> bitCount` with bitCount 32 or more (fields wider than a word); the DS shifts
      by the low byte and gives 0 from 32 on.
    - `PXI_Init_020b72dc` (ov024) is no PXI routine: it hands the results params to `RerollBoardSlots_020b5f0c` (through
      the name `PXI_InitFifo`).
  - Port debt:
    - Variable shifts by 32 or more (or negative) differ between ARM and x86 and are undefined in C. Only the paths the play
      tests reach were checked (a `-fsanitize=shift-exponent -fsanitize-trap=shift-exponent` build of the chain to
      `traverse7.txt`); other code may still do it. Worth a run of that build after each new script.
    - The data-unit scan for bogus pointers by address pattern (unaligned targets) found nothing else; aligned false
      relocations (a byte quadruple that happens to be 4-aligned) would not show that way.
    - `traverse6.txt` wins the second wave by circling; like the other fight scripts it holds only while the fight goes as
      it did when written. A Red Nocturne wave is lost by any pattern that stands still.

- The Vita spike and the armhf build under qemu (branch vita-spike, `docs/port/vita.md`, `docs/port/arm.md`):
  - Decomp fixes to send to the fork and upstream (port patches until then):
    - `src/arm9/math/NewtonSolveFloat_0204c0e0.c`, `PowThenAddFloat_02049e30.c`,
      `PowDerivativeTimesN_02049e6c.c`: the solver is declared `(float, float, float, ...)` but called
      with `(float, int n, float, ...)` by `NthRootFloat_0204a03c`, and the callbacks are written on
      soft-float words (u32 arguments, no return). Only the DS's soft-float ABI makes them agree.
    - `src/ov075/unclassified_helpers/DrawRotatedImageQuad_020cdbc0.c`: `value` assigned in one argument
      and read in the next (unsequenced; x86 GCC read it first). Assign it before the call.
  - The five bit-31 tests patched under qemu (shared records, ov027 file loads) and the four before
    rely on `khr_is_file_id`'s guess on the Vita (a pointer into host memory at a whole printable
    string is a name). A packed id pointing at such a string would be misread; checking the decoded
    container against the open containers would be exact.
  - Open (`docs/port/arm.md`): a text-window cursor's animation frame differs between x86 and armhf
    from frame 34,767 of `awakening.txt`; `islands.txt` parts in Tidus's battle at 34,166 (an actor
    flag, bit 16). Causes not found.
  - Float/int calling-convention mismatches through function pointers are not covered by the scan
    that found the Newton solver's (declarations against definitions only).
  - The 64-bit alignment rule rewrites `long long`/`double` in struct bodies by regular expression;
    a macro that expands to `long long` inside a struct would escape it (the DWARF comparison in
    `docs/port/vita.md` found none). The port's own copies of game structs are not rewritten: the
    OSAlarm one had a plain u64 (fixed, with a static assertion); write such copies with `khr_u64_a4`.
  - Vita stacks: no MMU guard, so an overrun is detected after the fact (red zones, guard, checks at
    each switch and VBlank); runs on the device since 2026-12-21.
  - Vita bring-up aids left in: `KHR_WATCHDOG` (default on, 30 s), the system-call probe before the
    game, the staged start-up (`stage.txt`), the sceIo crumbs (a synced write per start-up step),
    `KHR_SHADER_CHECK`; `host/vita/compat/` stubs `backtrace` and `dladdr` (diagnostics print nothing).
  - Vita: why the earlier builds took the whole system down was not proven; the explicit vitaGL budget
    stopped it (`docs/port/vita.md`, Memory). The budget's sizes are guesses with plenty of room.
  - Vita: the 2D is composed in software at ~100-115 ms per frame (6.5 fps at the title); GPU
    composition is needed for 60 fps. The real-clock boot stayed white in one run (fast clock fine).
  - Vita: the 3D fragment shader avoids branches on uniforms because of a SceShaccCg internal error;
    keep new shaders branch-free on the Vita or check them with `KHR_SHADER_CHECK=file` first. The
    `v_depth` scalar varying costs p-buffer space (compiler warning).
  - Vita: the memory report's image size is wrong (`__executable_start` is not relocated).
  - x86 now builds with SSE arithmetic (`-msse2 -mfpmath=sse`): x86 frames differ from earlier builds
    by a few 3D pixels, and the Stat Matrix dial is drawn at its right angle (the patch above).
    Against main's build (bae137f), this branch's x86 build gives the same saves and the same frames
    to `awakening.txt`'s end and `islands.txt`'s 51,000 but for those pixels; from 54,000 (the Darkside)
    to 87,000 the fight plays differently (SSE floats and the Newton solver's now-real roots in the
    collision code), and the script still reaches Traverse Town (89,500: 158 pixels apart). Scripts
    walked on main may need a re-check once this branch is merged. (Merged on branch `unify`: only
    `traverse3.txt`'s blox tower fight needed a re-walk, `docs/port/boot_log.md`.)

- Traverse Town (branch traverse, decomp us-abi 8e842b87d, `docs/port/boot_log.md` stop 94):
  - Decomp fixes to send to the fork and upstream:
    - `MTX_Copy43To33_01ff913c` (ITCM, original assembly) is NitroSDK's `MTX_Transpose43To33`: it stores
      the 3x3 part transposed (`stmia {r2, r5, r8}` ...). The name made the port's HAL C a plain copy;
      its callers (`Camera_UpdateViewAxes_020c0c34`, `IsShapeInViewBounds_0203eab0`,
      `IsPointInViewBounds_0203ec44`) take the camera's axes from the view matrix through it. A rename
      (and a C body for the asm stub) would keep the next port from the same mistake.
    - `TryTriggerActorEvent_0209256c` is the stage actors' slot callback (it draws the enemy through
      `func_ov001_02093eec`, `UpdateStageEventTracking`), and `ActorSlot.cullBox` in
      `UpdateActorSlotsAndBillboards_02035dd0` is a collision shape (`{data, bounds[6], kind}`), not a box.
  - Port debt:
    - The HAL's hand-written matrix routines (`port/hal/gx_mtx.c`) were checked against their assembly
      once more after this (the copies, identities and rotations match); the rest of `port/hal/` was
      not re-audited.
    - `traverse.txt` beats the Large Body waves by circling (LEFT then UP, 20 frames each, every 40) while
      attacking; it survives where A alone, jumps or Quick Blitz did not, but its walking legs still start
      from where fights leave Sora. `islands.txt` now walks into walls before legs where it can (the
      bridge, the sector's corner), so a fight ending elsewhere matters less.

- Destiny Islands to Traverse Town (branch islands2, decomp us-abi 8e842b87d, `docs/port/boot_log.md`
  stops 92-93):
  - Decomp fixes to send to the fork and upstream:
    - `func_ov034_020ba3e0` (1,972 bytes, the largest unmatched US function) is the System Sector
      results scene's init; EU has it in C as `eu/src/overlays/ov034/calls/InitResultsScene.c` (same size,
      its 40 relocations pair one to one with the US ones, EU ov034 addresses 0x20 higher). A US unit
      from it (with the two BSS pointer slots as the US `data_ov034_020c0f80[0..1]`) would close the gap.
    - Misleading names around it: `MobiClip_SrcOpen_020bddf0` (ov034) is the results scene's class
      instantiation (`InstantiateClass(&data_020be934)`), not MobiClip; `ScriptOp_StartFieldMotion_02064f08`
      creates a range trigger (`CreateFieldTaskNode_02069274` type 0: id, room, place, shape, extent, value)
      and `ScriptOp_StartFieldTimer_02065178` binds an event script to it
      (`SetupEventTriggerNode_02069370`, which callers declare as `func_ov001_02069370(id, repeat, unused,
      paused, silent, target)`: the arguments are (id, isSecondary, type, kind, initialDoneBit, params));
      `func_ov001_020645dc` is defined as `(void *dest)` around `MI_CpuFill8_0206459c(dest, 1, 1)` but is
      the session bit setter `WriteSessionPackedBits_0206459c(bit, 1, 1)` every caller uses.
    - No new table words named as symbols: `python3 -m tools.gen datarelocs` checks every data unit's
      pointer (all types, 2,092) against the DS relocation table; none is left besides the register table
      `data_020530d4` (fixed I/O addresses are never relocated).
  - Port debt:
    - The redirect keeps a register-looking word in a data unit's brace initialiser as a number unless the
      whole list is register addresses (or 0): four copies of NNS G2D's BG size table (`data_02053034`,
      `data_0205301c`, `data_0205557c`, `data_02055594`, word 0x04000002 = halfwords 2 and 0x400) had become
      host addresses. A mixed table of real registers and numbers would need a named exception.
    - The gap fill needs patches on an EU source (`port/patches/ov034/InitResultsScene.patch`: the two
      BSS slots as declarations); `tools/gen/patches.py` now takes `eu/` targets.
    - The ov034 gap fill is redirected as module arm9 (`cmake._module_of` maps `eu/` sources to arm9); it
      has no fixed addresses, but a gap fill that did would get arm9's symbols.
    - `islands.txt` wins the floor-2 sector fight and the Darkside by mashing A at fixed frames (the last
      Darkside phase restarts twice before it is won): it is deterministic, not robust to timing changes.
      (Since stop 94 it also jumps every 48 frames in the Darkside fight.)
    - Unverified look: the Storm-tossed Island's opening shot (~48,500) shows green block "glitch" shapes
      over the red sky; likely the game's data-glitch effect, not compared with hardware.

- Layout independence and Destiny Islands (branch islands, decomp us-abi 8e842b87d, `docs/port/boot_log.md`
  stops 89-91):
  - Decomp fixes to send to the fork and upstream (port patches until then):
    - Table words named as symbols because they look like addresses (the sine table and byte tables):
      `src/arm9/data/Rodata_arm9_02053468.c` (`data_ov015_02080202` in `data_0205356c`, the sine table:
      the s16 pair 0x0202 0x0208), `src/arm9/data/Rodata_arm9_02053b2c.c` (`data_ov015_0208020e`),
      `src/ov002/data/Rodata_ov002_0206af0c.c` (`data_ov015_02080000`, `data_0206005a`),
      `src/ov034/data/Data_ov034_020be960.c` (`data_ov001_020a0101`), `src/ov034/data/Data_ov034_020c054c.c`
      (`data_ov001_020a0303`, `_020a0404`, `data_ov015_02080404`, `_02080606`; 0x020a0303 is also the bogus
      dsd symbol of stop 78). Each should be the literal word; the bogus dsd labels could go. Matching
      builds do not see it (the label's address is the word). Patches under `port/patches/`.
    - The sine table (0x0205356c-0x0205556c, 4096 s16) is split over eight data units typed as `u32` or
      `void *` arrays; one `const s16 [4096]` unit (with the name `gSinFx12Table`, already an alias) would
      stop tools reading its pairs as addresses.
    - `NNSi_G3dAnmBlendJnt_01ffda04`: when a blended animation has no data for a node
      (`HandleJointAnimationStreamCommand` returns flag 7 early), `r.scaleEx0`/`scaleEx1` are never set and
      the blend adds stack garbage into `pResult` (the result's flag then says not to use them, so it does
      not show; it made arena comparisons noisy). The SDK does the same.
  - Port debt:
    - The redirect now leaves every `(void *)0x...` element of a data unit's brace initialiser as a
      number. No data unit holds a real hardware address in that form today; one that did would need a
      named exception. Function code keeps the rule.
    - Other words the decomp may have turned into symbols in tables not yet reached: found by a scan of
      `(void *)` tables (8 files, 5 bogus); `u32` tables with `(u32)symbol` words were not scanned
      (done on branch islands2: `tools.gen datarelocs`, none left).
    - `KHR_TRACE_PLAYER`'s camera direction and `KHR_TRACE_ACTORS` read structures through offsets from
      the decomp (g_manager_020a049c + 0x7c/+8, slot + 0xbc; g_cameraManager_020c34e0 + 0x14/+0x20; the
      actor registry + 0x20, node + 0xa8): debug only, outside a field they print nothing.
    - Input scripts are positional and break when a fix changes the game's outcome (a battle that ends
      elsewhere): `awakening.txt`'s save point walk was redone twice on this branch. Scripts could
      check a position (`KHR_TRACE_PLAYER`) and report where they lost the way.
    - Touch input is still not modelled; no screen so far needed it.
  - Fixed here: the Stat Matrix's black CPU (highlight shading, stop 90).

- The Station of Awakening to Destiny Islands (branch awakening, decomp us-abi 8e842b87d,
  `docs/port/boot_log.md` stops 81-88):
  - Decomp fixes to send to the fork and upstream (port patches or link rules until then):
    - `src/ov039/data/Data_ov039_020be930.c` and `Data_ov039_020be8d0.c`: the main menu's sub-screen
      tables pair an overlay id (in `data_ov039_020be92c`/`020be8cc`, the word before) with that
      overlay's descriptor, but name the descriptors in ov034, ov036, ov085, ov086 or ov095 at the same
      address; each should be `data_ov<id>_<address>` (ov073-ov103, all defined). Patches
      `ov039/Data_ov039_020be930.patch`, `Data_ov039_020be8d0.patch`.
    - `src/arm9/random_number_generation/InitRandomFromEntropy_02029ad8.c`: `seed32` and `seed64` are
      read before any store (the original folds whatever the registers held). Undefined in C;
      natively the seed changed with ASLR. Initialise both (to 0: `arm9/InitRandomFromEntropy_02029ad8.patch`).
    - Calls named for an overlay that is not the one the call reaches (the link now follows the DS
      relocation and overlay overlap, `docs/port/link.md`): ov073, ov075, ov082 and ov085 call
      `func_ov034_020bde84` (ov034's name) for ov039's `InitScrollListWidgets_020bde84`, ov085
      `SetupStageParams_020bdf10` for ov039's `SetupScrollList_020bdf10`; ov073 calls
      `StartCurrentAreaEvents_020bc55c` (ov040) for ov039's `LoadSlotSubBgImage_020bc55c`; ov076 and
      ov082 name ov036's `ScriptCmd_ResetScreenLayer_020be0c4` for ov039's
      `UpdateScrollListInput_020be0c4`; ov085 names `func_ov036_020bc414` for ov039's
      `LoadSlotBgCharacters_020bc414`; ov099 names `func_ov091_020c1760` for its own `SetViewerMode`;
      ov091 names `data_ov036_020c373c` for its own data; ov075's units name ov076's data and
      functions throughout (`func_ov075_020cfbfc`, `func_ov075_020d0014`: `data_ov076_020d1708`,
      `func_ov076_020cee84`, ...), where ov075 has the same objects at the same addresses. Each
      should name the overlay the relocation gives.
    - US `qsort` (0x02021c94) has no C unit; the EU unit (`eu/libs/msl/c/calls/qsort.c`, EU 0x02021ca8)
      is the same routine (gap fill here).
    - `func_0200ded0` (MATHi_SHA1ProcessBlock, original assembly): C in `port/hal/math_sha1.c`; the
      EU tree has its round constants as data (`MATHi_SHA1RoundConstants.c`).
  - Port debt:
    - Calls to an address that several loadable overlays hold go through a run-time thunk
      (`khr_dispatch_*`, 41 of them) that picks the overlay loaded most recently. A function pointer
      taken through such a thunk compares unequal to the routine's own address; none seen to matter.
      Data references with the same ambiguity still bind statically (first hint).
    - The fast clock's spin detection (`func_01ff80d4`) needs 256 unchanged reads; a frame that
      really reads the VBlank counter that often without waiting would still be cut short.
    - Touch input is not modelled (the touch panel reads as untouched; the menus so far all take
      buttons). Needed later for touch-only screens: the ARM7's TP sample in the shared area
      (0x027fffaa, raw ADC values by the NVRAM calibration) from the mouse and a script syntax.
    - The Stat Matrix's CPU sprite blinks to a black square on some frames: fixed on branch islands
      (it was the 3D, highlight shading; boot log stop 90).

- The first battle (branch abi-battle, decomp us-abi 8e842b87d, `docs/port/boot_log.md` stops 75-80):
  - The fork's `us-abi` branch fixes the register pass-through sites listed in the sections below; their
    46 port patches are gone. Left on the fork's own "left" list (`docs/ABI_SCAN_US.md` there):
    indirect calls (function-pointer tables, script command handlers) are not scanned.
  - Decomp fixes to send to the fork and upstream (port patches or rules until then):
    - `src/arm9/math/func_02022674.c`: the portable block made by `abi_scan.py fix-struct` declares
      `func_02021b08` (FloorDiv_02021b08, defined `div_t f(int, int)`) as `int f(int, int)`; it
      should declare the 8-byte struct (`arm9/func_02022674.patch`). Worth a check of the tool's
      type choice for other value-form blocks (this was the only non-struct one).
    - `src/ov001/data/Data_ov001_0209ef24.c`: entry 2 names `data_ov022_020b7728` (movie rodata);
      the DS relocation is ambiguous (overlays 22, 25) and mode 2 loads ov025, whose descriptor
      `data_ov025_020b7728` is the right one (`ov001/Data_ov001_0209ef24.patch`).
    - ov001's actor controller state table at 0x020a02f8 has no data unit, and dsd has a symbol at
      0x020a0303 inside it (in the middle of the third pointer). A data unit with the five entries
      (0, `func_ov001_02097d5c`, `ControllerStateActive_02098028`, `ControllerRunnerDone_020980b4`,
      `func_ov001_02097d54`) and no 0x020a0303 symbol would fix it at the source. The port now
      gives pointers in any ROM-filled data stub their host addresses (13 in four stubs), and
      merges a stub split mid-word into the one before it.
    - One-element arrays in the middle of structures used as variable-length tables
      (`StageObjectRecord records[1]` in `FindStageObjectByOwner_020995c4` and others): undefined
      behaviour past index 0, which GCC used to cut the loop to one pass. The build now passes
      `-fno-aggressive-loop-optimizations`; upstream could declare the real counts or index
      through a pointer.
    - Bit-field layout: mwcc starts an ordinary member after a bit-field run at the next container
      (`u32 a : 7; u32 b : 1; u8 pad[...]` puts `pad` at +4), GCC packs it into the container's
      unused bytes. The redirect pass inserts a zero-width bit-field after such runs (556 units and
      headers); the assumption rests on the ROM's offsets in `UpdateFieldBgm` (0x27f8) and the
      decomp's own pad names (`pad_218` after flags at 0x214). Bit-fields that follow a smaller
      member in the same container (`u8 q; u32 a : 7;`) are not handled.
  - `func_0200d58c` (CLZ) is original assembly: HAL C added.
  - No test yet for the link's data-stub relocations and merge (`tools/gen/link.py`); checked by the
    run (stop 78) and the generated `stubs.c`.

- Station of Awakening's events to the first battle (branch event-combat, `docs/port/boot_log.md`
  stops 69-75):
  - Decomp fixes to send to the fork and upstream (port patches until then; all fixed on the fork's
    `us-abi` branch and the patches removed on branch abi-battle), register
    pass-through (an argument, or a value just loaded for a test, left in r0/r1 for a callee the
    decomp declares and calls with no arguments), all under `port/patches/`:
    - field objects and records: `ov001/func_ov001_0207f0b8.patch` and
      `ov001/func_ov001_0207f0a8.patch` (the resource index for ObjectManager_GetFirst/SecondEntryParam;
      stop 69), `ov001/func_ov001_0207f824.patch`, `_0207f84c`, `_0207f884` (the object for
      func_ov001_0207f7a4), `ov001/func_ov001_0207f998.patch`, `_0207f9fc` (the group index for
      func_ov001_0207f028), `ov001/func_ov001_020664f0.patch`, `ov001/func_ov001_02086308.patch`,
      `ov001/func_ov001_02078cf8.patch`, `_02078d7c`, `ov001/func_ov001_02091ac0.patch`,
      `ov001/func_ov001_0208877c.patch` (ActorChannel_SelectBuffer's result),
      `ov001/func_ov001_020688d4.patch` (LookupPairValue's key, stop 73),
      `ov001/func_ov001_0207b3e4.patch`, `_0207b408` (the active panel, stop 74);
    - frees and destroys that drop the pointer they test: `ov001/func_ov001_0207ef78.patch`
      (ReleaseResourceAndDetach, stop 70), `ov001/func_ov001_0207ae58.patch`, `_020646b8`,
      `_02074cc0`, `_0207f244` (heap frees), `ov001/func_ov001_02063c54.patch`, `_0206fbec`
      (func_0202a638, named PXI_Init in the decomp but a tail call to DestroyRegisteredObject;
      stop 72's double free);
    - ov016 and ov021: `ov016/func_ov016_020a6dc4.patch`, `_020a6dd8` (func_ov001_02087224's two
      arguments); `ov021/func_ov021_020b2024.patch`, `_020b22ec`, `_020b2380` (also given its
      second parameter), `_020b2860`, `_020b2fcc`, `_020b364c`, `_020b3730`, `_020b37a0`,
      `_020b38d4` (the context and operands for func_ov021_020b0374).
  - More of the same are known and not patched (not reached yet). The search: every call with no
    arguments to a routine whose decomp definition takes some (120 sites), checked against the
    original instructions for r0-r3 left untouched or loaded just before the call. That check missed
    the stop 70, 72 and 74 sites (the value is loaded into r0 for a test), so the 120 need reading
    one by one; left: `ov059/func_ov059_020cf394` (r1 too), `ov021/func_ov021_020adfb8` (r1 too),
    `ov010/func_ov010_020a0af0`, `_020a0b90`, `ov013` (2), `ov017/func_ov017_020a29f4`,
    `ov018/func_ov018_020a3484`, the ov087/ov089/ov091/ov093/ov103 menu callers of ov039, and the
    PXI_Init callers in ov029, ov032, ov035, ov037 that do pass it (fine). Name-level cause upstream:
    routines declared `f()` whose real signature takes arguments.
  - `PXI_Init_0202a638` (`void *PXI_Init_0202a638() { return PXI_InitFifo(); }`) forwards its
    argument natively only because gcc turns the call into a sibling call that reuses the incoming
    stack slot; at -O0 it would drop it. Its decomp declaration should take the handle.
  - Stop 75 (the battle field's actor slots 5 and 6): fixed on branch abi-battle (above).
  - `KHR_TRACE_SCRIPT` hooks `ScriptVm_RunFrame` through a port patch (a getenv test cached once;
    a call per script command).

- First field drawn right (branch field-fix, `docs/port/boot_log.md`):
  - Decomp fixes to send to the fork and upstream (port patches until then), register
    pass-through (an argument left in r0 for a callee declared and called with none):
    `port/patches/ov000/func_ov000_02061b88.patch` (the brightness for
    SetBrightnessAndSyncMain), `port/patches/ov001/func_ov001_02089584.patch` (the matrix for the
    first MTX_Identity33).
  - VRAM banks follow VRAMCNT by copying at sync points (`runtime/khr_vram.c`): a store into a
    BG/OBJ range after a bank change and before the next sync point would be lost; overlapping
    banks are not ORed. A copy of up to 128 KiB per moved bank.
  - The GX hook still relies on hand-outs and scans (render-3d section); the redirect rule for a
    constant offset inside a cast only takes one literal offset right after the base.
  - `selectJointAnimationBlend` and the NNS animation list insert trust their index and do not
    check for an object already attached; the centre event's out-of-range motion (stop 69) loops.
    Not worked round on purpose: the divergence from the DS is upstream of it.
  - Debug switches `KHR_TRACE_GX`, `KHR_TRACE_GX_BT`, `KHR_DUMP_POLYS`, `KHR_DUMP_STATE` are in
    the normal build (a pointer test per geometry command).

- Into the first field (branch field, `docs/port/boot_log.md` stops 48-69):
  - Decomp fixes to send to the fork and upstream (port patches until then):
    - register pass-through (an argument left in r0 for a callee the decomp declares and
      calls with no arguments; hits every native target):
      `port/patches/ov001/func_ov001_0206c9c0.patch` (InitMessageLoaders' set),
      `ov001/func_ov001_0206dc4c.patch` (GetBoundedEntryField's index),
      `ov001/func_ov001_0207f1e8.patch` (the pointer freed),
      `ov028/func_ov028_020ba758.patch` (an index for three calls),
      `ov001/func_ov001_0207abdc.patch` (StepSubScreenFade's state),
      `ov001/func_ov001_0207a944.patch` (the object destroyed);
    - wrong overlay in a callee's name (the routines of the overlay loaded with the caller):
      `ov053/func_ov053_020d2b20.patch`, `ov054/func_ov054_020d362c.patch`,
      `ov055/func_ov055_020d3db4.patch`, `ov057/func_ov057_020d428c.patch` (`func_ov059_...`
      for their own overlay and ov052); `func_ov000_02062c64` in ov001's
      `SelectNextSessionState` (ov001's routine; handled by the link's ARM/Thumb rule, the
      name is still wrong upstream); `func_ov053_020d21e0` names ov053's factory
      `CreateOverlay060Object_020d2b20`.
    - struct-return form mismatches (`T f(...)` here, `void f(T *out, ...)` there: equal for
      mwcc, 4 bytes apart on i386): handled globally by the redirect pass (below), not
      patched; 38 such declarations (`func_0204aa68`, `PickPerpendicularAxis_0204acb0`,
      `func_02021b08` and others, found by matching the routines that return with `ret $4` natively against `void` declarations of the same names). Worth one
      form per routine upstream. The earlier `func_02022674` patch was dropped for the rule.
  - Struct layout: game and port code no longer build with `-malign-double` (the design
    said ARM EABI; mwcc lays out by ATPCS, 64-bit members 4-aligned, as i386 does). The
    Vita's ARM EABI aligns them to 8: the Vita build will need `-malign-...`-like control
    (e.g. `#pragma pack`/`aligned(4)` on u64 typedefs) or the layouts break there.
  - Struct returns: every function declared or defined to return a struct or union by
    value gets `__attribute__((callee_pop_aggregate_return(0)))` (i386 only, a GCC
    attribute; the Vita's ARM passes the hidden pointer in r0 and does not need it).
    Struct types are found by regex (typedefs in the unit and the decomp's headers): a
    struct typedef'd through another typedef is missed.
  - Hand loads of overlays (`InitOverlayFromPair`, `LoadAndVerifyOverlay`, `StartOverlay`)
    are port overrides that re-initialise the data image; `.sinit` still not run.
  - `data_01ffae38` (ITCM, NNS G3D texture matrix builders) is filled by hand at start-up
    (`khr_codetables.c`); other ARM9/ITCM data stubs holding code addresses would need the
    same, or a general DS-to-native translation of code addresses in ROM-filled stubs.
  - Link heuristics added: definite over ambiguous dsd symbols, ARM/Thumb mode of the
    bound address, a bound name that a unit defines at that address. A wrong pick still
    shows up only at run time.
  - Redirect rules added: decimal addresses after casts, I/O register addresses as call
    arguments and in initialiser lists (single-bit values excluded), another overlay's
    data by address where only it defines one for sure. Plain integers elsewhere are still
    not checked.
  - The fast clock moves only at waits and tick reads: code spinning on memory with no
    SDK call never advances time (it would hang on the host clock too). The frame on which
    an event happens differs from real time (loads take no frames).
  - `KHR_WATCH` uses `perf_event_open` breakpoints (Linux only; needs
    `perf_event_paranoid` <= 2).
  - (Fixed in branch field-fix: the first field's 3D and the tiles over it. Stop 69 narrowed to
    the centre event.)

- Movie and New Game (branch movie-newgame, `docs/port/boot_log.md`):
  - Decomp fixes to send to the fork (port patches until then):
    `port/patches/ov001/CreateStageManagerTask_02099ad0.patch` (evaluation order: the
    global is read before the call that sets it under GCC; mwcc reads it after),
    `port/patches/ov001/func_ov001_0207f038.patch` and
    `port/patches/ov022/func_ov022_020a8ed8.patch` (register pass-through: an argument left
    in r0 for a callee declared `(void)`), `port/patches/arm9/func_02022674.patch` (struct
    return: FloorDiv's `div_t` called as `void f(int *out, ...)`; on i386 the callee pops the
    hidden pointer). Each class will turn up again; the struct-return one is i386-only (the
    Vita's ARM EABI passes the hidden pointer as mwcc does), the other two hit every target.
  - Gap fills from EU sources (`port/gapfill.json`): `MeasureMovieSubtitleWidth` in ov003 and
    ov022 (US C units would replace them).
  - The MobiClip decoder is khdays-decomp's portable reconstruction, checked against Days'
    payload, not against Re:coded's (the same MobiClip version and state layout; not
    frame-compared here). The payload (ov022 `data_ov022_020b0ba0`) is filled from the ROM but
    never run. The deblocking filter (`func_ov022_020b713c`, render mode 1/2) and the audio
    decoders of kinds 1 and 2 have no C (every Re:coded movie is MODSN3 with kind-3 sound and
    render mode 0). Movie sound is decoded by the game but not played (no audio output).
  - Data stubs are filled from the ROM's overlay image when an overlay loads
    (`khr_romfill.c`); the ARM9 static module's stubs are not (they stay zero).
  - OS alarms fire at the delivery points (VBlank, halts, IRQ unmask, the frame counter
    read), so one fires up to a VBlank late; timer 1's count register is not modelled.
  - Reading the VBlank frame counter (`func_01ff80d4`) polls interrupts; a loop spinning
    on anything else still never sees them.
  - x86 `div`/`idiv` traps are fixed up in the SIGFPE handler (`div_fixup.c`, i386 only):
    a decode per trap, and a division GCC folds into other instructions is not covered.
  - Link: a binding named `func_ovNNN_...`/`data_ovNNN_...` now goes to that overlay
    when it has a symbol there, and a Thumb address binds as code; other references to
    addresses several overlays share still go by relocation hints and symbol kind.
  - (Fixed in branch field: headless runs use the fast clock.)

- 3D (branch render-3d, `docs/port/render.md`):
  - GL ES 2 renderer approximations (the table in `docs/port/render.md`): W-buffer depth linear in
    screen space, depth "equal" as less-or-equal, alpha of blended pixels a + d(1 - a) instead of the
    larger, fog per fragment, shadow volumes by a stencil bit. Not drawn: edge marking,
    anti-aliasing, the rear-plane bitmap, lines and dots (zero-area polygons).
  - The 3D is read back at 256x192 each frame for the 2D engine to compose (`glReadPixels`): exact
    DS priority and blending, but no higher internal resolution yet and a GPU stall per frame (to
    replace with GPU composition from `khr_gpu2d_frame_ex` records before the Vita).
  - The GX register hook (`render/khr_gx.c`) cannot see several stores to one port word through a
    pointer formed once between two GX register uses (a loop over a fixed pointer); `khr_gx_check`
    reports such misses at VBlank. `NNSi_G3dFuncSbcNODEMIX` is patched for its struct of registers.
    The ordering of stores through early-formed pointers is by when the address was taken.
  - Commands run at once: no FIFO timing, GXSTAT never busy, the FIFO IRQ never raised as such.
  - Textures are decoded on the CPU and hashed each frame they are used; the 4x4-compressed format
    hashes its palette up to the highest block's colours.
  - Highlight shading follows the reference rasteriser (toon colour in place of the vertex colour,
    then added); unverified against hardware.
  - The window's GL ES 2 path is checked to start and present; the frames themselves were checked
    headless (offscreen EGL) only.
  - 60 fps interpolation not done: the last two lists are kept (`khr_g3d_previous`).

- Title screen (branch title-screen):
  - Display capture and the main-memory display mode are not modelled. (3D: see
    the render-3d section.)
  - (Fixed in branch field-fix: VRAM banks keep their contents between places.)
  - The screens are rendered once per VBlank from the registers as they are then
    (no mid-frame register changes, no HBlank effects).
  - Sound: no audio. Only the driver's alarms run (on the host clock) and command
    lists are marked done; channel and player status in the shared work stay
    as the ARM9 leaves them.
  - OS tick from the host clock (`khr_tick.c`); OS alarms: see the movie section.
  - Backup memory: EEPROM/flash in memory, the whole file rewritten after each
    write request; erase requests are refused (the game makes none so far).
  - Packed file ids only for containers in the main arena (`khr_fileid.c`).
  - Decomp signature problems patched port-side and worth fixing in the fork:
    `func_02008d24` (`GX_ResetBankForTex`, void), `func_0202f4b8` (drops its
    arguments). More of these (ARM register pass-through) will turn up.
  - Input: fixed keyboard and controller mapping, no touch screen yet, no
    remapping.
  - The window presents at 2x through GL ES 2 (render-3d), or SDL's software
    renderer without it; layouts come later.

- Boot bring-up (branch boot-osinit), the runtime is minimal:
  - I/O registers are plain memory; side effects exist only where a patch or hook
    calls the runtime: DMA start (`MIi_DmaSetParameters` patch), IF acknowledge
    (`OS_ResetRequestIrqMask` patch; `PM_GoSleepMode` still stores to IF
    directly; `OS_GetTick`/`OS_SetTick` are replaced), divider/sqrt/VCOUNT reads (`KHR_HW_HOOK`; a
    pointer formed once and read in a loop sees no update). No write hooks.
  - DMA: immediate transfers at once; VBlank-timed at VBlank; HBlank, display,
    card and GX-FIFO timings run once at start.
  - (Fixed in render-3d: the geometry FIFO's words reach the geometry engine.)
  - ARM7 services: sound only marks command lists finished (no audio); SPI devices
    (NVRAM, touch panel, power, mic) answer "done" to everything; RTC
    (`RtcWaitBusy` returns at once), WM, FS-on-ARM7, CTRDG get no reply (logged).
    The touch panel reads "not touched" from the shared area, never updated.
  - The card: every ROM read takes the CPU path (`CARDi_IsDmaReadable` replaced to
    return 0), synchronous, from the ROM file; the chip id comes from the ROM size.
  - Overlays: load re-initialises the data image only; `.sinit` static initialisers
    are not run; unload does nothing; overlays sharing an address range are not
    tracked.
  - Threads: 512 KiB host stack per thread (mmap), at most 64; `swapcontext` saves
    the signal mask each switch (a syscall). The game's stack canaries are written
    to the game-provided stack, which the thread does not run on.
  - Interrupts are delivered only at defined points (unmask, halt, BIOS waits); a
    thread spinning on memory with interrupts enabled and no SDK call never sees
    VBlank.
  - Shared work area values are hand-set (`khr_shared.c`): chip id, boot type,
    user settings (English, typical touch calibration), lock flags, PXI masks.
  - Fixed-address rewriting misses integer uses of `#define` addresses outside
    casts (except shared/DTCM), and DS-mirror arithmetic (one case patched in
    `OS_InitException`).
  - Main-RAM literals equal to a data symbol in a code unit are taken as that
    symbol; a coincidental equal constant would be wrong.
  - Port patches added: `PXI_InitFifo`, `PXI_SendWordByFifo`,
    `PXIi_HandlerRecvFifoNotEmpty`, `OS_ResetRequestIrqMask` (func_02001fbc),
    `func_02009b38` (card id), `MIi_DmaSetParameters`, `OS_GetInitArenaLo/Hi`,
    `OS_InitException`. Port overrides: `func_02009c4c` (CARDi_ReadRomWithCPU),
    `func_02009e00`, `func_0200bd64`/`func_0200bdb8` (FS_Load/UnloadOverlay).
  - Gap fill `OS_InitLock` uses the EU source; the US routine is a 94% fuzzy
    draft in the fork.

- Link stubs stand in for 144 functions and 22 data objects
  (`build/linux/link/link_report.json`): 114 original-assembly routines, 22
  functions with no C unit, 8 functions and 15 data objects at DS addresses with no
  symbol. Data stubs are zeroed blocks sized to the gap before the next DS symbol,
  which may be wrong for structs.
- Duplicate library globals (`sDecodeBuffer`, `sPrepareThread`, `data_0204ad8c`,
  defined by 15 NNS stream sources each) are merged by weakening the copies; they
  are not tied to the data units' storage at their DS addresses. If the data units
  also define that storage, the game has two copies of the state.
- Six references from ov001 and ov035 to addresses several overlays share, with no
  symbol in any of them, were stubbed in the first overlay (`problems` in the link
  report).
- Overlays are all linked at once (data re-initialised on load through module
  images; see above).
- Game units build with `-w`; warnings are visible only by rebuilding a unit
  without it. `-fcommon` merges tentative definitions as mwcc does.
- The five ov022 `.cpp` units compile with g++ since branch movie-newgame
  (`-fno-exceptions -fno-rtti`, Fedora's i686 target header directory added by hand).
- The 15 CodeWarrior-syntax patches (`port/patches/`) are port-side; they could go
  to the fork if mwcc still matches with them.
- The native flags need `-fpermissive` (or `-Wno-error=int-conversion` and friends):
  78 game units fail only on diagnostics GCC 14+ made errors. See
  `docs/port/compile_survey.md`.
- 15 game units use mwcc-only constructs (address of a returned struct, cast as
  lvalue, `static` after `extern`) and need port patches.
- The compile survey still skips the five `.cpp` units (it runs gcc only); the
  build compiles them.
- The compile survey runs gcc with `TMPDIR` set to its object directory under
  `build/gen/`, because the host's `/tmp` tmpfs filled up mid-survey.
