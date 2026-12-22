#!/usr/bin/env python3
"""Which units' uninitialised locals change a run (docs/port/sanitize.md).

Two builds that differ only in what uninitialised locals hold (KHR_AUTO_INIT=pattern and zero) are linked
together, some units from one and the rest from the other, until the units whose locals make a frame differ are
found:

    python3 tools/bisect_init.py traverse9 23300 --saves build/sweep/base

Runs inside the container (it starts itself there). Everything goes under build/bisect.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import khrun  # noqa: E402
import playtest  # noqa: E402

REPO = playtest.REPO
WORK = REPO / "build" / "bisect"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("script", choices=list(playtest.CHAIN))
    ap.add_argument("frame", type=int, help="a frame that differs between the two builds")
    ap.add_argument("--saves", required=True, help="a sansweep run whose saves to start from")
    ap.add_argument("--good", default="zero", help="build whose units are kept")
    ap.add_argument("--bad", default="pattern", help="build whose units are tried")
    ap.add_argument("--skip", nargs="*", default=[], help="units already found (a part of the path): kept good")
    ap.add_argument("--rom", default=os.environ.get("KHR_ROM") or str(playtest.DEFAULT_ROM))
    args = ap.parse_args()
    if not os.environ.get("CONTAINER_ID"):
        return subprocess.run([str(REPO / "tools" / "container.sh"), "run", "python3", *sys.argv], cwd=REPO).returncode
    good, bad = REPO / "build" / args.good, REPO / "build" / args.bad
    WORK.mkdir(parents=True, exist_ok=True)
    link = subprocess.run(["ninja", "-C", str(good), "-t", "commands", "khrevita"], capture_output=True, text=True,
                          check=True).stdout.splitlines()[-1]
    link = re.sub(r"^: && | && :$", "", link)
    objects = [line.strip().strip('"') for line in (good / "link" / "objects.rsp").read_text().splitlines() if line.strip()]
    units = [o for o in objects if not any(s in o for s in args.skip) and "/data/" not in o and "__data__" not in o]
    source = playtest.CHAIN[args.script]
    n = 0

    def picture(tried):
        """The frame drawn by the good build with the units `tried` from the bad one."""
        nonlocal n
        n += 1
        tried = set(tried)
        rsp = WORK / "objects.rsp"
        rsp.write_text("\n".join('"%s"' % (o.replace(str(good), str(bad)) if o in tried else o) for o in objects) + "\n")
        binary = WORK / "khrevita"
        cmd = link.replace("@" + str(good / "link" / "objects.rsp"), "@" + str(rsp))
        cmd = re.sub(r" -o khrevita\b", " -o " + str(binary), cmd)
        subprocess.run(cmd, shell=True, cwd=good, check=True)
        save = WORK / "run.sav"
        save.unlink(missing_ok=True)
        if source:
            shutil.copyfile(Path(args.saves) / source / "run.sav", save)
        ppm = WORK / ("frame_%05d.ppm" % args.frame)
        ppm.unlink(missing_ok=True)
        # the script cut at the frame, then stopped
        env = dict(os.environ, KHR_HEADLESS="1", KHR_SAVE=str(save), KHR_DUMP_DIR=str(WORK), KHR_DUMP_FRAME=str(args.frame),
                   KHR_INPUT="@" + str(playtest.INPUT_DIR / (args.script + ".txt")))
        env.update(khrun.script_env(playtest.INPUT_DIR / (args.script + ".txt")))    # cheats and warps, as sansweep.py
        subprocess.run(["timeout", "300", str(binary), args.rom], cwd=REPO, env=env, capture_output=True)
        return ppm.read_bytes() if ppm.exists() else None

    want = picture([])
    if picture(units) == want:
        print("the frame is the same with every unit from %s" % args.bad)
        return 1

    def shrink(units, fixed):
        """One unit of `units` that is needed (with `fixed` from the bad build) for the frame to differ."""
        while len(units) > 1:
            half = units[:len(units) // 2]
            if picture(half + fixed) != want:
                units = half
            else:
                rest = units[len(units) // 2:]
                if picture(rest + fixed) != want:
                    units = rest
                else:  # both halves are needed: keep one, look in the other
                    fixed = fixed + rest
                    units = half
            print("  %d units left" % len(units), flush=True)
        return units[0], fixed

    unit, needed = shrink(units, [])
    print("found after %d links: %s%s" % (n, unit, " (with others)" if needed else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
