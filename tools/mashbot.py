#!/usr/bin/env python3
"""Random but repeatable button mashing over many saves, watched for crashes, hangs and blank screens.

    tools/container.sh run python3 tools/mashbot.py --out build/mash [--saves traverse5 islands ...] [--seeds 1-4]
        [--frames 20000] [--jobs 4] [--build build/linux/khrevita] [--hotkeys] [--sticks] [--looks]

Each run loads a save (build/saves/NAME.sav, slot 1) in a live session (tools/storybot.py) and does what an impatient player does: walks,
jumps, attacks, uses and turns the deck's commands, opens and closes the pause menu, the map and the matrices at any moment (in the
air, in a finish command, at a door, as a room loads), touches the lower screen, skips talks with START or A. Warps put Sora at
doors, triggers, objects and enemies, so that a run sees much of the place. The seed picks the cheats: none, god, god and strong, or
god and clock (overclocks and finish commands). A line per run says how it ended:
  ok      Sora moves in a field at the end (or after some B and A)
  odd     he does not: look at OUT/NAME_SEED/last_*.ppm
  stop    the game ended: its last lines are in OUT/NAME_SEED/log.txt
  hang    no answer for two minutes
  blank   both screens of one colour for more than 900 frames
With --hotkeys the right stick is flicked too, with and without Select (every hot key there is), R is held for long stretches as a player
going through a talk does, and the settings menu is opened and mashed, all by KHR_HOST_INPUT (OUT/NAME_SEED/host.txt). Other switches
come from the environment (KHR_WIDE=2 KHR_RENDER2D=gpu KHR_INTERP=1: widescreen, drawn as in a window).
With --sticks the right stick is the camera (docs/port/layouts.md) and turns it now and then through the whole run, and photo mode is opened at
any moment. With both the hot keys are pushed as they are then, with Select held: on the stick and on the D-pad, photo mode among them.
With --looks the seed also picks how it is shown (LOOKS: field view, HUD and talk text sizes, the minimap's place, the menus), in the run's
settings.txt, and every frame is drawn, so that the drawing's own code is run too (KHR_WIDE=2 KHR_RENDER2D=gpu unless set otherwise).
OUT/NAME_SEED/run.txt is the run as an input script: it plays the same without this tool. Pictures are game data."""
import argparse
import contextlib
import os
import random
import signal
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import blankcheck  # noqa: E402
import khrun  # noqa: E402
import storybot  # noqa: E402

R = khrun.REPO
CHEATS = ["", "god", "god,strong", "god,clock"]
DIRS = ["UP", "DOWN", "LEFT", "RIGHT"]


STICKS = {'KHR_WIDE': '2', 'KHR_RENDER2D': 'gpu',  # photo mode needs the picture that the GPU makes
          'KHR_HOST_INPUT': '1800-9999999/190*60 RS@127,0;1870-9999999/310*50 RS@-60,-90;1950-9999999/530*80 RS@20,127;'
                            '1990-9999999/770*9 SELECT+RIGHT;2010-9999999/970*9 SELECT'}


class Blank(Exception):
    pass


class Mash:
    def __init__(self, s, seed, frames, sticks=False):
        self.sticks, self.photos = sticks, random.Random(str(seed) + ' photos')
        self.s, self.r, self.end = s, random.Random(seed), s.frame + frames
        self.blanks = 0
        self.count, self.blank, self.rooms, self.last_dump = {}, None, set(), 0

    def tap(self, k, wait=None, held=None):
        r = self.r
        self.s.hold(held or r.choice((2, 3, 4, 8)), k)
        self.s.hold(wait if wait is not None else r.choice((1, 4, 8, 14, 26, 40)))

    def look(self):
        """now and then a picture: is it blank?"""
        s = self.s
        if s.frame - self.last_dump < 300:
            return
        self.last_dump = s.frame
        s.ask('dump')
        s.hold(2)
        seen = blankcheck.collect(s.dump)
        if seen and all(seen.values()):
            self.blank, self.blanks = self.blank or s.frame, self.blanks + 1
            if s.frame - self.blank > 900 and self.blanks > 3:
                raise Blank('blank from %d to %d %s' % (self.blank, s.frame, list(seen.values())[-1]))
        elif seen:
            self.blank, self.blanks = None, 0

    def place(self):
        """a warp to something, or none"""
        s, r = self.s, self.r
        o = s.state(True)
        if s.fld != 4 or not s.pos or s.frame - s.posf > 12:  # in a turn battle a warp would wait for the field and leave it white
            return
        if s.room is not None:
            self.rooms.add(s.room)
        k = r.random()
        if k < .3 and any(l.startswith('TGT') and 'locked 0' in l for l in o):
            s.spec('%d:fight' % (s.frame + 1))
        elif k < .5 and s.trig:
            t = r.choice([a for a in sorted(s.trig.items()) if any(a[1][0])] or [(0, ((s.pos[0], s.pos[1], s.pos[2]),))])[1][0]
            s.warp(t[0], t[1] + .3, t[2], r.choice((1, 10, 30)))
        elif k < .75:
            at = sorted({tuple(map(float, l.split()[4:7])) for l in o if l.startswith('OBJ')} - {(0.0, 0.0, 0.0)})
            if at:
                x, y, z = r.choice(at)
                a, b = r.choice(((0, 1), (1, 0), (-1, 0), (0, -1)))
                s.warp(x + a * 1.2, y + .3, z + b * 1.2, 3)
                s.state()
                s.hold(8, s.key(-a, -b))
                self.tap('A')
        elif k < .9:
            d = s.doors.open()
            if d:
                c, m = r.choice([d[g] for g in sorted(d)])
                s.warp(c[0] + m[0] * 1.6, c[1] + .5, c[2] + m[1] * 1.6, 4)
                s.hold(r.choice((10, 20, 40, 60)), s.key(-m[0], -m[1]))

    def walk(self):
        for _ in range(self.r.randint(1, 5)):
            k = self.r.choice(DIRS)
            self.s.hold(self.r.randint(5, 50), k)
            if self.r.random() < .5:
                self.tap(k + '+' + self.r.choice('ABY'), 4)

    def fight(self):
        for _ in range(self.r.randint(5, 25)):
            self.tap(self.r.choices(['A', 'X', 'Y', 'B', 'L', 'R', 'L+X', 'R+A', 'UP+A', 'DOWN+Y', 'SELECT'],
                                    [12, 6, 4, 4, 2, 2, 2, 2, 2, 1, .5])[0])

    def menu(self):
        """the pause menu, at once or in the middle of something"""
        r = self.r
        if r.random() < .7:
            self.s.hold(r.randint(1, 12), r.choice(['B', 'A', 'X', 'Y', 'UP+B', 'LEFT+A', 'R', 'L']))
            self.s.hold(r.randint(1, 20), r.choice(['-', 'UP', 'LEFT']))
        self.tap('START', r.choice((2, 10, 30, 60)))
        for _ in range(r.choice((0, 1, 4, 12, 30))):
            self.tap(r.choices(['A', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'B', 'X', 'Y', 'L', 'R', 'SELECT', 'START'],
                               [9, 4, 6, 4, 4, 3, 2, 2, 1, 1, 1, .7])[0], r.choice((4, 14, 26, 40)))
            self.look()
        for _ in range(r.choice((0, 3, 8))):
            self.tap('B', 14)

    def touch(self):
        for _ in range(self.r.randint(1, 6)):
            self.tap('TOUCH@%d,%d' % (self.r.randrange(256), self.r.randrange(192)))

    def talk(self):
        """an event, a menu or a load: A, sometimes START and its Skip, sometimes anything"""
        r, k = self.r, self.r.random()
        if k < .6:
            for _ in range(r.randint(2, 12)):
                self.tap('A')
        elif k < .8:
            self.tap('START', r.choice((4, 20, 40)))
            for d in r.choice((('A',), ('UP', 'A'), ('DOWN', 'A'), ('LEFT', 'A'), ('START',), ('B', 'A'))):
                self.tap(d, r.choice((4, 20)))
        elif k < .9:
            for _ in range(6):
                self.tap('B', 8)
        else:
            for _ in range(8):
                self.tap(r.choice(DIRS + ['A', 'A', 'B', 'X', 'Y', 'START', 'L', 'R']))

    def run(self):
        s, r = self.s, self.r
        while s.frame < self.end:
            s.state()
            if s.fld == 4:
                if r.random() < .5:
                    self.place()
                a = r.choices([self.walk, self.fight, self.menu, self.touch, self.talk], [3, 5, 4, .7, 2])[0]
            else:
                a = r.choices([self.talk, self.menu, self.touch], [8, .7, .5])[0]
            self.count[a.__name__] = self.count.get(a.__name__, 0) + 1
            a()
            if self.sticks and self.photos.random() < .3:
                n = self.photos.randint(5, 200)
                s.env['KHR_PHOTO'] = '+'.join(filter(None, (s.env.get('KHR_PHOTO'), '%d:%d' % (s.frame + 1, n))))
                s.ask('photo %d' % n)
                s.hold(self.photos.choice((1, 6, 12, 40)))
            self.look()
        # does it still play?
        for i in range(60):
            if s.can():
                return 'ok'
            if s.fld == 8:  # an event: A until it ends (not once more: that would talk again), now and then START and its Skip
                for k in ('A', 'A', 'UP', 'A', 'A') if i % 4 else ('START', 'DOWN', 'A'):
                    self.tap(k, 26, 4)
                    s.state()
                    if s.fld == 4:
                        break
                continue
            for k in ('B', 'B', 'A', 'A', 'UP', 'A') if i % 3 else ('A', 'START', 'A', 'B'):
                self.tap(k, 26, 4)
            if i % 8 == 7 and s.fld != 4:
                self.tap('RIGHT', 26, 4)
                self.tap('B', 26, 4)
            self.look()
        return 'odd'


def hotkeys(seed, frames, path, sticks=False):
    """The player's own buttons for a run, as a script of host polls: flicks of the right stick, R held, the settings menu"""
    r, at, lines = random.Random(seed), 2500, []
    while at < frames + 3000:
        at += r.randint(20, 400)
        k = r.random()
        if k < .7:
            flick, held = r.choice(('RS_UP', 'RS_DOWN', 'RS_LEFT', 'RS_RIGHT')), r.randint(2, 12)
            if r.random() < .6:
                lines.append('%d-%d SELECT' % (at, at + held + 8))
                at += 4
            lines.append('%d-%d %s' % (at, at + held, flick))
            at += held + 8
        elif k < .95:
            held = r.randint(10, 500)
            lines.append('%d-%d R' % (at, at + held))
            at += held
        else:
            lines.append('%d-%d START+SELECT' % (at, at + 4))
            at += 10
            for _ in range(r.randint(3, 25)):  # (never A: it might choose "Quit game")
                lines.append('%d-%d %s' % (at, at + 2, r.choice(('UP', 'DOWN', 'LEFT', 'RIGHT'))))
                at += r.randint(4, 10)
            lines.append('%d-%d START' % (at, at + 2))
            at += 8
    if sticks:  # the stick alone is the camera then: its four hot keys are on Select + D-pad (the flicks above without Select turn it)
        at, more = 2600, random.Random(seed + ' pad')
        while at < frames + 3000:
            at += more.randint(150, 900)
            lines += ['%d-%d SELECT' % (at, at + 14), '%d-%d %s' % (at + 4, at + 10, more.choice(DIRS))]
        lines += STICKS['KHR_HOST_INPUT'].split(';')
        lines.append('3000-9999999/700*3 START')  # closes the settings menu where two of these made its chord by chance
    path.write_text('\n'.join(lines) + '\n')


LOOKS = {  # settings.txt's keys (docs/port/layouts.md) and what a run may have there
    'view': ('wide', 'wide', 'wide', '43', '43side', 'stretch'), 'hud': ('edges', 'edges', 'edges', 'middle'), 'hud_size': ('large', 'xl', 'xl', 'normal'),
    'talk_text': ('large', 'large', 'normal'), 'minimap': ('1', '1', '1', '0'), 'minimap_talk': ('1', '0'), 'menus': ('one', 'one', 'side', 'big'),
    'swap': ('0', '0', '1'), 'fps': ('0', '1', '2', '3', '4'), 'overlay_pos_field': (None, None, '40,300', '700,330', '-20,-20', '400,200')}


def looks(seed):
    r = random.Random(seed + ' looks')
    picked = [(k, r.choice(LOOKS[k])) for k in LOOKS]
    return ''.join('%s=%s\n' % kv for kv in picked if kv[1] is not None)


def one(name, seed, frames, work, build, keys, sticks=False, look=False):
    cheat = CHEATS[seed % 4]
    env = {'KHR_CHEAT': cheat}
    if sticks or look:
        settings = Path(work) / 'settings.txt'
        settings.write_text(('stick_camera=1\nstick_right=view\nstick_down=photo\n' if sticks else '') + (looks('%s/%d' % (name, seed)) if look else 'menus=one\n'))
        env.update(STICKS if sticks else {}, KHR_SETTINGS=str(settings.resolve()))
    if look:
        env.update({k: v for k, v in (('KHR_WIDE', '2'), ('KHR_RENDER2D', 'gpu'), ('KHR_TRACE_HUD', '1')) if k not in os.environ})
    if keys:
        hotkeys('%s/%d' % (name, seed), frames, Path(work) / 'host.txt', sticks)
        env['KHR_HOST_INPUT'] = '@' + str((Path(work) / 'host.txt').resolve())
    s = storybot.S(R / 'build/saves' / (name + '.sav'), env, work=work, build=build)
    m, how = None, ''
    try:
        s.title()
        m = Mash(s, '%s/%d' % (name, seed), frames, sticks)
        how = m.run()
    except storybot.Stop as x:
        how = 'stop ' + str(x)
    except Blank as x:
        how = str(x)
    if s.p.poll() == 0 and 'soft reset' in (Path(work) / 'log.txt').read_text(errors='replace')[-300:]:
        how = 'title (the save menu\'s Title Screen: a headless run ends there)'
    if s.p.poll() is None:
        for i in range(3):
            s.ask('dump')
            s.hold(40)
        for i, f in enumerate(sorted(f for f in s.dump.glob('frame_*.ppm') if 'one' not in f.stem)[-3:]):
            f.rename(Path(work) / ('last_%d.ppm' % i))
    for f in s.dump.glob('frame_*'):
        f.unlink()
    s.write('run', '%s seed %d, tools/mashbot.py' % (name, seed), work)
    s.quit()
    s.sav.unlink(missing_ok=True)
    return how, 'frames %d room %s fld %s rooms %s %s' % (s.frame, s.room, s.fld, sorted(m.rooms if m else []), m and m.count)


def child(args):
    work = Path(args.out) / ('%s_%s' % (args.saves[0], args.seeds))
    work.mkdir(parents=True, exist_ok=True)
    with open(work / 'say.txt', 'w') as f, contextlib.redirect_stdout(f):
        how, what = one(args.saves[0], int(args.seeds), args.frames, work, args.build, args.hotkeys, args.sticks, args.looks)
    print('RESULT', how, '|', what)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--out', required=True)
    ap.add_argument('--saves', nargs='+')
    ap.add_argument('--seeds', default='1-4')
    ap.add_argument('--frames', type=int, default=20000)
    ap.add_argument('--jobs', type=int, default=4)
    ap.add_argument('--build', default='build/linux/khrevita')
    ap.add_argument('--sticks', action='store_true')
    ap.add_argument('--hotkeys', action='store_true')
    ap.add_argument('--looks', action='store_true')
    ap.add_argument('--child', action='store_true')
    args = ap.parse_args()
    if args.child:
        return child(args)
    a, _, b = args.seeds.partition('-')
    saves = args.saves or sorted(f.stem for f in (R / 'build/saves').glob('*.sav'))
    Path(args.out).mkdir(parents=True, exist_ok=True)

    def go(job):
        name, seed = job
        p = subprocess.Popen([sys.executable, __file__, '--child', '--out', args.out, '--saves', name, '--seeds', str(seed), '--frames',
                              str(args.frames), '--build', args.build] + ['--hotkeys'] * args.hotkeys + ['--sticks'] * args.sticks + ['--looks'] * args.looks, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, start_new_session=True)
        try:
            out = p.communicate(timeout=120 + args.frames / (8 if args.looks else 40))[0]
        except subprocess.TimeoutExpired:
            os.killpg(p.pid, signal.SIGKILL)
            p.communicate()
            out = 'RESULT hang |'
        got = [l for l in out.splitlines() if l.startswith('RESULT')]
        print('%-20s %3d %s' % (name, seed, got[-1][7:] if got else 'TOOL ' + out[-600:]), flush=True)

    with ThreadPoolExecutor(args.jobs) as ex:
        list(ex.map(go, [(n, i) for i in range(int(a), int(b or a) + 1) for n in saves]))


if __name__ == '__main__':
    main()
