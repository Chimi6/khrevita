#!/usr/bin/env python3
"""Play on fairly from a save, stretch by stretch: no cheats, no warps, only buttons (tools/storybot.py's live session).

    tools/container.sh run python3 tools/fairbot.py NAME [--save SAVE] [--code PLAN.py | -c CODE] [--try] [--seeds 1-8] [--jobs 4]

NAME's play so far is kept in build/fair/NAME/ (steps.json: the buttons held, the pictures named; start.sav). Each call plays
it again (some 4,000 frames a second), then runs the plan with `s` (class Fair) in scope and keeps the longer play, unless it
ended in a game over or --try was given. With --seeds the plan runs once per seed (s.rng, the fight's habits) and the best run is
kept: alive, `s.goal` set, then the most HP. build/fair/NAME/last.png is the last picture. --export writes tools/input/NAME.txt.

Moves: s.go(x, z[, y]) walks over levels, gaps and ledges (tools/floorbot.py's search) and fights what comes near; s.fight(r) fights
until nobody is left within r: strikes in reach, rolls away from hits, goes round to the back of a guarded enemy, uses the deck
command; s.door(room) walks into a door; s.press("A DOWN*3 B") taps; s.talkto(x, z); s.title(), s.settle(), s.shot(), s.savehere()
as in storybot. s.far(x, z, mid, box) crosses a room longer than one look; s.fly(x, z, b) steers a jump; s.mage = True lets the fights
use the deck by what the screen shows of it (Cure, potions, Thunder); s.wants names the rewards to redeem after a system sector;
s.back() leaves the menus. The game's state is read (KHR_TRACE_ACTORS), never written."""
import argparse
import heapq
import json
import math
import random
import shutil
import sys
import traceback
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
from types import SimpleNamespace

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import floorbot  # noqa: E402
import khrun  # noqa: E402
import playtest  # noqa: E402
import sneak  # noqa: E402
import storybot  # noqa: E402
from storybot import Stop  # noqa: E402

R = storybot.R
WORK = R / "build" / "fair"


floorbot.JUMP = 3.1       # with a ledge grab


class Dead(Exception):
    pass


def slanted(mesh):
    """{cell: [(x0, z0, x1, z1, bottom, top)]} of the mesh's steep faces that run aslant (floorbot sees only the others)"""
    out = {}
    for l in mesh.splitlines():
        p = l.split()
        if abs(float(p[8])) > 0.5:
            continue
        v = list(map(float, p[11:]))
        pts = list(zip(v[0::3], v[2::3]))
        a, b = max(((a, b) for a in pts for b in pts), key=lambda q: math.dist(*q))
        if min(abs(a[0] - b[0]), abs(a[1] - b[1])) < 0.3:
            continue
        w = (*a, *b, min(v[1::3]), max(v[1::3]))
        n = int(math.dist(a, b) * 2) + 1
        cells = {(round((a[0] + (b[0] - a[0]) * i / n) * 2) + i1, round((a[1] + (b[1] - a[1]) * i / n) * 2) + j1)
                 for i in range(n + 1) for i1 in (-1, 0, 1) for j1 in (-1, 0, 1)}
        for c in cells:
            out.setdefault(c, []).append(w)
    return out


def straight(mesh):
    """{(cell, next cell's direction): [(bottom, top)]}: the steep faces along x or z that stand between two cells"""
    out, wr = {}, 0.4
    for l in mesh.splitlines():
        p = l.split()
        if abs(float(p[8])) > 0.5:
            continue
        v = list(map(float, p[11:]))
        x0, x1, z0, z1 = min(v[0::3]), max(v[0::3]), min(v[2::3]), max(v[2::3])
        if x1 - x0 >= 0.3 and z1 - z0 >= 0.3:
            continue
        w = min(v[1::3]), max(v[1::3])
        for i in range(math.ceil((x0 - wr) * 4), math.floor((x1 + wr) * 4) + 1):       # the middles of two cells: quarters
            for j in range(math.ceil((z0 - wr) * 4), math.floor((z1 + wr) * 4) + 1):
                if (i + j) % 2:
                    out.setdefault((i, j), []).append(w)
    return out


def off(x, z, w):
    """the distance of a point from a wall's line"""
    x0, z0, x1, z1 = w[:4]
    k = ((x - x0) * (x1 - x0) + (z - z0) * (z1 - z0)) / ((x1 - x0) ** 2 + (z1 - z0) ** 2)
    k = min(1, max(0, k))
    return math.hypot(x - x0 - k * (x1 - x0), z - z0 - k * (z1 - z0))


class Room(floorbot.Room):
    slant = {}
    upright = {}

    def moves(self, c):
        """floorbot's, and jumps over a gap to a floor further down or a little higher"""
        out = super().moves(c)
        h = self.h.get(c, -1)
        for d in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            if self.h.get((c[0] + d[0], c[1] + d[1]), -1) > h - 1.2:
                continue
            for k in range(2, 9):
                far = (c[0] + d[0] * k, c[1] + d[1] * k)
                hf = self.h.get(far, -1)
                if hf < 0:
                    continue
                inner = (far[0] + d[0], far[1] + d[1])
                if (h - 5 < hf < h - 0.6 or h + 1.0 < hf <= h + 1.7 and k <= 4) and abs(self.h.get(inner, -1) - hf) < 0.4 and self.bad[c, inner] < 2:
                    out.append((500 + 100 * k, inner, (d, "gap", k + 1)))
                if hf > h - 5:
                    break
        return out

    def step(self, a, b):
        """Levels.step, but under a lintel there is a way (its walls have a bottom)"""
        new = (a, b) not in self._step
        if new:
            ha, hb = self.h.get(a, -1), self.h.get(b, -1)
            r = None
            if ha >= 0 and hb >= 0:
                r = "walk" if hb - ha <= 0.4 else "jump" if hb - ha <= self.jump else None
                top = max(ha, hb)
                if r and any(w[1] > top + 0.6 and w[0] < top + 2.5 for w in self.upright.get((a[0] + b[0], a[1] + b[1]), ())):
                    r = None
            self._step[a, b] = r
        r = self._step[a, b]
        if new and r:
            x, z = (a[0] + b[0]) / 4, (a[1] + b[1]) / 4
            top = max(self.h.get(a, -1), self.h.get(b, -1))
            if any(w[5] > top + 0.6 and w[4] < top + 1.5 and off(x, z, w) < 0.35 for w in self.slant.get(b, ())):
                r = self._step[a, b] = None
        return r


class Watched(sneak.World):
    """sneak.World on numpy masks: where the guards of each moment are or look, and a search by layers of time"""
    N, O = 128, 64      # cells a side, the cell of 0
    grid = {}           # masks that depend on the walls alone, by their number

    def __init__(self, walls, radius, sight, cone, slack=10):
        super().__init__(walls, radius, sight, cone)
        self.slack, self.masks = slack, {}
        if len(walls) not in self.grid:
            free = np.array([[self.free((i - self.O, j - self.O)) for j in range(self.N)] for i in range(self.N)])
            solid = np.array([[self.wall_at((i - 256) / 4, (j - 256) / 4, 0.05) for j in range(512)] for i in range(512)])
            self.grid[len(walls)] = free, solid
        self.open, self.solid = self.grid[len(walls)]

    def mask(self, g):
        k = (round(g[0] * 4), round(g[1] * 4), round(g[2]), round(g[3]))
        if k not in self.masks:
            m = np.zeros((self.N, self.N), bool)
            x0, z0, r = k[0] / 4, k[1] / 4, int(self.sight * 2) + 1
            for i in range(round(x0 * 2) - r, round(x0 * 2) + r + 1):
                for j in range(round(z0 * 2) - r, round(z0 * 2) + r + 1):
                    vx, vz = i / 2 - x0, j / 2 - z0
                    d = math.hypot(vx, vz)
                    if d < self.radius or d < self.sight and (vx * k[2] + vz * k[3]) / d >= self.cos_cone and not any(
                            self.solid[round((x0 + vx * u / 12) * 4) + 256, round((z0 + vz * u / 12) * 4) + 256] for u in range(1, 12)):
                        if 0 <= i + self.O < self.N and 0 <= j + self.O < self.N:
                            m[i + self.O, j + self.O] = True
            self.masks[k] = m
        return self.masks[k]

    def plan(self, start, t0, goal):
        """[(frame, step or None)] to the goal, soonest, or None"""
        bad = {}

        def danger(f):
            f = min(f, self.tmax)
            if f not in bad:
                bad[f] = np.logical_or.reduce([self.mask(g) for g in self.guards[f]] or [np.zeros((self.N, self.N), bool)])
            return bad[f]
        r = np.zeros((self.N, self.N), bool)
        r[start[0] + self.O, start[1] + self.O] = True
        gi, gj = goal[0] + self.O, goal[1] + self.O
        layers, t = [r], t0
        while not r[gi, gj]:
            if t + 5 > self.tmax or not r.any():
                return None
            n = r.copy()
            n[1:] |= r[:-1]
            n[:-1] |= r[1:]
            n[:, 1:] |= r[:, :-1]
            n[:, :-1] |= r[:, 1:]
            n &= self.open
            for f in range(t, t + self.slack + 1, 5):
                n &= ~danger(f)
            r = n
            layers.append(r)
            t += 5
        out, c, last = [], (gi, gj), None
        for i in range(len(layers) - 2, -1, -1):
            for d in [last] * (last is not None) + [(1, 0), (-1, 0), (0, 1), (0, -1), None]:
                p = c if d is None else (c[0] - d[0], c[1] - d[1])
                if layers[i][p]:
                    break
            out.append((t0 + i * 5, d))
            c, last = p, d
        return out[::-1]


class Walker(floorbot.Bot):
    """floorbot's walk with this bot's fights in between."""
    out = property(lambda self: sys.stdout)

    def __init__(self, s, box):
        super().__init__(s, SimpleNamespace(box=box, warp=False, dump_dir=None))

    def look(self, mesh=False):
        """the mesh is only printed when it has changed: the session keeps the last one"""
        now = super().look(mesh)
        self.doors, self.walls = self.s.doors, self.s.walls
        return now

    def levels(self):
        if self.s.wide and self.now.pos:
            self.args.mid = tuple(round(self.now.pos[i]) for i in (0, 2))
        r = super().levels()
        r.__class__ = Room
        if self.s.slant is None:
            # an entry's faces stand in nobody's way while its kinds are 0
            off = {i for i, v in self.s.doors.names.items() if v[0].startswith("col_wall") and not any(v[1])}
            mesh = "\n".join(l for l in self.s.mesh.splitlines() if not off & {int(i, 16) for i in l.split()[2:6]})
            self.s.slant = slanted(mesh)
            self.s.upright = straight(mesh)
        r.slant, r.upright = self.s.slant, self.s.upright
        return r

    def goto(self, target, near=0.6, stop=None, limit=60):
        """walk(), then by a ladder that ends at or under the target's level"""
        if super().goto(target, near, stop, limit):
            return True
        s = self.s
        if self.now.pos and not s.climbing and target[1] > self.now.pos[1] + 2:
            for i, f in enumerate(sorted(s.ladders, key=lambda f: math.dist((f[0], f[3]), (s.pos[0], s.pos[2])))):
                if f[2] <= target[1] + 0.5 and f[2] > self.now.pos[1] + 1:
                    s.climbing = True
                    try:
                        up = s.climb(i)
                    finally:
                        s.climbing = False
                    self.look()
                    return up and super().goto(target, near, stop, limit)
        return False

    def fight(self, limit=60, r=9.0, dy=3.0):
        return self.s.fight(r=r, dy=dy, ticks=limit * 3) if self.s.brave else False


class Fair(storybot.S):
    def __init__(s, save, work, seed=1, prefix=None):
        s.hp = s.maxhp = None
        s.dead = False
        s.goal = False
        s.keep = work / "rounds.json"
        old = work.parent / "rounds.json"
        s.brave = True
        s.strikes, s.hits, s.walls, s.rounds, s.mesh = [], [], [], [], ""
        s.doors = floorbot.Doors()
        s.ladders = set()     # (x, bottom, top, z, normal x, normal z) of the ladders' faces
        s.guards = set()       # maximum HPs of enemies that have blocked a hit
        if old.exists():
            s.every, r = json.loads(old.read_text())
            s.rounds = [[tuple(p) for p in q] for q in r]
        s.rng_seed = seed
        s.rng = random.Random(seed)
        s.combo = s.rng.choice([2, 3, 4, 6])
        s.reach = s.rng.choice([1.6, 1.9, 2.2])
        s.shy = s.rng.choice([0, 0.3, 0.6, 0.9])       # how often a combo ends in a roll away
        s.deck = s.rng.choice([0, 0.1, 0.3])
        s.more = json.loads((save.parent / "env.json").read_text()) if (save.parent / "env.json").exists() else {}
        env = {**s.more, "KHR_CHEAT": "", "KHR_TRACE_PLAYER": "10", "KHR_TRACE_HP": "1", "KHR_TRACE_HITS": "1", "KHR_TRACE_FOBJ": "1"}
        pre = prefix or {}
        if pre.get("steps"):
            work.mkdir(parents=True, exist_ok=True)
            f = work / "prefix.txt"
            f.write_text("\n".join("%d-%d %s" % (a, a + n - 1, k) for a, n, k in pre["steps"]) + "\n")
            env["KHR_INPUT"] = "@" + str(f)
        super().__init__(save, env, work=work)
        s.env = {"KHR_TRACE_PLAYER": "10"}
        if pre:
            s.steps, s.shots = [tuple(x) for x in pre["steps"]], [tuple(x) for x in pre["shots"]]
            s.quietly = True
            s.ask("hold %d -" % (pre["frame"] - s.frame))
            s.ev = []
            s.quietly = False
            s.room = None if s.room in s.hubs else s.room
            s.state(True)

    licenses = {}       # {turns gone: how many licenses to use then} of the next turn battle
    mage = False        # is the deck used by what the screen shows of it: Cure, potions, Thunder among several enemies
    spell = False       # does the deck stand on a spell (X), with the items below it?
    topup = False       # heal at a battle's end too: another follows
    heals, healat = 0, 40       # turn battles: how many healing items lead the deck, and under which HP to use one
    answerno = 0        # which answer battle() gives to a question (pick)
    quietly = climbing = choice = False
    gwas = slant = upright = None
    flip = 1
    drunk = 0           # healing items used in this plan
    cap = 0             # the frame a plan gives up at
    wide = False        # a room longer than the walker's box: look round Sora, not round the middle
    bolt = 2            # Thunder from how many enemies near
    every = 5

    def say(s, *a):
        if not s.quietly:
            print("%6d" % s.frame, *a, flush=True)

    def wait(s):
        out = super().wait()
        s.doors.read(out)
        if any(l.startswith("MFC") for l in out):
            s.mesh = "\n".join(l for l in out if l.startswith("MFC"))
            s.walls = floorbot.read_walls(s.mesh)
            s.slant = None
            lad = {i for i, v in s.doors.names.items() if v[0] == "ladder"}
            s.ladders = set()
            for l in out:
                if l.startswith("MFC"):
                    p = l.split()
                    if any(int(i, 16) in lad for i in p[2:6]):
                        v = list(map(float, p[11:]))
                        s.ladders.add((sum(v[0::3]) / (len(v) // 3), min(v[1::3]), max(v[1::3]),
                                       sum(v[2::3]) / (len(v) // 3), float(p[7]), float(p[9])))
        for l in out:
            if l.startswith("HPC"):
                s.hp, s.maxhp = map(int, l.split()[2].split("/"))
                if s.hp == 0:
                    s.dead = True
            elif l.startswith("STRIKE"):
                p = l.split()
                s.strikes.append((int(p[1]), p[5], float(p[7]), int(p[9]), p[13]))
                if p[9] == "1":
                    s.guards.add(p[13].split("/")[1])
            elif l.startswith("HIT "):
                s.hits.append(int(l.split()[1]))
        return out

    def state(s, mesh=False):
        o = super().state(mesh)
        if s.fld == 4 and s.room not in s.hubs and not any(l.startswith("POS") for l in o):
            s.fld = 41          # a turn battle: a field without Sora
        return o

    def title(s):
        super().title()
        s.room = None

    def scr(s, p):
        if p[3] in ("05:11", "05:14"):
            s.choice = True         # a talk scene's list of answers
        if p[3] == "02:01":
            was = s.trig, s.names, s.on     # an event may name the room again: its triggers stay
            s.scr2(p)
            s.trig, s.names, s.on = was
        else:
            s.scr2(p)

    def scr2(s, p):
        if s.quietly:
            import contextlib
            import io
            with contextlib.redirect_stdout(io.StringIO()):
                return super().scr(p)
        super().scr(p)

    def warp(s, *a, **k):
        raise Stop("no warps in fair play")

    spec = warp

    def hold(s, n, k="-"):
        r = super().hold(int(n), k)
        if s.dead:
            raise Dead("game over at %d" % s.frame)
        if s.cap and s.frame > s.cap:
            raise Stop("no end by %d" % s.cap)
        return r

    def press(s, keys, wait=26):
        for w in keys.split():
            k, _, n = w.partition("*")
            for _ in range(int(n or 1)):
                if k.isdigit():
                    s.hold(int(k))
                else:
                    s.hold(4, k)
                    s.hold(wait)

    def back(s, n=14):
        """B out of the menus until the field runs"""
        for _ in range(n):
            s.state()
            if s.fld == 4:
                return True
            s.press("B", 80)
        raise Stop("no way out of the menu")

    def enemies(s, o=None):
        """[(distance, x, y, z, hp, max hp, facing or None)] of the live, unlocked targets"""
        o = o or s.state()
        if not s.pos:
            return []
        stg = []
        for l in o:
            if l.startswith("STG"):
                p = l.split()
                if int(p[5], 16):
                    stg.append(tuple(map(float, p[2:5])) + (float(p[8]), float(p[9])))
        out = []
        for l in o:
            p = l.split()
            if l.startswith("TGT") and p[10] == "0":
                x, y, z = map(float, p[2:5])
                h, m = map(int, p[6].split("/"))
                near = min(stg, key=lambda e: math.dist(e[:3], (x, y, z)), default=None)
                f = near[3:] if near and math.dist((near[0], near[2]), (x, z)) < 1.0 else None
                out.append((math.dist((s.pos[0], s.pos[2]), (x, z)), x, y, z, h, m, f))
        if any(e[2] > s.pos[1] + 2.5 for e in out):
            # a Core Blox on its tower: the tower's lowest blox first
            for l in o:
                p = l.split()
                if l.startswith("FOB") and p[6] == "16":
                    x, y, z = map(float, p[13:16])
                    if abs(y - s.pos[1]) < 2.2:
                        out.append((math.dist((s.pos[0], s.pos[2]), (x, z)), x, y, z, 1, 1, None))
        return sorted(out, key=lambda e: (abs(e[2] - s.pos[1]) > 2.5, e[0]))

    HEALS, ITEMS, BOLTS = (160, 161, 162), (182, 183, 184, 185), (148, 149, 150, 151, 152, 153)      # commands: Cure and its kin, potions, Thunder and its kin

    def places(s):
        """(the chosen place, [(command, ready)]) of the command deck, as the screen shows it"""
        for l in s.state():
            if l.startswith("DCK"):
                p = l.split()
                c = [list(map(int, q.split(":")[1].split("/"))) + [int(q.split(":")[0]), int(q.split(":")[3], 16)] for q in p[2:]]
                return int(p[1]), [(i, a >= b and f & 1 == 1) for a, b, i, f in c]
        return 0, []

    def cast(s, kinds, wait=24):
        """a ready command of these kinds: L to its place, X"""
        at, d = s.places()
        for k in range(len(d)):
            i, ready = d[(at + k) % len(d)]
            if ready and i in kinds:
                for _ in range(8):
                    if s.places()[0] == (at + k) % len(d):
                        break
                    s.hold(3, "L")
                    s.hold(9)
                s.hold(3, "X")
                s.hold(wait)
                s.drunk += i in s.ITEMS
                return True
        return False

    def drink(s):
        """a healing item of the deck, when HP is low and s.heals are left"""
        if s.mage:
            return bool(s.hp and s.hp < s.healat and (s.cast(s.HEALS) or s.hp < s.healat * 0.8 and s.cast(s.ITEMS)))
        if not s.hp or s.hp >= s.healat or s.heals < 1:
            return
        def turn():
            s.hold(4, "L")          # the deck's next place
            s.hold(8)
        base = s.spell          # the deck stands on a spell: down to the items below it, and back
        for i in range(4):
            if base or i:
                turn()
            was = s.hp
            s.hold(3, "X")
            s.hold(24)
            if s.hp > was + 10:
                s.heals -= 1
                s.say("drank, HP", s.hp, "left", s.heals)
                break
            if s.fld != 4:
                return
        else:
            s.heals -= 1
        if base:
            for _ in range(3 - (i + 1) % 3):    # a deck of three
                turn()

    def chase(s, kind=9, n=20000):
        """after an object of a kind (Iago with the lamp) from place to place, A beside it, until the step or the room changes"""
        e, was, s.brave = s.frame + n, (s.step, s.room), False
        while s.frame < e and (s.step, s.room) == was:
            if s.fld != 4:
                s.hold(4, "A")
                s.hold(16)
            o = [tuple(map(float, l.split()[4:7])) for l in s.state() if l.startswith("OBJ") and l.split()[3] == str(kind)]
            if s.fld != 4 or not o or not any(o[0]):
                s.hold(10)
                continue
            x, y, z = o[0]
            if math.dist((x, z), s.pos[::2]) > 1.7 or abs(s.pos[1] - y) > 1.7:
                a = math.atan2(s.pos[2] - z, s.pos[0] - x)
                for t in (0, 1, -1, 2, -2, 3):
                    if s.go(x + 1.2 * math.cos(a + t), z + 1.2 * math.sin(a + t), near=0.6, limit=25, once=True):
                        break
                else:
                    a = s.rng.random() * 6.3
                    s.hold(20, s.key(math.cos(a), math.sin(a)) or "UP")
                if s.fld != 4:
                    continue
            s.at(x, z, near=0.9, n=3)
            s.face(x, z, 3)
            s.press("A", 26)
        return (s.step, s.room) != was

    def duel(s, end, n=20000):
        """a boss that moves from ledge to ledge: after it, strikes in reach, the deck's spell when it is near"""
        e, s.brave, cast = s.frame + n, False, 0
        while s.frame < e and not end():
            f = s.enemies()
            if s.fld != 4 or not f:
                s.hold(4, "A" if s.fld != 4 else "-")
                s.hold(12)
                continue
            s.drink()
            d, x, y, z = f[0][:4]
            up = y - s.pos[1]
            if s.spell and d < 5 and s.frame > cast + 240:
                cast = s.frame
                s.hold(3, "X")
                s.hold(20)
            elif abs(up) > 2 or d > 5:
                def gone():
                    g = s.enemies()
                    return s.fld != 4 or not g or math.dist(g[0][1:4], (x, y, z)) > 1.5
                if not s.go(x, z, y=y, near=1.6, stop=gone, limit=14, once=True):
                    a = s.rng.random() * 6.3
                    s.hold(4, "Y+" + (s.key(math.cos(a), math.sin(a)) or "UP"))     # no way up: keep moving
                    s.hold(20)
            else:
                s.fight(r=6, dy=2.6, ticks=4)
        return end()

    def fight(s, r=9.0, dy=4.0, ticks=600, until=None, quiet=3):
        """Fight until nobody is within r. True: somebody was. Stops early when until()."""
        met, calm, n = False, 0, 0
        while ticks > 0:
            ticks -= 1
            o = s.state()
            if until and until():
                return True
            if s.fld != 4 or not s.pos:
                return met
            e = [e for e in s.enemies(o) if e[0] < r and abs(e[2] - s.pos[1]) < dy]
            if not e:
                calm += 1
                if calm >= quiet:
                    return met
                s.hold(10)
                continue
            calm, met = 0, True
            if s.drink():
                continue
            if s.mage and sum(q[0] < 3.2 for q in e) >= s.bolt and s.cast(s.BOLTS, 30):
                continue
            d, x, y, z, h, m, face = e[0]
            px, py, pz = s.pos
            dx, dz = x - px, z - pz
            key = s.key(dx, dz) or "UP"
            n += 1
            behind = True
            if str(m) in s.guards and face:
                f = (face[0] * -dx + face[1] * -dz) / (math.hypot(*face) * math.hypot(dx, dz) or 1)
                behind = f < 0.25
            if not behind and d < 5:
                # round its side to its back
                fx, fz = face
                side = 1 if (-dx) * fz - (-dz) * fx > 0 else -1
                bx, bz = x - fx * 1.8 + side * fz * 1.8, z - fz * 1.8 - side * fx * 1.8
                k = s.key(bx - px, bz - pz) or key
                if d < 2.6 and s.rng.random() < 0.35:
                    s.hold(4, "Y+" + k)
                    s.hold(12, k)
                else:
                    s.hold(8, k)
                continue
            if d > s.reach:
                s.hold(min(16, max(4, int((d - s.reach) * 8))), key)
                continue
            s.hold(2, key)
            if y - py > 1.2:
                s.hold(8, "B")
            was = len(s.hits)
            for i in range(s.combo):
                s.hold(3, "A")
                s.hold(s.rng.choice([3, 4, 6]))
                if len(s.hits) > was:
                    break
            if s.rng.random() < s.deck and not s.heals and not s.spell:
                s.hold(3, "X")
                s.hold(10)
            if s.rng.random() < s.shy or len(s.hits) > was:
                a = s.rng.choice([-1, 1]) * s.rng.choice([1.2, 1.6, 2.4])
                rx, rz = dx * math.cos(a) - dz * math.sin(a), dx * math.sin(a) + dz * math.cos(a)
                s.hold(4, "Y+" + (s.key(rx, rz) or "DOWN"))
                s.hold(16)
        return met

    def go(s, x, z, y=None, near=0.6, stop=None, box=30, limit=80, once=False):
        """Walk to (x, z), or near it unless once; y picks the level (default: the highest)."""
        w = Walker(s, box)
        w.look(True)
        if y is None:
            y = w.levels().h.get((round(x * 2), round(z * 2)), s.pos[1])
        ok = False
        for a, b in ((0, 0), (.5, 0), (-.5, 0), (0, .5), (0, -.5), (1, 0), (-1, 0), (0, 1), (0, -1)):
            f = s.frame
            ok = w.goto((x + a, y, z + b), near, stop, limit)
            if ok or once or s.frame > f + 300:
                break
        s.state(True)
        if not ok:
            s.say("no way to", (x, y, z), "from", s.pos)
        return ok

    def way(s, x, z, mid=None, box=50):
        """[(x, z, y)] every few steps of the way to (x, z) through a long room, over one look at all of it (mid, box); None"""
        s.state(True)
        w = Walker(s, box)
        w.args.mid = mid or (round((s.pos[0] + x) / 2), round((s.pos[2] + z) / 2))
        wide, s.wide = s.wide, False
        w.look(True)
        lv = w.levels()
        s.wide = wide
        a, b = (round(s.pos[0] * 2), round(s.pos[2] * 2)), (round(x * 2), round(z * 2))
        best, prev, q = {a: 0}, {}, [(0, a)]
        while q:
            k, c = heapq.heappop(q)
            if c == b:
                break
            if best[c] < k:
                continue
            for n, d, _ in lv.moves(c):
                if k + n < best.get(d, 1e18):
                    best[d], prev[d] = k + n, c
                    heapq.heappush(q, (k + n, d))
        if b not in best:
            return None
        p = [b]
        while p[-1] != a:
            p.append(prev[p[-1]])
        p = p[::-1]
        keep, last = [], 0
        for i in range(1, len(p) - 1):
            turn = (p[i][0] - p[i - 1][0], p[i][1] - p[i - 1][1]) != (p[i + 1][0] - p[i][0], p[i + 1][1] - p[i][1])
            if i - last >= (6 if turn else 14):
                keep.append(p[i])
                last = i
        return [(c[0] / 2, c[1] / 2, lv.h[c]) for c in keep + [b]]

    def far(s, x, z, mid=None, box=50, near=1.0, stop=None, tries=6):
        """walk to (x, z) through a long room, by way()'s stops; the way is looked for again when one cannot be reached"""
        s.wide = True
        for _ in range(tries):
            w = s.way(x, z, mid, box)
            if not w:
                s.say("no way at all to", (x, z), "from", s.pos)
                return False
            s.verbose and s.say("way", w)
            for a, b, y in w:
                if not s.go(a, b, y=y, near=near, stop=stop, once=True):
                    break
                if s.fld != 4 or stop and stop():
                    return True
            else:
                return True
        return False

    def door(s, room, wait=1500, nth=0):
        """Walk to the door to a room (the lowest of several, or the nth) and through it."""
        s.state(True)
        n = s.doors.names
        op = [(c, m) for ids, c, m in s.doors.faces if ids[0] in n and n[ids[0]][2] and 1 in n[ids[0]][1] and n[ids[0]][2][3] == room]
        if not op:
            raise Stop("no door to %s: %s" % (room, s.doors.open()))
        c, m = sorted(op, key=lambda f: (round(f[0][1]), math.dist(f[0], s.pos)))[nth]
        for d in (1.2, 2.6, 4, 5.4):        # from further off where a roof or an arch hides the floor
            if s.go(c[0] + m[0] * d, c[2] + m[1] * d, stop=lambda: s.fld != 4, once=d > 1.2):
                break
        s.free()
        s.room, s.trig, s.names, s.on = None, {}, {}, {}
        for _ in range(12):
            s.state()
            if s.fld != 4:
                break
            s.hold(10, s.key(-m[0], -m[1]))
        else:
            raise Stop("the door to %s does not open: at %s" % (room, s.pos))
        s.arrive(wait)
        s.say("door to", room, "at", s.pos, "fld", s.fld)

    def at(s, x, z, near=0.15, n=40):
        """straight to (x, z) in small steps, without a map"""
        for _ in range(n):
            s.state()
            dx, dz = x - s.pos[0], z - s.pos[2]
            if s.fld != 4 or math.hypot(dx, dz) <= near:
                break
            s.hold(max(2, min(20, int(math.hypot(dx, dz) * 8))), s.key(dx, dz) or "UP")
        s.hold(4)
        s.state()
        return math.hypot(x - s.pos[0], z - s.pos[2]) <= max(near, 0.4)

    def jump(s, dx, dz, run=8, air=20, on=8, wait=14):
        """a running jump along (dx, dz): run frames, then B held for air frames, then on frames on"""
        s.state()
        k = s.key(dx, dz)
        run and s.hold(run, k)
        s.hold(air, k + "+B")
        on and s.hold(on, k)
        s.hold(wait)
        s.state()
        s.say("jumped to", s.pos)

    def enter(s):
        """Examine the strange portal here, Yes, and on until its sector's first floor runs"""
        s.shot("The strange portal")
        for _ in range(4):
            s.yes(600)
            for _ in range(8):
                if s.room is not None and s.room > 90 or s.fld != 4:
                    return True
                s.hold(20)
                s.state()
        raise Stop("no portal here")

    wants = ()          # the rows of the next rewards list to redeem first

    def rewards(s):
        """redeem s.wants, then the last entry (what is left of the points for munny), until the field is back"""
        s.press("A", 196)
        at = 0
        for r in s.wants:
            s.press("DOWN*%d" % (r - at), 50) if r > at else None
            at = r
            s.press("A", 76)
            s.press("LEFT", 36)
            s.press("A", 116)
        s.shot("Rewards")
        s.press("DOWN*9", 50)
        for _ in range(8):
            s.press("A", 76)
            s.press("LEFT", 36)
            s.press("A", 200)
            s.state()
            if s.fld != 5:
                break
            s.press("B", 100)
            s.press("DOWN*9", 50)
        s.say("rewards done", s.fld, s.pos)

    def newfloor(s, rewards=False):
        """on to the next floor; False: the rewards were redeemed instead"""
        for _ in range(80):
            o = s.lk()
            if o.total and s.fld == 4:
                return True
            if s.fld == 5 and rewards:
                s.rewards()
                s.room = None
                return False
            s.hold(4, "A")
            s.hold(36)
        raise Stop("no floor")

    def clear(s, floors=9):
        """a system sector on foot: every floor's bug baddies and its terminal (tools/floorbot.py), then the rewards"""
        for f in range(floors):
            if not s.newfloor(f and last):
                return True
            s.hold(40)
            s.shot("System sector, floor %d" % (f + 1))
            w = Walker(s, 26)
            try:
                if not w.floor():
                    raise Stop("no way to the terminal")
            except floorbot.GameOver as x:
                raise Stop("floor %d: %s" % (f + 1, x))
            last = s.last
            s.say("floor", f + 1, "done, HP", s.hp)
            s.hold(200)
            s.state()
        return False

    def climb(s, i=0):
        """up a ladder (of s.ladders, by distance)"""
        x, lo, hi, z, nx, nz = sorted(s.ladders, key=lambda f: math.dist((f[0], f[3]), (s.pos[0], s.pos[2])))[i]
        s.go(x + nx * 1.2, z + nz * 1.2, y=lo)
        s.at(x + nx * 0.8, z + nz * 0.8)
        s.hold(12, s.key(-nx, -nz))
        for _ in range(int((hi - lo) * 6) + 20):
            s.state()
            if s.pos[1] > hi - 0.3:
                break
            s.hold(10, "UP")
        s.hold(20, "UP")
        s.state()
        s.say("climbed to", s.pos)
        return s.pos[1] > hi - 0.5

    def free(s, n=6000):
        """A through talks until the field runs with no event, three looks in a row"""
        e, ok = s.frame + n, 0
        while s.frame < e:
            if s.q:
                s.answer()
            s.state()
            if s.fld == 41:
                s.battle()
            ok = ok + 1 if s.fld == 4 and s.room not in s.hubs else 0
            if ok > 2 and s.can():
                return True
            s.hold(4, "A" if ok == 0 else "-")
            s.hold(26)
        return False

    def savehere(s, *_):
        """walk to the save point and save in slot 1"""
        x, y, z = min((o[1] for o in floorbot.Look(s.state()).objects if o[0] == 2), key=lambda o: math.dist(o, s.pos))
        for dx, dz in ((0, 1), (1, 0), (-1, 0), (0, -1)):
            if s.go(x + dx * 1.3, z + dz * 1.3, y=y, near=0.4):
                break
        s.at(x + dx * 1.1, z + dz * 1.1)
        s.face(x, z, 6)
        s.hold(30)
        n = s.saved()
        for _ in range(4):
            s.press("A", 56)
            s.state()
            if s.fld != 4:
                break
        s.press("A A", 56)
        s.press("LEFT", 36)
        s.press("A", 116)
        s.shot("Save complete")
        s.hold(60)
        if s.saved() == n:
            raise Stop("not saved")
        for _ in range(8):
            s.press("B", 80)
            s.state()
            if s.fld == 4:
                break
        s.hold(20, s.key(dx, dz))
        s.say("SAVED")

    def watch(s, n=5000, every=5):
        """learn the guards' rounds from where Sora stands, out of sight: each one's places every few frames until it is
        back where it was, heading the same way"""
        tr, s.rounds, s.every = {}, [], every
        for i in range(n // every):
            for k, p in s.guardsnow().items():
                tr.setdefault(k, []).append(p)
            if s.fld != 4:
                s.say("seen while watching")
                tr = {}
            s.hold(every)
            if i % 100 == 99:
                got = [s.closed(p) for p in tr.values()]
                if got and all(got):
                    break
        s.rounds = [p[:c] for p in tr.values() for c in [s.closed(p)] if c]
        s.keep.write_text(json.dumps([every, s.rounds]))
        s.say("rounds: frames", [len(r) * every for r in s.rounds], "of", len(tr))

    @staticmethod
    def closed(p):
        """after how many places a track is closed, or 0"""
        for a in range(0, min(200, len(p) // 3), 20):
            for i in range(a + 30, len(p) - 40):
                if all(math.dist(p[i + k], p[a + k]) < max(0.15, 0.8 * math.dist(p[a + k], p[a + k + 1])) for k in range(0, 40, 3)):
                    del p[:a]
                    return i - a
        return 0

    def guardsnow(s):
        """{id: (x, z)} of the guards: the hidden targets"""
        return {int(l.split()[1]): (float(l.split()[2]), float(l.split()[4])) for l in s.state()
                if l.startswith("TGT") and l.split()[12] == "1"}

    def stg(s):
        return list(s.guardsnow().values())

    def ahead(s, before, now, dt, t, horizon):
        """where a guard goes: seen at before (dt frames ago) and now, on the recorded round that fits both best"""
        best, k = None, round(dt / s.every)
        for r in s.rounds:
            for i, q in enumerate(r):
                if math.dist(q, now) < 3:
                    c = math.dist(q, now) + math.dist(r[(i - k) % len(r)], before)
                    if best is None or c < best[0]:
                        best = c, r, i
        if best is None or best[0] > 2.5:
            return None
        _, r, i = best
        out, n = {}, len(r)
        sub = 5 if s.every < 5 else 1       # guards that run: their places between the steps too
        for f in range(t, t + horizon + 1, 5):
            out[f] = []
            for j in range(sub):
                a = i + (f + j - t) / s.every
                (x, z), (x2, z2), u = r[int(a) % n], r[(int(a) + 1) % n], a % 1
                m = math.hypot(x2 - x, z2 - z)
                m2 = 0
                while m < 0.05 and m2 < 40:     # he stands: the way he will go next
                    m2 += 1
                    x2, z2 = r[(int(a) + 1 + m2) % n]
                    m = math.hypot(x2 - x, z2 - z)
                m = m or 1
                if m2:
                    u = 0
                out[f].append((x + (x2 - x) * u, z + (z2 - z) * u, (x2 - x) / m, (z2 - z) / m))
        return out

    def sneak(s, x, z, radius=3.0, sight=7.0, cone=50.0, leg=40, horizon=1500, near=0.5):
        """tools/sneak.py's walk past the guards; False when one has seen Sora"""
        w = Watched(khrun.mesh_walls(s.mesh), radius, sight, cone)
        ws = [w]
        if s.every < 5:
            for rad, si, sl in ((3, 5, 20), (2.5, 5, 15), (2, 4, 10), (1.5, 3, 10), (1.2, 2, 5)):
                ws.insert(-1, Watched(khrun.mesh_walls(s.mesh), rad, si, 35, sl))
            ws.pop()
        s.hold(5 - s.frame % 5)
        old, dt = s.guardsnow(), 10
        s.hold(10)
        lost = 0
        while True:
            now = s.guardsnow()
            if s.fld != 4 or not s.pos:
                s.say("seen, or an event, at", s.pos, "guards", now, "before", old)
                return False
            if math.hypot(s.pos[0] - x, s.pos[2] - z) <= near:
                return True
            t = s.frame - s.frame % 5
            g = {f: [] for f in range(t, t + horizon + 1, 5)}
            bad = 0
            for i, p in now.items():
                b = old.get(i, p)
                pr = s.ahead(b, p, dt, t, horizon)
                if pr is None:
                    bad += 1
                    pr = {f: [(p[0], p[1], 0, 0)] for f in g}
                for f, q in pr.items():
                    g[f] += q
            if s.verbose and s.gwas:
                f = min(s.gwas, key=lambda f: abs(f - t))
                off = [(p, round(m, 1)) for p in now.values() for m in [min(math.dist(p, q[:2]) for q in s.gwas[f])] if m > 0.7]
                off and s.say("off their rounds", off, "Sora", s.pos)
            s.gwas = g
            w.set_guards(g)
            for v in ws:        # the widest berth there is a way with
                v.set_guards(g)
                mv = v.plan(sneak.nearest_free(v, s.pos[0], s.pos[2]), t, (round(x * 2), round(z * 2)))
                if mv:
                    break
            if not mv:
                lost += 1
                if lost > 40:
                    raise Stop("no way past the guards to (%s, %s) from %s, %d on no round" % (x, z, s.pos, bad))
                s.hold(30)
                old, dt = now, 30
                continue
            s.verbose > 1 and s.say(s.pos, v.radius, len(mv) * 5, mv[0][1], mv[1:2])
            d, n = mv[0][1], 0
            while n < len(mv) and mv[n][1] == d and (n + 1) * 5 <= leg:
                n += 1
            k = s.key(*d) if d else "-"
            s.hold(n * 5, k)
            if n > 3 or dt > 30:
                old, dt = now, n * 5
            else:
                dt += n * 5

    def fly(s, x, z, b=0, n=30, top=None):
        """through the air towards (x, z), B held for the first b frames; True on a floor of height top"""
        for i in range(n * 2):
            s.state()
            if not s.pos:
                return False
            dx, dz = x - s.pos[0], z - s.pos[2]
            s.verbose > 1 and print(s.pos, end=" ")
            if top is not None and i > 8 and abs(s.pos[1] - top) < 0.05:
                return True
            k = "" if math.hypot(dx, dz) < 0.35 else s.key(dx if abs(dx) > 0.2 else 0, dz if abs(dz) > 0.2 else 0)
            s.hold(2, "+".join(q for q in (k, "B" if i * 2 < b else "") if q) or "-")
        return False

    def leap(s, x, z, top, run=6, air=24):
        """a running jump to a ledge at (x, z), steered all the way; a hang from its edge is climbed (UP)"""
        def k():
            s.state()
            return s.key(x - s.pos[0], z - s.pos[2]) or "UP"
        s.hold(run, k())
        for _ in range(air // 4):
            s.hold(4, k() + "+B")
        last = None
        for _ in range(25):
            q = k()
            if s.pos == last and s.pos[1] > top - 2.5:
                if s.pos[1] >= top - 0.2:
                    break
                s.hold(8)
                s.hold(40, "UP")
                s.hold(8)
                break
            if math.hypot(x - s.pos[0], z - s.pos[2]) < 0.3 or s.pos[1] < top - 3.5:
                break
            last = s.pos
            s.hold(4, q)
        s.hold(10)
        s.state()
        s.say("leapt to", s.pos)
        return s.pos[1] > top - 0.4

    def pick(s, n, n_a=60):
        """A until a question is up, then its answer n (0: the first; the cursor starts there or, on a Yes and No, at the last)"""
        for _ in range(n_a):
            if s.choice:
                break
            s.press("A", 40)
        else:
            raise Stop("no question")
        s.hold(280)
        s.choice = s.q = 0
        if n < 0:
            s.press("UP*%d" % -n, 26)
        elif n:
            s.press("DOWN*%d" % n, 26)
        s.pic()
        s.press("A", 60)

    def go_on(s, answers=(), n=20000, until=None, rest=12):
        """A through a story, its fights fought and its questions answered (pick's numbers; the first when they run out),
        until until(), another room's field or a quiet field with nobody to fight"""
        answers, e, calm, was = list(answers), s.frame + n, 0, s.fld
        while s.frame < e:
            s.state()
            if until and until():
                return True
            if s.choice:
                s.pick(answers.pop(0) if answers else 0)
                calm = 0
            elif s.room not in s.hubs and s.fld == 4 and s.enemies():
                s.fight(20, dy=8, ticks=60, until=lambda: s.choice)
                calm = 0
            elif s.room not in s.hubs and s.fld == 4:
                calm += 1
                s.hold(20)
                if calm > rest:
                    return True
            else:
                calm = 0
                s.press("A", 26)
        return False

    def shooter(s, n=45000, until=None):
        """the Keyhole's shooter stages: under the nearest enemy ahead, tapping A, out of the way of its shots (the locked
        targets) and of the pits"""
        e, side, roll = s.frame + n, 1, s.rng.choice([1.0, 1.4, 1.8])
        wide = s.rng.choice([0.3, 0.5, 0.8])
        pit, stuck, was, going = 0, 0, None, 0
        while s.frame < e:
            o = s.state()
            if until and until():
                return True
            if s.fld != 4 or not s.pos:
                s.press("A", 16)
                continue
            foes, shots = [], []
            for l in o:
                p = l.split()
                if l.startswith("TGT"):
                    (foes if p[10] == "0" else shots).append(tuple(map(float, p[2:5])))
            x, y = s.pos[:2]
            if going and was is not None:       # stage 3 turns the view over, and with it what LEFT and RIGHT do
                stuck = stuck + 1 if (x - was) * going < 0.02 else 0
                if (x - was) * going < -0.08 or stuck > 12:
                    s.flip, stuck = -s.flip, 0
            was, going = x, 0
            if y < -0.5 or y > 3.5:             # a pit in the middle of the way: off to a side and stay there a while
                pit = s.frame + 500
                side = 1 if x > 0 else -1
            if s.frame < pit and x * side < 2.6:
                going = side
                s.hold(8, "A+" + ("RIGHT" if side * s.flip > 0 else "LEFT"))
                continue
            near = [q for q in shots + foes if -3.5 < q[2] < 0.6 and abs(q[0] - x) < roll and abs(q[1] - y - 0.6) < 1.8]
            if near:
                q = max(near, key=lambda q: q[2])
                side = -1 if q[0] > x else 1
                if x * side > 3.6:
                    side = -side
                going = side
                k = "RIGHT" if side * s.flip > 0 else "LEFT"
                s.hold(4, k + "+Y" if s.rng.random() < 0.4 else k + "+A")
                s.hold(5, k)
                continue
            aim = [q for q in foes if q[2] < -1 and (s.frame > pit or q[0] * side > 2)]
            k = ""
            if aim:
                q = max(aim, key=lambda q: q[2] - abs(q[0] - x) * 0.5)
                going = 1 if q[0] > x + wide else -1 if q[0] < x - wide else 0
                k = "+UP" if q[1] - 0.6 > y + 0.7 else "+DOWN" if q[1] - 0.6 < y - 0.7 else ""
            elif abs(x) > 1:
                going = -1 if x > 0 else 1
            if going:
                k += "+RIGHT" if going * s.flip > 0 else "+LEFT"
            if s.rng.random() < 0.04:
                s.hold(3, "X" + k)              # the command found on the way (Thunder Spear)
            s.hold(3, "A" + k)                  # quick taps do twice the damage of a held lock
            s.hold(3, k[1:] or "-")
        return False

    def roam(s, x, z, y=None, near=0.6, tries=8, n=30000):
        """walk to (x, z) where each meeting is a turn battle (Olympus Coliseum's Labyrinth) or a talk: A through those,
        blox in the way broken"""
        s.brave, room = False, s.room
        for _ in range(tries):
            s.go(x, z, y, near=near, stop=lambda: s.fld != 4, limit=25)
            s.battle(n)
            if s.room != room and room is not None:
                return False
            if math.hypot(s.pos[0] - x, s.pos[2] - z) <= near + 0.3:
                return True
            s.hold(3, s.key(x - s.pos[0], z - s.pos[2]) or "UP")
            for _ in range(5):
                s.press("A", 10)
        s.say("roamed no further than", s.pos)
        return False

    def blox(s):
        """{(x, z): (height, the lowest one's)} of the Labyrinth's columns of blox (a broken one's actor stays, so the floor heights decide)"""
        o = s.state()
        who = [tuple(map(float, l.split()[2:5])) for l in o if l[:3] in ("STG", "TGT")] + [s.pos]
        w = Walker(s, 30)
        w.look(True)
        h, out = w.levels().h, {}
        for l in o:
            p = l.split()
            if l.startswith("LNK"):
                x, y, z = map(float, p[1:4])
                top = h.get((round(x * 2), round(z * 2)), 0)
                if top > y + 1 and all(math.dist((x, y, z), q) > 0.3 for q in who):
                    out[x, z] = top, min(y, out.get((x, z), (0, 99))[1])
        return out

    def tstate(s):
        """the turn battle's state: 6 the command menu, 9 a turn running, None: no battle"""
        for l in s.state():
            if l.startswith("TBT"):
                return int(l.split()[2])

    def license(s, n=1):
        """from a turn battle's command menu: n licenses for the whole party (they cost no turn)"""
        def toggle():
            s.hold(6, "L")
            s.hold(4, "L+Y")
            s.hold(20)
        toggle()
        for _ in range(8):
            if n < 1:
                break
            s.hold(4, "X")
            s.hold(20)
            if s.tstate() == 6:
                s.hold(4, "L")
                s.hold(4, "L+DOWN")     # not one for a battle: the next
                s.hold(12)
                continue
            n -= 1
            s.pic()
            s.hold(4, "A")
            for _ in range(40):
                s.hold(10)
                if s.tstate() == 6:
                    break
        toggle()

    def battle(s, n=30000):
        """a turn battle (or a talk) to its end: A or Y when the screen asks for it, else A through the menus. A lost one is Dead"""
        e, turns, last = s.frame + n, 0, None
        while s.frame < e:
            o = s.state()
            if s.fld == 4 and s.room not in s.hubs:
                s.hold(20)
                s.state()
                if s.fld == 4 and s.room not in s.hubs:
                    return True
                continue
            b = [l.split() for l in o if l.startswith("TB")]
            if s.fld != 41 or not b or b[0][0] != "TBT":
                if s.choice:
                    s.pick(s.answerno)
                    s.hold(90)
                    if s.answerno < 0:
                        s.press("UP*%d" % -s.answerno, 26)      # a page of talk may still have hidden the answers
                    continue
                if s.q:
                    s.answer()
                s.hold(4, "A")
                s.hold(26)
                continue
            st, ask = int(b[0][2]), int(b[0][6])
            for p in b[1:]:
                if p[1] == "0":
                    h = int(p[5].split("/")[0])
                    if h != s.hp:
                        s.verbose > 1 and s.say("HP", h, [q[5] for q in b[1:]])
                    s.hp = h
            if s.hp == 0:
                raise Dead("lost a turn battle at %d" % s.frame)
            turns += st == 9 and last != 9
            last = st
            if st == 6 and turns in s.licenses:
                s.license(s.licenses.pop(turns))
                continue
            foes = [int(p[5].split("/")[0]) for p in b[1:] if int(p[3], 16) & 1]
            if st == 6 and s.heals > 0 and (s.hp < s.healat or s.topup and s.hp < 45 and sum(foes) < 60):
                s.hold(20)
                for _ in range(4):
                    s.hold(4, "X")
                    s.hold(20)
                    if any(l.startswith("TBT state") and " state 6 " not in l for l in s.state()):
                        s.heals -= 1
                        break
                    s.hold(4, "L")
                    s.hold(4, "L+DOWN")         # that place of the deck is empty: the next one
                    s.hold(12)
                else:
                    s.heals = 0
                s.verbose > 1 and s.say("HP", s.hp, "items left", s.heals)
                continue
            if st == 9:
                s.hold(2, "A" if ask == 1 else "Y" if ask == 2 else "-")
            else:
                s.hold(2, "A")
                s.hold(6)
        raise Stop("a battle without an end")

    def smash(s, x0, x1, z0, z1, only=None, hits=4, tries=1):
        """break the blox of a part of the Labyrinth that can be broken, the turn battles on the way fought; the rest is returned"""
        s.brave = False
        hard, broke = {}, False      # how often a column was struck in vain
        while True:
            s.state()
            if s.fld != 4:
                s.battle()
                continue
            b = s.blox()
            mine = [q for q in b if x0 <= q[0] <= x1 and z0 <= q[1] <= z1 and (only is None or q in only)]
            c = [q for q in mine if hard.get(q, 0) < tries and b[q][1] < s.pos[1] + 1.6]
            if not c:
                if broke:       # a lower bug level turns metal blox into ones that break
                    broke = False
                    hard.clear()
                    continue
                return {q: b[q] for q in mine}
            x, z = q = min(c, key=lambda q: (hard.get(q, 0), math.dist(q, (s.pos[0], s.pos[2]))))
            sides = [(dx, dz) for dx, dz in ((1.35, 0), (-1.35, 0), (0, 1.35), (0, -1.35))
                     if not any(abs(a - x - dx) < 0.95 and abs(c - z - dz) < 0.95 for a, c in b if (a, c) != q)]
            sides.sort(key=lambda d: math.dist((x + d[0], z + d[1]), (s.pos[0], s.pos[2])))
            ok = False
            for d in sides:
                ok = s.go(x + d[0], z + d[1], y=b[q][1], near=0.45, stop=lambda: s.fld != 4, limit=12, once=True)
                if s.fld != 4 or ok:
                    break
            if s.fld != 4:
                s.battle()
                continue
            hard[q] = hard.get(q, 0) + 1
            if not ok:
                continue
            s.face(x, z, 3)
            for _ in range(hits):
                s.press("A", 14)
                s.state()
                if s.fld != 4:
                    break
            if s.fld == 4 and s.blox().get(q, (0,))[0] < b[q][0] - 1:
                hard[q], broke = 0, True
                s.say("broke", q)
                if q not in s.blox():
                    s.hold(30)
                    s.at(x, z, near=0.4, n=8)       # what lay in it

    def hunt(s, x0, x1, z0, z1, n=3000):
        """strike the Labyrinth's enemies of a part and fight them"""
        s.brave = False
        e, k = s.frame + n, 0
        while s.frame < e and k < 3:
            o = s.state()
            if s.fld != 4:
                s.battle()
                s.say("fought, HP", s.hp)
                continue
            f = {tuple(map(float, l.split()[2:5])) for l in o if l.startswith("STG")}
            f = [q for q in f if x0 <= q[0] <= x1 and z0 <= q[2] <= z1]
            if not f:
                return True
            q = min(f, key=lambda q: math.dist(q, s.pos))
            d = math.dist(q[::2], s.pos[::2])
            if d > 3:
                k += not s.go(q[0], q[2], near=2.5, stop=lambda: s.fld != 4, limit=6)
            elif d > 1.7:
                s.hold(5, s.key(q[0] - s.pos[0], q[2] - s.pos[2]) or "UP")
            else:
                s.hold(2, s.key(q[0] - s.pos[0], q[2] - s.pos[2]) or "UP")
                s.press("A", 8)
        return False

    def wayout(s):
        """where the layer's way out is, once the block over it is broken"""
        for l in s.state():
            p = l.split()
            if l.startswith("OBJ") and p[3] == "1" and any(map(float, p[4:7])):
                return float(p[4]), float(p[6])

    def leave(s, n=60):
        """onto the way out, Yes, the layer's review, and on until Sora is free in the next room"""
        x, z = s.wayout()
        was = s.room
        s.brave = False
        for _ in range(4):
            s.go(x, z, near=0.4, stop=lambda: s.fld != 4)
            if s.fld == 4:
                break
            s.battle()
        s.shot("The way out")
        for i in range(n):
            s.state()
            if s.room not in s.hubs and s.room not in (None, was) and s.fld == 4:
                break
            if s.q:
                s.answer()
            s.press("A", 40)
            if i == 12:
                s.shot("The layer's review")
        else:
            raise Stop("no way out at %s" % ((x, z),))
        s.settle()

    def face(s, x, z, n=4):
        s.state()
        s.hold(n, s.key(x - s.pos[0], z - s.pos[2]) or "UP")
        s.hold(8)

    def talkto(s, x, z, d=1.3):
        s.state()
        a = math.atan2(s.pos[2] - z, s.pos[0] - x)
        for t in (0, 1, -1, 2, -2, 3):
            if s.go(x + d * math.cos(a + t * 0.8), z + d * math.sin(a + t * 0.8), y=s.pos[1]):
                break
        s.face(x, z)
        s.hold(4, "A")
        s.hold(30)

    def pic(s):
        """one more picture on the sheet"""
        s.ask("dump")
        s.hold(2)

    def examine(s, x, z, y=None, n=1200):
        """walk up to something from a side with a way to it, A, and on until Sora is free"""
        s.state()
        y = s.pos[1] if y is None else y
        for dx, dz in ((0, 1), (1, 0), (-1, 0), (0, -1)):
            if s.go(x + dx * 1.2, z + dz * 1.2, y=y, near=0.5):
                break
        s.at(x + dx, z + dz)
        s.face(x, z)
        s.press("A", 60)
        s.free(n)

    def map(s, x0=-22, x1=22, z0=-22, z1=22):
        """print the floor heights, a cell a unit: 0-9 A (10) B..., . for none, + a half more, @ Sora"""
        w = Walker(s, 26)
        w.args.mid = 0 if min(x0, z0) > -27 and max(x1, z1) < 27 else 1
        w.args.mid = (round((x0 + x1) / 2), round((z0 + z1) / 2)) if w.args.mid else (0, 0)
        w.look(True)
        h = w.levels().h
        print("x from %d" % x0)
        for z in range(z0, z1 + 1):
            row = ""
            for x in range(x0, x1 + 1):
                v = h.get((x * 2, z * 2), -1)
                c = "." if v < 0 else "0123456789ABCDEFGHIJK"[int(v + 0.1)] + ("+" if v % 1 > 0.3 and v % 1 < 0.9 else " ")
                row += "@ " if (round(s.pos[0]), round(s.pos[2])) == (x, z) else c.ljust(2)
            if row.strip(". "):
                print("%4d %s" % (z, row.rstrip(". ")))

    def status(s):
        s.say("HP %s/%s" % (s.hp, s.maxhp), "at", s.pos, "strikes", len(s.strikes), "hits taken", len(s.hits))


def picture(work):
    """The dumps (both screens of the DS) as one sheet, last.png: the newest eight, four in a row."""
    fs = sorted((work / "dump").glob("*.ppm"), key=lambda p: p.name)
    pics = [playtest.read_ppm(f.read_bytes()) for f in fs if not f.name.endswith("_one.ppm")][-8:]
    for p in fs:
        p.unlink()
    if not pics:
        return
    cols = min(4, len(pics))
    w, h, _ = pics[0]
    out = []
    for r in range(0, len(pics), cols):
        row = pics[r:r + cols]
        for y in range(h):
            line = b"".join(d[y * w * 3:(y + 1) * w * 3] for _, _, d in row)
            out.append(line.ljust(w * 3 * cols, b"\0"))
    (work / "last.png").write_bytes(playtest.write_png(w * cols, h * -(-len(pics) // cols), b"".join(out)))


def play(name, src, seed, work):
    d = WORK / name
    pre = json.loads((d / "steps.json").read_text()) if (d / "steps.json").exists() else None
    s = Fair(d / "start.sav", work, seed, pre)
    how = "ok"
    try:
        exec(compile(src, "plan", "exec"), {"s": s, "math": math, "Stop": Stop, "Dead": Dead})
    except Dead as x:
        how = "dead"
        s.say("DEAD", x)
    except Stop as x:
        how = "stop"
        s.say("STOP", x)
    except Exception:
        how = "stop"
        traceback.print_exc(limit=-3, file=sys.stdout)
    s.status() if how != "stop" or s.p.poll() is None else None
    if s.p.poll() is None:
        s.dead = False
        s.ask("dump")
        s.ask("hold 1 -")
    res = {"how": how, "hp": s.hp or 0, "goal": float(s.goal or 0), "frame": s.frame, "seed": seed}
    (work / "steps.json").write_text(json.dumps({"steps": s.steps, "shots": s.shots, "frame": s.frame}))
    s.quit()
    picture(work)
    shutil.copyfile(s.sav, work / "end.sav")
    s.sav.unlink()
    return res


def job(a):
    name, src, seed, quiet = a
    work = WORK / name / ("seed%d" % seed)
    work.mkdir(parents=True, exist_ok=True)
    if quiet:
        sys.stdout = open(work / "out.txt", "w")
    return play(name, src, seed, work)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("name")
    ap.add_argument("--save")
    ap.add_argument("--env", action="append", metavar="NAME=VALUE", help="with --save: a switch of the port for the whole script (KHR_FAST=2)")
    ap.add_argument("--code")
    ap.add_argument("-c", dest="line")
    ap.add_argument("--try", dest="trial", action="store_true")
    ap.add_argument("--seeds")
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--seed", type=int, default=1, help="the one seed when --seeds is not given")
    ap.add_argument("--take", metavar="SEED[:FRAME]", help="first keep a seed's play of the last call, up to a frame")
    ap.add_argument("--export", metavar="HEAD", help="write tools/input/NAME.txt with this comment")
    ap.add_argument("--shots", action="append", default=[], metavar="'FRAME LABEL'", help="with --export: more pictures")
    a = ap.parse_args()
    d = WORK / a.name
    d.mkdir(parents=True, exist_ok=True)
    if a.save:
        shutil.copyfile(a.save, d / "start.sav")
        (d / "steps.json").unlink(missing_ok=True)
        (d / "env.json").write_text(json.dumps(dict(e.split("=", 1) for e in a.env or [])))
    if a.take:
        i, _, cut = a.take.partition(":")
        j = json.loads((d / ("seed" + i) / "steps.json").read_text())
        cut = int(cut or j["frame"])
        j = {"steps": [x for x in j["steps"] if x[0] + x[1] <= cut], "shots": [x for x in j["shots"] if x[0] < cut], "frame": cut}
        (d / "steps.json").write_text(json.dumps(j))
    if a.export:
        j = json.loads((d / "steps.json").read_text())
        more = json.loads((d / "env.json").read_text()) if (d / "env.json").exists() else {}
        f = SimpleNamespace(env={**more, "KHR_TRACE_PLAYER": "10"}, warps=[], steps=j["steps"],
                            shots=[])
        mine = [(int(x.split()[0]), x.split(" ", 1)[1]) for x in a.shots]
        auto = [tuple(x) for x in j["shots"]]
        f.shots = sorted(mine + auto[-1:] + auto[:-1][:max(0, 7 - len(mine))])       # eight at most, the save's among them
        storybot.S.write(f, a.name, a.export.replace("\\n", "\n"), work=R / "tools" / "input")
        return
    src = Path(a.code).read_text() if a.code else a.line or ""
    if a.seeds:
        lo, _, hi = a.seeds.partition("-")
        seeds = range(int(lo), int(hi or lo) + 1)
        with ProcessPoolExecutor(a.jobs) as ex:
            rs = list(ex.map(job, [(a.name, src, i, True) for i in seeds]))
        rs.sort(key=lambda r: (r["how"] == "ok", r["goal"], r["hp"], -r["frame"]), reverse=True)
        for r in rs[:6]:
            print(r)
        print("ok %d, dead %d, stopped %d of %d" % (*(sum(r["how"] == h for r in rs) for h in ("ok", "dead", "stop")), len(rs)))
        best = rs[0]
        w = d / ("seed%d" % best["seed"])
        print((w / "out.txt").read_text()[-1500:])
    else:
        best = job((a.name, src, a.seed, False))
        w = d / ("seed%d" % a.seed)
    shutil.copyfile(w / "last.png", d / "last.png")
    if (w / "rounds.json").exists():
        shutil.move(w / "rounds.json", d / "rounds.json")
    if best["how"] == "ok" and not a.trial:
        shutil.copyfile(w / "steps.json", d / "steps.json")
        shutil.copyfile(w / "end.sav", d / "end.sav")
        print("kept to frame", best["frame"])


if __name__ == "__main__":
    main()
