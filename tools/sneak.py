#!/usr/bin/env python3
"""Walk Sora to a point past patrolling guards (Wonderland's Card Soldiers), closed loop: plan, play one leg, look
where he and the guards really are, plan again. Writes script lines (docs/port/input_scripts.md "Searching for
inputs").

    python3 tools/sneak.py --save <save> --include <script> --from <frame> --to X,Z [--to X,Z ...]
        [--rounds <log> [--rounds-from F]] [--radius 3] [--sight 7] [--cone 50] [--leg 40] [--horizon 3000]
        [--out legs.txt]

<script> leads up to the place (a checked-in script, or a work file); Sora stands in the field at --from.
The guards' rounds come from <log>, a run with KHR_TRACE_PLAYER=5 KHR_TRACE_ACTORS=1 in which Sora stays out of
sight for at least one whole round (from frame F on, after any event in which they stood still): each round is a
closed path. The guards keep their paths but not their speed (in the Hedge Maze they walk faster once an Inkling
is found), and their objects change addresses between scenes, so before every leg a run to the current frame reads
where each guard is and how fast he walks (KHR_TRACE_ACTORS' STG lines), finds him on a recorded path and
predicts him along it. A space-time search on a 0.5-unit grid in 5-frame steps (Sora walks 0.1 a frame) then finds
the quickest way to the target that keeps --radius from every guard and out of their view (--sight ahead of the way
each walks, within --cone degrees, no wall of the collision mesh between), with few turns. Its first leg (at most
--leg frames) is played and the search run again from where Sora really is, until he is within 0.5 of the target.
Several --to points are visited in turn. The camera's UP direction is read from the trace. Without --rounds it is a
plain closed-loop walk round the walls (any step the mesh has, even a low one, counts as a wall)."""
import argparse
import collections
import heapq
import math
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import khrun  # noqa: E402

G = 0.5     # grid (world units)
STEP = 5    # frames a grid step takes
WALL_R = 0.45


class World:
    def __init__(self, walls, radius, sight, cone):
        self.walls = walls
        self.guards = {}  # {frame (multiple of STEP): [(x, z, fx, fz), ...]}: position and facing
        self.tmax = 0
        self.radius = radius
        self.sight = sight
        self.cos_cone = math.cos(math.radians(cone))
        self._free = {}
        self._safe = {}

    def set_guards(self, guards):
        self.guards = guards
        self.tmax = max(guards) if guards else 0
        self._safe = {}

    def wall_at(self, x, z, r):
        return any(a - r <= x <= b + r and c - r <= z <= d + r for a, c, b, d in self.walls)

    def free(self, c):
        if c not in self._free:
            self._free[c] = not self.wall_at(c[0] * G, c[1] * G, WALL_R)
        return self._free[c]

    def blocked(self, x0, z0, x1, z1):
        """A wall between the two points (the line of sight)."""
        n = max(1, int(math.hypot(x1 - x0, z1 - z0) / 0.25))
        return any(self.wall_at(x0 + (x1 - x0) * i / n, z0 + (z1 - z0) * i / n, 0) for i in range(1, n))

    def safe(self, c, t):
        key = (c, t)
        if key not in self._safe:
            x, z = c[0] * G, c[1] * G
            ok = True
            for gx, gz, fx, fz in self.guards.get(t, []) + self.guards.get(t + STEP, []):
                vx, vz = x - gx, z - gz
                dist = math.hypot(vx, vz)
                if dist < self.radius or (dist < self.sight and (fx or fz) and
                                          (vx * fx + vz * fz) / dist >= self.cos_cone and
                                          not self.blocked(gx, gz, x, z)):
                    ok = False
                    break
            self._safe[key] = ok
        return self._safe[key]


class Round:
    """A guard's closed path from a recording: points every STEP frames, with their arc length."""

    def __init__(self, pts):
        self.pts = pts
        self.s = [0.0]
        for a, b in zip(pts, pts[1:] + pts[:1]):
            self.s.append(self.s[-1] + math.dist(a, b))
        self.length = self.s[-1]

    def at(self, s):
        s %= self.length
        for i in range(len(self.pts)):
            if self.s[i + 1] >= s:
                a, b = self.pts[i], self.pts[(i + 1) % len(self.pts)]
                seg = self.s[i + 1] - self.s[i]
                k = (s - self.s[i]) / seg if seg else 0
                return a[0] + (b[0] - a[0]) * k, a[1] + (b[1] - a[1]) * k
        return self.pts[0]

    def locate(self, p, tol=0.3):
        """Arc lengths of the path's points near p."""
        return [self.s[i] for i, q in enumerate(self.pts) if abs(q[0] - p[0]) < tol and abs(q[1] - p[1]) < tol]


def read_tracks(log, first):
    """{guard: {frame: (x, z)}} from a log's STG lines (KHR_TRACE_ACTORS), frames from first on; each guard's
    track is chained frame to frame by the nearest position (the lines' order and words are not stable)."""
    at = collections.defaultdict(list)
    for f, p in khrun.Run(log, None).lines("STG"):
        if f >= first:
            at[f].append((float(p[2]), float(p[4])))
    frames = sorted(at)
    tracks = {}
    if not frames:
        return tracks
    for i, p in enumerate(at[frames[0]]):
        tracks[i] = {frames[0]: p}
    for a, b in zip(frames, frames[1:]):
        for tr in tracks.values():
            if a in tr and at[b]:
                q = min(at[b], key=lambda q: math.dist(q, tr[a]))
                if math.dist(q, tr[a]) < 1.0:
                    tr[b] = q
    return tracks


def pair_guards(run, t):
    """(position STEP frames before t, position at t) of each guard: matched by distance (the STG lines' order and
    words are not stable from frame to frame)."""
    at = collections.defaultdict(list)
    for f, p in run.lines("STG"):
        if f in (t - STEP, t):
            at[f].append((float(p[2]), float(p[4])))
    return [(min(at[t - STEP], key=lambda b: math.dist(b, now)) if at[t - STEP] else now, now) for now in at[t]]


def read_rounds(log, first):
    """One Round per guard of a recording: his positions over the first period after which he is back where he
    started (heading the same way)."""
    rounds = []
    for tr in read_tracks(log, first).values():
        fr = sorted(tr)
        p0, p1 = tr[fr[0]], tr[fr[1]]
        for f in fr[40:]:
            if f + STEP in tr and math.dist(tr[f], p0) < 0.15 and math.dist(tr[f + STEP], p1) < 0.15:
                rounds.append(Round([tr[g] for g in fr if g < f]))
                break
    return rounds


def predict(rounds, before, now, start, horizon):
    """Positions {frame: (x, z, fx, fz)} of a guard seen at before (STEP frames earlier) and now, walked on along
    the recorded round he is on at his present speed (a guard standing, turning at a corner, is taken to walk on at
    the recording's pace); None if he is on none."""
    step = math.dist(before, now)
    for rd in rounds:
        for s in rd.locate(now):
            if step and math.dist(rd.at(s - step), before) > 0.3:
                continue  # on this path, but walking the other way
            v = step / STEP if step else rd.length / (len(rd.pts) * STEP)
            out = {}
            for t in range(start, start + horizon + 1, STEP):
                x, z = rd.at(s + v * (t - start))
                x2, z2 = rd.at(s + v * (t - start) + 0.2)
                n = math.hypot(x2 - x, z2 - z) or 1
                out[t] = (x, z, (x2 - x) / n, (z2 - z) / n)
            return out
    return None


def keys_for(up):
    """Grid moves (dx, dz) -> keys, from the camera's UP direction (up walks along (upx, upz), RIGHT along
    (-upz, upx))."""
    ux, uz = round(up[0]), round(up[1])
    return {(ux, uz): "UP", (-ux, -uz): "DOWN", (-uz, ux): "RIGHT", (uz, -ux): "LEFT"}


def plan(world, start, t0, goal):
    """Moves [(frame, (dx, dz) or None)] from cell start at t0 to cell goal, or None."""
    st0 = (start, t0, None)
    best = {st0: 0}
    prev = {st0: None}
    pq = [(0, 0, st0)]
    n = 0
    while pq:
        cost, _, st = heapq.heappop(pq)
        if best.get(st) != cost:
            continue
        c, t, last = st
        if c == goal:
            moves = []
            while prev[st]:
                ps, d = prev[st]
                moves.append((ps[1], d))
                st = ps
            return moves[::-1]
        if t + STEP > world.tmax:
            continue
        for d in (None, (1, 0), (-1, 0), (0, 1), (0, -1)):
            nc = c if d is None else (c[0] + d[0], c[1] + d[1])
            nt = t + STEP
            if not world.free(nc) or not world.safe(nc, nt):
                continue
            ns = (nc, nt, d)
            cst = cost + 1000 + (0 if d == last else 30) + (5 if d is None else 0)
            if cst < best.get(ns, 1e18):
                best[ns] = cst
                prev[ns] = (st, d)
                n += 1
                heapq.heappush(pq, (cst, n, ns))
    return None


def nearest_free(world, x, z):
    c = (round(x / G), round(z / G))
    if world.free(c):
        return c
    for r in range(1, 4):
        for dx in range(-r, r + 1):
            for dz in range(-r, r + 1):
                if world.free((c[0] + dx, c[1] + dz)):
                    return (c[0] + dx, c[1] + dz)
    return c


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--save", required=True)
    ap.add_argument("--include", required=True, help="script leading up to --from")
    ap.add_argument("--from", dest="start", type=int, required=True, help="first frame to walk at (a multiple of 5)")
    ap.add_argument("--to", action="append", required=True, help="target X,Z (repeat for several)")
    ap.add_argument("--rounds", help="a log with the guards' rounds (see above); without it, a plain walk")
    ap.add_argument("--rounds-from", type=int, default=0, help="the recording's first frame of free rounds")
    ap.add_argument("--radius", type=float, default=3.0, help="distance kept from every guard")
    ap.add_argument("--sight", type=float, default=7.0, help="how far a guard sees ahead")
    ap.add_argument("--cone", type=float, default=50.0, help="half the angle of a guard's view (degrees)")
    ap.add_argument("--leg", type=int, default=40, help="frames played before looking again")
    ap.add_argument("--horizon", type=int, default=3000, help="frames of the guards predicted")
    ap.add_argument("--binary", default="build/linux/khrevita")
    ap.add_argument("--out", help="write the steps here (default: print)")
    args = ap.parse_args(argv)

    rounds = read_rounds(Path(args.rounds).read_text(errors="replace"), args.rounds_from) if args.rounds else None
    env = {"KHR_TRACE_PLAYER": "5", "KHR_TRACE_ACTORS": "1"}
    r = khrun.run(args.save, [], args.start + 1, include=args.include, binary=args.binary,
                  env=dict(env, KHR_DUMP_MESH=str(args.start - STEP)))
    world = World(khrun.mesh_walls(r.log), args.radius, args.sight, args.cone)
    print("%d rounds, %d walls" % (len(rounds or ()), len(world.walls)), file=sys.stderr)
    steps = []
    t = args.start
    for target in args.to:
        tx, tz = map(float, target.split(","))
        while True:
            pos = r.positions()
            if t not in pos:
                sys.exit("no position at %d (an event? caught?); steps so far:\n" % t + "\n".join(steps))
            x, _, z, ux, uz = pos[t]
            if (x - tx) ** 2 + (z - tz) ** 2 <= 0.25:
                break
            guards = collections.defaultdict(list)
            for f in range(t, t + args.horizon + 1, STEP):
                guards[f] = []
            for before, now in (pair_guards(r, t) if rounds is not None else ()):
                pr = predict(rounds, before, now, t, args.horizon)
                if pr is None:
                    sys.exit("a guard at (%.1f, %.1f) at %d is on no recorded round (seen? chasing?)" % (now + (t,)))
                for f, g in pr.items():
                    guards[f].append(g)
            world.set_guards(dict(guards))
            moves = plan(world, nearest_free(world, x, z), t, (round(tx / G), round(tz / G)))
            if not moves:
                sys.exit("no way from (%.1f, %.1f) at %d to (%.1f, %.1f)" % (x, z, t, tx, tz))
            d0 = moves[0][1]
            n = 0
            while n < len(moves) and moves[n][1] == d0 and (n + 1) * STEP <= args.leg:
                n += 1
            dur = n * STEP
            if d0 is not None:
                steps.append("%d-%d %s" % (t, t + dur - 1, keys_for((ux, uz))[d0]))
            t += dur
            r = khrun.run(args.save, steps, t + 1, include=args.include, binary=args.binary, env=env)
            print("  %s at (%.1f, %.1f) (%d moves left)" % (steps[-1] if d0 else "wait %d" % dur, x, z,
                                                             len(moves) - n), file=sys.stderr)
    text = "\n".join(steps) + "\n# arrive %d\n" % t
    if args.out:
        Path(args.out).write_text(text)
    print(text, end="")


if __name__ == "__main__":
    main()
