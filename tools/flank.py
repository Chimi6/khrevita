#!/usr/bin/env python3
"""Fight one guarded enemy (a Large Body) from behind, closed loop: look where it is, walk round to its back, attack,
look again (docs/port/input_scripts.md "Searching for inputs").

    python3 tools/flank.py --save <save> --include <script> --from <frame> [--goal-trigger dead_en1]
        [--leg 20] [--behind 1.2] [--wide 3.2] [--reach 1.9] [--dodge 3] [--max-frames 6000] [--out fight.txt]

Each leg (--leg frames) a run to the current frame reads Sora's position and the camera (KHR_TRACE_PLAYER), the
enemies (KHR_TRACE_ACTORS' STG lines; the one that moved last, nearest Sora, is the target) and the event triggers.
The enemy's facing is the stage actor's (the STG line's "face"; ApplyHitToEnemyGroup_020958f4 blocks a guarded
enemy's hits from within about 72 degrees of it). The leg is then:
- Sora behind it (within --behind + 0.8 of the point --behind units behind it, and within --reach of it): face
  it and attack (A);
- Sora in front of it, near: walk sideways round it at --wide units (and roll, Y, when it is within --dodge);
- else: walk to the point behind it, round the side away from its front.
Directions are turned into key pairs from the camera's UP direction. It stops when --goal-trigger fires (the field
script's "dead_en" trigger of a scripted fight) or after --max-frames, and prints the script lines."""
import argparse
import math
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import khrun  # noqa: E402


def keys_toward(dx, dz, up):
    """Keys walking along (dx, dz): UP walks along up, RIGHT along (-up.z, up.x); 8 directions."""
    ux, uz = up
    rx, rz = -uz, ux
    f = dx * ux + dz * uz
    r = dx * rx + dz * rz
    n = math.hypot(f, r) or 1
    f, r = f / n, r / n
    keys = []
    if f > 0.38:
        keys.append("UP")
    elif f < -0.38:
        keys.append("DOWN")
    if r > 0.38:
        keys.append("RIGHT")
    elif r < -0.38:
        keys.append("LEFT")
    return "+".join(keys) or "UP"


def enemy_state(run, t, start):
    """(position, facing) at t of the stage actor slot (STG lines) that has walked furthest since start: the slots
    keep stale entries of enemies from other scenes, which never move, and attack effects, which move little."""
    tracks = {}
    for f, p in run.lines("STG"):
        if f >= start:
            tracks.setdefault(p[1], {})[f] = (float(p[2]), float(p[4]), float(p[8]), float(p[9]))
    best = None
    for tr in tracks.values():
        if t not in tr:
            continue
        fr = sorted(tr)
        walked = sum(math.dist(tr[a][:2], tr[b][:2]) for a, b in zip(fr, fr[1:]))
        if best is None or walked > best[0]:
            best = (walked, tr[t])
    if best is None:
        return None, None
    x, z, fx, fz = best[1]
    n = math.hypot(fx, fz) or 1
    return (x, z), (fx / n, fz / n)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--save", required=True)
    ap.add_argument("--include", required=True)
    ap.add_argument("--from", dest="start", type=int, required=True)
    ap.add_argument("--goal-trigger", default="dead_en1")
    ap.add_argument("--leg", type=int, default=20)
    ap.add_argument("--behind", type=float, default=1.2)
    ap.add_argument("--wide", type=float, default=3.2)
    ap.add_argument("--reach", type=float, default=1.9, help="attack only this near")
    ap.add_argument("--dodge", type=float, default=3.0, help="roll when in front and this near")
    ap.add_argument("--max-frames", type=int, default=6000)
    ap.add_argument("--binary", default="build/linux/khrevita")
    ap.add_argument("--out")
    args = ap.parse_args(argv)
    env = {"KHR_TRACE_PLAYER": "1", "KHR_TRACE_ACTORS": "1", "KHR_TRACE_TRIGGERS": "1", "KHR_TRACE_HP": "1",
           "KHR_TRACE_HITS": "1"}
    steps = []
    t = args.start
    while t < args.start + args.max_frames:
        r = khrun.run(args.save, steps, t + 1, include=args.include, binary=args.binary, env=env)
        if any(p[-1] == args.goal_trigger and p[6] == "1" and int(p[1]) >= args.start for _, p in r.lines("TRG")):
            break
        pos = r.positions()
        if t not in pos:  # an event (or the fight's end): wait
            t += args.leg
            continue
        sx, _, sz, ux, uz = pos[t]
        e, facing = enemy_state(r, t, args.start)
        hp = [p[2] for _, p in r.lines("HPC")]
        ehp = [p[13] for _, p in r.lines("STRIKE") if p[9] == "0"]
        if e is None:
            t += args.leg
            continue
        ex, ez = e
        fx, fz = facing
        bx, bz = ex - fx * args.behind, ez - fz * args.behind  # the point behind it
        vx, vz = sx - ex, sz - ez
        dist = math.hypot(vx, vz) or 1
        front = (vx * fx + vz * fz) / dist  # 1: Sora straight in front
        a, b = t, t + args.leg - 1
        if math.dist((sx, sz), (bx, bz)) < args.behind + 0.8 and front < -0.2 and dist < args.reach:
            steps.append("%d-%d %s" % (a, a + 2, keys_toward(ex - sx, ez - sz, (ux, uz))))
            steps.append("%d-%d/6*4 A" % (a + 3, b))
            what = "attack"
        else:
            # sideways round it: the tangent that turns away from its front
            tx, tz = -vz / dist, vx / dist
            if tx * fx + tz * fz > 0:
                tx, tz = -tx, -tz
            radial = (dist - args.wide) * 0.6  # keep about --wide away while going round
            if front < 0.3:
                dx, dz = bx - sx, bz - sz      # out of its front: straight to its back
            else:
                dx, dz = tx - vx / dist * radial, tz - vz / dist * radial
            k = keys_toward(dx, dz, (ux, uz))
            steps.append("%d-%d %s" % (a, b, k))
            what = "walk"
            if front > 0.5 and dist < args.dodge:
                steps.append("%d-%d Y+%s" % (a, a + 3, k.split("+")[0]))
                what = "roll"
        print("%d: Sora (%.1f, %.1f) enemy (%.1f, %.1f) facing (%.2f, %.2f) front %.2f -> %s, HP %s, enemy %s" % (
            t, sx, sz, ex, ez, fx, fz, front, what, hp[-1] if hp else "?", ehp[-1] if ehp else "?"), file=sys.stderr)
        t += args.leg
    text = "\n".join(steps) + "\n# end %d\n" % t
    if args.out:
        Path(args.out).write_text(text)
    print(text, end="")


if __name__ == "__main__":
    main()
