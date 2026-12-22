#!/usr/bin/env python3
"""Walk Sora to a point over a stage's levels, jumping up where needed, closed loop (docs/port/input_scripts.md
"Searching for inputs").

    python3 tools/walk.py --save <save> --include <script> --from <frame> --to X,Z [--to X,Z ...]
        [--box x0,x1,z0,z1] [--probe-y 12] [--jump 3.1] [--leg 40] [--avoid X,Z,R ...] [--out legs.txt]

<script> leads up to the place; Sora stands in the field at --from. One run reads the floor heights over --box on a
half-unit grid (KHR_PROBE_FLOOR with KHR_PROBE_Y=--probe-y: the highest floor under that height in each cell) and the
collision mesh (KHR_DUMP_MESH: walls taller than the floor beside them, fences and railings, block a step). A search
on the grid then finds the way with the fewest steps and turns: a step may go up at most 0.4 (slopes, stairs) or, as
a jump, up to --jump (Sora's held jump rises 2.0; higher than that he grabs the ledge, hangs, the camera turns to
the wall and UP climbs), or down any height. The first leg (a straight run of at most --leg
frames; a jump ends it, with B held from the step before the edge) is played, Sora's position read back
(KHR_TRACE_PLAYER) and the search run again from there, until he is within 0.5 of the target (and at its level).
Targets on a level under another (beneath a table) are out of its reach: the grid holds the top floors only.
--avoid keeps the way out of circles (enemy spawn groups' trigger radii: a group spawns when Sora comes that near)."""
import argparse
import heapq
import math
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import khrun  # noqa: E402
from sneak import keys_for  # noqa: E402

G = 0.5
STEP = 5
WALL_R = 0.4


def read_heights(log):
    """{cell: floor height} from FLR lines (-1: no floor)."""
    h = {}
    for line in log.splitlines():
        if line.startswith("FLR "):
            p = line.split()
            c = (round(float(p[1]) / G), round(float(p[2]) / G))
            y = float(p[3])
            if y > h.get(c, -2):
                h[c] = y
    return h


def read_walls(log):
    """Steep mesh faces as (x0, z0, x1, z1, ytop)."""
    walls = []
    for line in log.splitlines():
        if line.startswith("MFC "):
            p = line.split()
            n = list(map(float, p[7:10]))
            v = list(map(float, p[11:]))
            if abs(n[1]) <= 0.5:
                walls.append((min(v[0::3]), min(v[2::3]), max(v[0::3]), max(v[2::3]), max(v[1::3])))
    return walls


class Levels:
    def __init__(self, heights, walls, jump, avoid=()):
        self.h = heights
        self.avoid = avoid
        self.walls = walls
        self.jump = jump
        self._step = {}

    def step(self, a, b):
        """None if Sora cannot go from cell a to the next cell b, else 'walk' or 'jump'."""
        key = (a, b)
        if key not in self._step:
            ha, hb = self.h.get(a, -1), self.h.get(b, -1)
            res = None
            bx, bz = b[0] * G, b[1] * G
            if any((bx - ax) ** 2 + (bz - az) ** 2 < ar * ar for ax, az, ar in self.avoid):
                ha = -1
            if ha >= 0 and hb >= 0:
                if hb - ha <= 0.4:
                    res = "walk"
                elif hb - ha <= self.jump:
                    res = "jump"
                if res:
                    x, z = (a[0] + b[0]) * G / 2, (a[1] + b[1]) * G / 2
                    top = max(ha, hb) + 0.6
                    for x0, z0, x1, z1, yt in self.walls:
                        if yt > top and x0 - WALL_R <= x <= x1 + WALL_R and z0 - WALL_R <= z <= z1 + WALL_R and \
                                (x1 - x0 < 0.3 or z1 - z0 < 0.3):
                            res = None  # a fence or railing taller than both floors
                            break
            self._step[key] = res
        return self._step[key]


def plan(lv, start, goal):
    """Moves [((dx, dz), kind)] from start to goal, fewest steps then turns, or None."""
    st0 = (start, None)
    best = {st0: 0}
    prev = {st0: None}
    pq = [(0, 0, st0)]
    n = 0
    while pq:
        cost, _, st = heapq.heappop(pq)
        if best.get(st) != cost:
            continue
        c, last = st
        if c == goal:
            moves = []
            while prev[st]:
                ps, mv = prev[st]
                moves.append(mv)
                st = ps
            return moves[::-1]
        for d in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            nc = (c[0] + d[0], c[1] + d[1])
            kind = lv.step(c, nc)
            if not kind:
                continue
            ns = (nc, d)
            cst = cost + 100 + (0 if d == last else 30) + (200 if kind == "jump" else 0)
            if cst < best.get(ns, 1e18):
                best[ns] = cst
                prev[ns] = (st, (d, kind))
                n += 1
                heapq.heappush(pq, (cst, n, ns))
    return None


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--save", required=True)
    ap.add_argument("--include", required=True)
    ap.add_argument("--from", dest="start", type=int, required=True)
    ap.add_argument("--to", action="append", required=True)
    ap.add_argument("--box", default="-30,30,-30,30")
    ap.add_argument("--probe-y", type=float, default=12.0)
    ap.add_argument("--jump", type=float, default=3.1, help="highest step up a jump (with a ledge grab) takes")
    ap.add_argument("--leg", type=int, default=40)
    ap.add_argument("--avoid", action="append", default=[], help="X,Z,R: keep out of this circle (an enemy spawn "
                    "group's trigger radius, SPW lines of KHR_TRACE_ACTORS)")
    ap.add_argument("--max-legs", type=int, default=60)
    ap.add_argument("--binary", default="build/linux/khrevita")
    ap.add_argument("--out")
    args = ap.parse_args(argv)
    env = {"KHR_TRACE_PLAYER": "5"}
    r = khrun.run(args.save, [], args.start + 1, include=args.include, binary=args.binary,
                  env=dict(env, KHR_TRACE_ACTORS="1", KHR_DUMP_MESH=str(args.start - STEP),
                           KHR_PROBE_FLOOR=str(args.start - STEP), KHR_PROBE_BOX=args.box, KHR_PROBE_STEP=str(G),
                           KHR_PROBE_Y=str(args.probe_y)))
    lv = Levels(read_heights(r.log), read_walls(r.log), args.jump,
                [tuple(map(float, a.split(","))) for a in args.avoid])
    print("%d cells, %d walls" % (len(lv.h), len(lv.walls)), file=sys.stderr)
    steps = []
    t = args.start
    legs = 0
    for target in args.to:
        tx, tz = map(float, target.split(","))
        goal = (round(tx / G), round(tz / G))
        while True:
            pos = r.positions()
            if t not in pos:
                sys.exit("no position at %d (an event?); steps so far:\n" % t + "\n".join(steps))
            x, y, z, ux, uz = pos[t]
            if (x - tx) ** 2 + (z - tz) ** 2 <= 0.25:
                break
            legs += 1
            if legs > args.max_legs:
                sys.exit("too many legs; steps so far:\n" + "\n".join(steps))
            c = (round(x / G), round(z / G))
            moves = plan(lv, c, goal)
            if moves is None:
                sys.exit("no way from (%.1f, %.1f, %.1f) at %d to (%.1f, %.1f)" % (x, y, z, t, tx, tz))
            d0 = moves[0][0]
            n = 0
            jump_at = None
            while n < len(moves) and moves[n][0] == d0 and (n + 1) * STEP <= args.leg:
                if moves[n][1] == "jump":
                    jump_at = n
                    n += 1
                    break
                n += 1
            key = keys_for((ux, uz))[d0]
            if jump_at is not None:
                b = t + max(0, jump_at * STEP - 4)
                c0 = (round(x / G) + d0[0] * jump_at, round(z / G) + d0[1] * jump_at)
                rise = lv.h.get((c0[0] + d0[0], c0[1] + d0[1]), 0) - lv.h.get(c0, 0)
                if rise > 2.0:
                    # a ledge grab: Sora hangs from the edge and the camera turns to face the wall; UP climbs
                    steps.append("%d-%d %s" % (t, b + 45, key))
                    steps.append("%d-%d B" % (b, b + 20))
                    steps.append("%d-%d UP" % (b + 58, b + 88))
                    dur = b + 95 - t
                    dur += -dur % STEP
                else:
                    dur = max(n * STEP, (jump_at + 1) * STEP + 20)
                    steps.append("%d-%d %s" % (t, t + dur - 1, key))
                    steps.append("%d-%d B" % (b, b + 18))
            else:
                dur = n * STEP
                steps.append("%d-%d %s" % (t, t + dur - 1, key))
            t += dur
            r = khrun.run(args.save, steps, t + 1, include=args.include, binary=args.binary, env=env)
            print("  %s from (%.1f, %.1f, %.1f)%s, %d moves left" % (steps[-1] if jump_at is None else steps[-3], x, y, z,
                  " (jump)" if jump_at is not None else "", len(moves) - n), file=sys.stderr)
    text = "\n".join(steps) + "\n# arrive %d\n" % t
    if args.out:
        Path(args.out).write_text(text)
    print(text, end="")


if __name__ == "__main__":
    main()
