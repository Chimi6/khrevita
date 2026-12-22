#!/usr/bin/env python3
"""Find screens that stay one colour (docs/port/coverage.md "Blank screens").

    python3 tools/blankcheck.py --saves DIR [--scripts olympus2 ...] [--jobs N]

A run that neither crashes nor hangs can still have left the player before a white or black screen. This plays the
play-test scripts again from the saves of a `tools/playtest.py --keep-saves DIR` run and looks at a real picture every
200 frames (64 a run, so a long script is played several times). A picture is blank when each of the two screens is one
colour (0.5 % of its dots may differ: a loading mark). It reports every stretch of blank pictures longer than 600 frames,
and whether the script ends in one. tools/areasweep.py uses the same check for its places. Pictures are deleted as
soon as they are read."""
import argparse
import os
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

STEP = 200     # frames between pictures
LONGEST = 600  # a blank stretch up to this long passes (fades, loading, a white flash)
DUMPS = 64     # KHR_DUMP_FRAME's limit


def one_colour(screen):
    """The colour of a screen (RGB bytes) that is all one colour but for 0.5 % of its dots, else None."""
    out = []
    for c in range(3):
        v = sorted(screen[c::3])
        cut = len(v) // 200
        if v[-1 - cut] - v[cut] > 8:
            return None
        out.append(v[len(v) // 2])
    return tuple(out)


def blank(ppm):
    """The two screens' colours when a dumped DS picture is blank, else None."""
    data = Path(ppm).read_bytes()
    pixels = data[len(data) - 256 * 384 * 3:]
    half = len(pixels) // 2
    top = one_colour(pixels[:half])
    return top and one_colour(pixels[half:]) and (top, one_colour(pixels[half:]))


def frames_to_dump(first, last):
    return list(range(first, last + 1, STEP))


def collect(folder):
    """{frame: blank() of its picture} for the dumps in a folder, which are deleted."""
    out = {}
    for f in Path(folder).glob("frame_*.ppm"):
        if f.stem.endswith("_one"):
            f.unlink()
            continue
        out[int(f.stem[6:])] = blank(f)
        f.unlink()
    return out


def stretches(pictures):
    """[(first, last, colours)] of the blank stretches longer than LONGEST; pictures: {frame: colours or None}."""
    out, start, prev = [], None, None
    for f in sorted(pictures) + [None]:
        now = f is not None and pictures[f]
        if now and start is None:
            start = f
        elif not now and start is not None:
            if prev - start > LONGEST:
                out.append((start, prev, pictures[start]))
            start = None
        prev = f
    return out


def colour_name(colours):
    def one(c):
        return "white" if min(c) > 240 else "black" if max(c) < 16 else "#%02x%02x%02x" % c
    a, b = map(one, colours)
    return a if a == b else a + " over " + b


def last_step(path):
    """The last frame a script presses something or takes a picture of, its included files' too."""
    import re
    last = 0
    for line in Path(path).read_text().splitlines():
        m = re.match(r"\s*(?:#\s*shot\s+)?(\d+)(?:-(\d+))?", line)
        if m:
            last = max(last, int(m.group(2) or m.group(1)))
    return last


def main():
    import playtest
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--saves", required=True, type=Path)
    ap.add_argument("--scripts", nargs="+", choices=list(playtest.CHAIN), default=list(playtest.CHAIN))
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--after", type=int, default=2000, help="frames to go on for after the script's last step")
    ap.add_argument("--binary", default="build/linux/khrevita")
    a = ap.parse_args()
    if not os.environ.get("CONTAINER_ID"):
        os.execv(playtest.REPO / "tools" / "container.sh",
                 [str(playtest.REPO / "tools" / "container.sh"), "run", "python3", *sys.argv])
    work = playtest.REPO / "build" / "blank"
    work.mkdir(parents=True, exist_ok=True)

    def piece(job):
        name, frames = job
        src = playtest.CHAIN[name]
        with tempfile.TemporaryDirectory(dir=work) as d:
            r = playtest.run_script(name, [(f, "") for f in frames], playtest.REPO / a.binary, playtest.DEFAULT_ROM,
                                    Path(d), a.saves / (src + ".sav") if src else None, None, 1800)
            return name, r["returncode"], collect(d)

    jobs = []
    for n in a.scripts:
        # the first 1,700 frames are the logos and the title
        frames = frames_to_dump(1800, last_step(playtest.INPUT_DIR / (n + ".txt")) + a.after)
        jobs += [(n, frames[i:i + DUMPS]) for i in range(0, len(frames), DUMPS)]
    pictures, codes = {}, {}
    with ThreadPoolExecutor(a.jobs) as ex:
        for name, code, got in ex.map(piece, jobs):
            pictures.setdefault(name, {}).update(got)
            codes[name] = codes.get(name) or code
    found = 0
    for n in a.scripts:
        p = pictures[n]
        end = max(p) if p else 0
        lines = ["%d-%d %s%s" % (s, e, colour_name(c), " (its end)" if e == end else "") for s, e, c in stretches(p)]
        found += len(lines)
        print("%-20s %4d pictures to %6d, exit %s: %s" % (n, len(p), end, codes[n], "; ".join(lines) or "no blank screen"),
              flush=True)
    print("%d blank stretches over %d frames" % (found, LONGEST))
    return 0


if __name__ == "__main__":
    sys.exit(main())
