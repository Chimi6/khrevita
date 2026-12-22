# References

- Decompilation: https://github.com/kh-recoded-decomp/kh-recoded-decomp (fork:
  https://github.com/Chimi6/kh-recoded-decomp).
- khdays-port, native PC port of 358/2 Days on the same engine (MIT):
  https://github.com/Yokimitsuro/khdays-port.
- KH Melon Mix, per-game one-screen layouts for Re:coded:
  https://github.com/Yokimitsuro/KHMelonMix. `src/plugins/PluginKingdomHeartsReCoded.cpp` gave the scene
  bytes the layout rules read (area state 0x0205a8c0, cutscene 0x02056e90, pause 0x020569d0) and the camera
  aspect literal at 0x0202A810 (`LoadDefaultProjectionValues_0202a7b4`'s 0x1555, widened for widescreen);
  read only, no code copied (`docs/port/layouts.md`).
- khdays-port's one-screen compositions (`docs/RENDERING.md` "One screen", `docs/COMPOSITIONS.md`) were the
  model for the layout files (shapes cut from either screen, per-situation rules); `port/gfx/g3d_interp.c`
  is adapted for 60 fps (`THIRD_PARTY.md`).
- Vita homebrew setup: https://vita.hacks.guide; dev bridge vitacompanion:
  https://github.com/devnoname120/vitacompanion.
- Wonderland's route (the Inklings, the Hedge Maze's Card Soldiers, the Bizarre Room, the system sectors): KH Wiki,
  https://www.khwiki.com/Walkthrough:Kingdom_Hearts_Re:coded/Wonderland (`docs/port/boot_log.md`, branch wonderland).
- The Avatar Menu, Tag Mode, floor codes, challenges and rewards: KH Wiki, https://www.khwiki.com/Avatar_Menu and
  https://www.khwiki.com/System_Sector (`docs/port/avatar_sector.md`).
