#!/usr/bin/env python3
"""Random search for a fight's input, segment by segment (docs/port/input_scripts.md "Searching for inputs").

    python3 tools/fightsearch.py --save <save> --include <script> --from <frame> [--segment 600] [--trials 24]
        [--jobs 12] [--beam 3] [--max-segments 20] [--goal-trigger NAME | --goal-gone MAXHP] [--seed 1] [--out fight.txt]

<script> leads up to the fight (a checked-in script, or a work file); from --from on the search writes the input.
Each segment, --trials random patterns are played (--jobs at once) after the --beam best inputs found so far
(a beam search), and the --beam best are kept:

    score = enemy HP taken off since --from (KHR_TRACE_HITS' STRIKE lines) * 10 + Sora's HP (KHR_TRACE_HP) * --hp-weight (4)
            - 5000 if his HP reaches 0 (a game over) or the run ends with no player in a field
            + 100000 when the goal is reached (then the search stops)

A pattern is a few periodic lines over the segment: a direction (one, two alternating, or circling through four,
with a period), attacks on A, jumps on B, the deck command or ability on X, rolls on Y (with a direction) and
blocks, each with a random period, hold and phase; patterns of earlier traverse scripts (circling while attacking,
jumping round a guarded enemy, attacking in place) are among them. The goal: --goal-trigger, an event trigger that
fires (KHR_TRACE_TRIGGERS: the "dead_en" triggers of a scripted fight), or --goal-gone, no live enemy of that
maximum HP struck in the segment's last third after one was (a boss). Without a goal the search runs
--max-segments segments and keeps the best. The result is a list of script lines (with a comment per segment);
fights depend on everything before them: any change to the game or the earlier input can turn them."""
import argparse
import random
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import khrun  # noqa: E402

DIRS = ["UP", "RIGHT", "DOWN", "LEFT"]


def pattern(rng, a, b):
    """Random script lines covering frames a..b."""
    lines = []
    kind = rng.choice(["still", "one", "two", "circle", "circle", "circle"])
    if kind == "one":
        lines.append("%d-%d/%d*%d %s" % (a, b, rng.choice([20, 40, 60, 90]), rng.choice([10, 20, 30]), rng.choice(DIRS)))
    elif kind == "two":
        d1, d2 = rng.sample(DIRS, 2)
        per = rng.choice([40, 60, 90, 120, 180, 240])
        lines.append("%d-%d/%d*%d %s" % (a, b, per, per // 2, d1))
        lines.append("%d-%d/%d*%d %s" % (a + per // 2, b, per, per // 2, d2))
    elif kind == "circle":
        seg = rng.choice([10, 15, 20, 30, 45, 60])
        start = rng.randrange(4)
        step = rng.choice([1, -1])
        for i in range(4):
            d = DIRS[(start + step * i) % 4]
            lines.append("%d-%d/%d*%d %s" % (a + i * seg, b, 4 * seg, seg, d))
    lines.append("%d-%d/%d*4 A" % (a + rng.randrange(4), b, rng.choice([6, 8, 10, 12, 16])))
    if rng.random() < 0.6:
        lines.append("%d-%d/%d*%d B" % (a + rng.randrange(30), b, rng.choice([30, 45, 60, 90, 120]),
                                        rng.choice([4, 8, 12, 20])))
    if rng.random() < 0.5:
        lines.append("%d-%d/%d*4 X" % (a + rng.randrange(30), b, rng.choice([30, 45, 60, 90, 150])))
    if rng.random() < 0.4:
        lines.append("%d-%d/%d*4 Y+%s" % (a + rng.randrange(30), b, rng.choice([20, 30, 40, 60, 80, 120, 150]),
                                          rng.choice(DIRS)))
    return lines


def score(run, start, goal_trigger, goal_gone, seg_end, hp_weight=4):
    """(score, goal reached, enemy HP taken off since start, Sora's HP, alive)."""
    taken = 0
    hp = None
    died = False
    last_hp = {}       # target id -> its HP after the last strike
    fallen = set()     # maximum HPs of targets brought to 0
    for line in run.log.splitlines():
        p = line.split()
        if not p:
            continue
        if p[0] == "STRIKE":
            tid = p[5]
            now, mx = map(int, p[13].split("/"))
            before = last_hp.get(tid, mx)
            if int(p[1]) >= start and now < before:
                taken += before - now
            last_hp[tid] = now
            if int(p[1]) >= start and now <= 0:
                fallen.add(mx)
        elif p[0] == "HPC":
            hp = int(p[2].split("/")[0])
            if hp == 0 and int(p[1]) >= start:
                died = True
    reached = False
    if goal_trigger:
        for f, p in run.lines("TRG"):
            if p[-1] == goal_trigger and int(p[1]) >= start and p[6] == "1" and p[8] == "1":
                reached = True
    if goal_gone is not None and goal_gone in fallen:
        reached = True
    alive = bool(run.positions()) and max(run.positions()) >= seg_end - 20 and not died
    if not alive:
        reached = False
    s = taken * 10 + (hp or 0) * hp_weight - (0 if alive else 5000) + (100000 if reached else 0)
    return s, reached, taken, hp, alive


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--save", required=True)
    ap.add_argument("--include", required=True)
    ap.add_argument("--from", dest="start", type=int, required=True)
    ap.add_argument("--segment", type=int, default=600)
    ap.add_argument("--trials", type=int, default=24)
    ap.add_argument("--jobs", type=int, default=12)
    ap.add_argument("--max-segments", type=int, default=20)
    ap.add_argument("--goal-trigger")
    ap.add_argument("--goal-gone", type=int, help="maximum HP of the enemy whose fall ends the fight")
    ap.add_argument("--beam", type=int, default=3, help="best inputs kept and searched on from, each segment")
    ap.add_argument("--hp-weight", type=float, default=4, help="score per HP Sora keeps (a hit of 27 HP costs as much "
                    "as 27 * weight / 10 enemy HP)")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--binary", default="build/linux/khrevita")
    ap.add_argument("--out")
    args = ap.parse_args(argv)
    rng = random.Random(args.seed)
    env = {"KHR_TRACE_PLAYER": "10", "KHR_TRACE_HITS": "1", "KHR_TRACE_HP": "1", "KHR_TRACE_TRIGGERS": "1"}
    beam = [([], 0.0)]
    a = args.start
    for seg in range(args.max_segments):
        b = a + args.segment - 1
        cands = []
        for steps, _ in beam:
            cands += [(steps, pattern(rng, a, b)) for _ in range(max(1, args.trials // len(beam)))]

        def trial(c):
            r = khrun.run(args.save, c[0] + c[1], b + 1, include=args.include, binary=args.binary, env=env)
            return score(r, args.start, args.goal_trigger, args.goal_gone, b, args.hp_weight)

        with ThreadPoolExecutor(args.jobs) as ex:
            results = list(ex.map(trial, cands))
        order = sorted(range(len(cands)), key=lambda i: -results[i][0])
        s, reached, taken, hp, alive = results[order[0]]
        print("segment %d (%d-%d): best score %.0f, enemy HP taken %d, HP %s%s%s" % (
            seg, a, b, s, taken, hp, "" if alive else ", dead", ", goal" if reached else ""), file=sys.stderr)
        beam = []
        for i in order[:args.beam]:
            s, reached, taken, hp, alive = results[i]
            note = "# segment %d: enemy HP taken %d, HP %s%s" % (seg, taken, hp, ", goal" if reached else "")
            beam.append((cands[i][0] + [note] + cands[i][1], s))
        a = b + 1
        if results[order[0]][1]:  # the best one reached the goal
            break
    steps = beam[0][0]
    text = "\n".join(steps) + "\n# end %d\n" % a
    if args.out:
        Path(args.out).write_text(text)
    print(text, end="")


if __name__ == "__main__":
    main()
