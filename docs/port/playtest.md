# Play tests and the screenshot gallery

`tools/playtest.py` runs the scripted headless play tests (`tools/input/`, `docs/port/input_scripts.md`)
in their save chain, dumps a screenshot at each checkpoint and writes a gallery page to click through,
so broken graphics are easy to spot. Screenshots are game data: the output is under `docs/generated/`
(gitignored) and is never committed or uploaded.

## Run

    python3 tools/playtest.py --rom "<rom.nds>"        # all scripts, about 6 minutes, 737 shots

The script calls the game through `tools/container.sh run` (the binary is `build/linux/khrevita`;
build it first, `docs/port/build.md`). The ROM defaults to `$KHR_ROM` or the `.nds` beside the repository.
Output: `docs/generated/playtest/<YYYY-MM-DD_HHMM>/index.html` (with the PNGs and `manifest.json`) and
`docs/generated/playtest/latest` (a link to the newest run). Open `latest/index.html` straight from disk.
Each run also writes `gallery.html`, the same page with the pictures embedded (base64 data URIs, larger):
open that one in a browser that is handed only the opened file, such as Flatpak Firefox (through the
document portal the PNGs beside `index.html` cannot load and show black).

Options:
- `--scripts islands traverse`: only these (the scripts whose save they need run too: `traverse` needs
  `islands`, which needs `awakening`; the chain is `awakening -> continue_awakening, islands -> traverse -> traverse2 -> traverse3 -> traverse4 -> traverse5 -> traverse6 -> traverse7 -> traverse8 -> traverse9 -> traverse10 -> ... -> traverse17`, and `awakening -> avatar1, avatar2 -> avatar3, avatar4, avatar5, avatar6`, and `traverse16 ->` the twenty-two scripts
  of single places (`reports1` ... `ending1`)).
- `--keep-saves DIR` keeps each script's save (under `build/`); `--coverage FILE` marks the functions the runs enter
  (`docs/port/coverage.md`).
- `--diff`: compare each shot with the previous run (or `--diff-against <run folder>`) and mark the
  ones whose pixels changed ("changed N px" badge; `only changed` filter in the page).
- `--with-a [build/linux-a]`: also run a comparison build; shots that differ from it get an "A differs"
  badge, and `a` in the large view shows the other build's picture.
- `--render2d check|gpu|soft`: set `KHR_RENDER2D`; `check` composes each shot's 2D on the GPU and in software and
  reports per script how many engine frames differ (the page header shows it).
- Each shot also has the one-screen 960x544 view (`_one.png`, `docs/port/layouts.md`): headless runs never widen,
  so fields show as Original 4:3 (the upper screen at its aspect, the lower screen in the bar), never stretched.
- `--wide`: every script runs a second time with the widened camera (`KHR_WIDE=2`, the 2D on the GPU), each from the
  4:3 chain's save, and its one-screen view becomes `<script>_<frame>_wide.png`. The widened view tests change how
  the game plays, so these pictures are not frame-for-frame the 4:3 chain's (the page says "widescreen (own run)").
- `v` in the large view cycles DS + 4:3 one screen, DS, 4:3 one screen, and widescreen where the run has it.
  Frames dumped on the Vita: `tools/vita_gallery.py`.
- `--arm`: also run every script on the armhf build under qemu-arm, from the x86 run's saves, and report which saves, states and shots
  differ (`docs/port/arm.md`); the 3D is then drawn in software on both. Use `--out build/armtest` to keep it out of the gallery's runs.
- `--render3d check|soft`: set `KHR_RENDER3D`; `check` reports how often the GL and software 3D
  differ (a summary in the page header; the game counts 3D frames, so it cannot be tied to one shot).
- `--mods FOLDER`: play with the mods in that folder (docs/mods.md); each script's log is kept beside its pictures. Without it
  the runs have no mods, whatever lies in the player's own folder.
- `--mods-shake SEED[,FRAMES]`: with `--mods`, switch the mods on and off at random while the scripts play.
- `--jobs N` (scripts at once, default 4), `--timeout`, `--binary`, `--out`.

## Checkpoints

A comment line in an input script, ignored by the game's parser:

    # shot 21200 First battle: command deck

`tools/playtest.py` dumps those frames (at most 64 per script). Each script has them in a block at its
end. Frame numbers shift when a fix changes how the game waits, as the scripts' own frames do: after such
a change look at the gallery and fix the numbers (a checkpoint with no image shows "no image"). A script
that is to feed another must run past its save (`islands.txt`'s last shot is after "Save complete").

## The page

One HTML file plus the PNGs beside it, no external resources, works from `file://`. Thumbnails grouped by
script with captions (label, script, frame); click one for the large view (pixelated, 2x-4x, `z` cycles).
Keys: arrows or space for next/previous (within the filtered list), `o` OK, `p` Problem, `a` build A,
Esc close. The OK/Problem marks and notes are kept in the browser's localStorage (per shot, across runs).
"Export problems" lists the Problem shots with notes as text to paste back.
