#!/usr/bin/env python3
"""The port against an emulated DS (docs/port/oracle.md). Two comparisons at the play tests' `# shot` frames:

  replay   the DS draws the port's own frame: its registers, palettes, OAM, VRAM and geometry commands, dumped by the
           port, go to the DS's 2D and 3D hardware. Same input, so every pixel that differs is the port's drawing.
  follow   the ROM itself plays the input script from the same save, kept at the port's place by the game's own state;
           near each checkpoint its best matching frame is taken. What the game does, not only how it is drawn.

    python3 tools/oracle.py port [SCRIPT ...]      run the port's scripts, keep dumps, traces and saves (build/oracle/port)
    python3 tools/oracle.py replay [SCRIPT ...]    compare drawing; prints a line per frame
    python3 tools/oracle.py redraw [SCRIPT ...]    the dumped frames by this build's renderer (--soft: the reference), seconds
    python3 tools/oracle.py follow [SCRIPT ...]    compare play; --puppet, --god, --strong, --until FRAME
    python3 tools/oracle.py sound                  loudness, pitch, tempo and balance of a few passages
    python3 tools/oracle.py gallery                docs/generated/oracle/index.html (DS | port | difference)

Everything it writes is game data and stays under build/ and docs/generated/ (gitignored)."""
import argparse
import html
import json
import os
import shutil
import subprocess
import sys
import threading
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dsfollow  # noqa: E402
import dsoracle  # noqa: E402
import khrun  # noqa: E402
import playtest  # noqa: E402

REPO = Path(__file__).resolve().parent.parent
WORK = REPO / "build" / "oracle"
PORT = WORK / "port"
NEAR = 8  # frames either side of a checkpoint that are looked at


def shots_of(name):
    return dict(playtest.parse_shots((playtest.INPUT_DIR / (name + ".txt")).read_text()))


# ---------------------------------------------------------------- the port's side

def run_port(name, extra=None, out=None):
    """Run one script; dumps, state trace and save go to build/oracle/port/<name>. start.sav is the save it began with."""
    d = out or PORT / name
    d.mkdir(parents=True, exist_ok=True)
    script = playtest.INPUT_DIR / (name + ".txt")
    source = playtest.CHAIN[name]
    sav, start = d / "run.sav", d / "start.sav"
    start.unlink(missing_ok=True)
    if source:
        khrun.prepare_save(script, PORT / source / "run.sav", start)
    else:
        start.write_bytes(b"\xff" * 0x10000)
    shutil.copyfile(start, sav)
    if not source:
        sav.unlink()
    env = {"KHR_HEADLESS": "1", "KHR_SAVE": str(sav), "KHR_INPUT": "@" + str(script), "KHR_DUMP_DIR": str(d),
           "KHR_DUMP_FRAME": ",".join(str(f) for f in sorted(shots_of(name))), "KHR_DUMP_STATE": "1", "KHR_DUMP_GX": "8",
           "KHR_TRACE_SYNC": str(d / "sync.txt")}
    env.update(khrun.script_env(script))
    env.update(extra or {})
    p = subprocess.run(playtest.game_command("build/linux/khrevita", env, khrun.rom_path()), cwd=REPO,
                       capture_output=True, text=True, errors="replace")
    (d / "log.txt").write_text(p.stdout + p.stderr)
    return p.returncode


def cmd_port(names, jobs):
    names = playtest.resolve_scripts(names) if names else list(playtest.CHAIN)
    done = {n: threading.Event() for n in names}
    slots = threading.Semaphore(jobs)

    def go(n):
        source = playtest.CHAIN[n]
        if source:
            done[source].wait()
        with slots:
            code = run_port(n)
        done[n].set()
        print("%s: exit %d" % (n, code), flush=True)

    with ThreadPoolExecutor(len(names)) as ex:
        list(ex.map(go, names))


# ---------------------------------------------------------------- comparing

def compare(ds, port):
    """Numbers for one pair of pictures: pixels off by more than rounding (1 of 63), by more than 8, and the largest
    difference of the 8x8 blocks' means (0-255): texture sampling evens out there, a wrong or missing object does not."""
    d = dsoracle.difference(ds, port)
    pool = lambda a: a.astype(float).reshape(48, 8, 32, 8, 3).mean((1, 3))  # noqa: E731
    blocks = np.abs(pool(ds) - pool(port)).max(2)
    return {"off": int((d > 1).sum()), "far": int((d > 8).sum()), "block": round(float(blocks.max()), 1)}


def write_picture(path, ds, port):
    d = np.minimum(dsoracle.difference(ds, port) * 4, 255).astype(np.uint8)
    path.parent.mkdir(parents=True, exist_ok=True)
    Image.fromarray(np.hstack([ds, port, np.repeat(d[:, :, None], 3, 2)])).save(path)


def cmd_replay(names, jobs):
    def go(name):
        r, rows, d = dsoracle.Replayer(), {}, PORT / name
        for frame, label in sorted(shots_of(name).items()):
            state = d / ("state_%05d.bin" % frame)
            if not state.exists():
                continue
            gx = d / ("gx_%05d.bin" % frame)
            ds = r.draw(state.read_bytes(), dsoracle.read_lists(gx) if gx.exists() else [])
            port = dsoracle.read_ppm(d / ("frame_%05d.ppm" % frame))
            rows[frame] = dict(compare(ds, port), label=label)
            write_picture(WORK / "replay" / name / ("%05d.png" % frame), ds, port)
        r.ds.close()
        (WORK / "replay" / (name + ".json")).write_text(json.dumps(rows, indent=1))
        return name, rows

    with ThreadPoolExecutor(jobs) as ex:
        for name, rows in ex.map(go, [n for n in names or playtest.CHAIN if (PORT / n).exists()]):
            for f, r in rows.items():
                print("%-20s %6d  off %5d  far %5d  block %5.1f  %s" % (name, f, r["off"], r["far"], r["block"], r["label"]))


def cmd_redraw(names, jobs, tag, soft):
    """The dumped frames drawn again by build/linux/draw_replay, against the DS's pictures of the last replay. Prints the
    frames whose numbers changed since that replay, and the sums."""
    names = [n for n in names or playtest.CHAIN if (WORK / "replay" / (n + ".json")).exists()]
    out = WORK / "redraw" / tag

    def go(name):
        d, rows = PORT / name, json.loads((WORK / "replay" / (name + ".json")).read_text())
        (out / name).mkdir(parents=True, exist_ok=True)
        gone = [f for f in rows if not (d / ("gx_%05d.bin" % int(f))).exists()]
        jobs_in = "".join("%s %s %s\n" % (d / ("state_%05d.bin" % int(f)), d / ("gx_%05d.bin" % int(f)),
                                          out / name / ("%05d.ppm" % int(f))) for f in rows if f not in gone)
        switches = {k: v for k, v in os.environ.items() if k.startswith("KHR_3D")}
        p = subprocess.run(playtest.game_command("build/linux/draw_replay", switches, "soft" if soft else "gl"),
                           input=jobs_in, capture_output=True, text=True, check=True)
        (out / (name + ".txt")).write_text(p.stdout)
        new = {}
        for f in rows:
            if f in gone:
                continue
            ds = np.array(Image.open(WORK / "replay" / name / ("%05d.png" % int(f))))[:, :256]
            new[f] = dict(compare(ds, dsoracle.read_ppm(out / name / ("%05d.ppm" % int(f)))), label=rows[f]["label"])
        (out / (name + ".json")).write_text(json.dumps(new, indent=1))
        return name, rows, new

    total = {k: [0, 0] for k in ("off", "far")}
    with ThreadPoolExecutor(jobs) as ex:
        for name, rows, new in ex.map(go, names):
            for f, r in new.items():
                for k in total:
                    total[k][0] += rows[f][k]
                    total[k][1] += r[k]
                if any(rows[f][k] != r[k] for k in ("off", "far", "block")):
                    print("%-20s %6s  off %5d -> %5d  far %5d -> %5d  block %5.1f -> %5.1f  %s" % (
                        name, f, rows[f]["off"], r["off"], rows[f]["far"], r["far"], rows[f]["block"], r["block"], r["label"]))
    print("all: off %d -> %d, far %d -> %d" % (*total["off"], *total["far"]))


def follow(name, until=None, on_frame=None, log=None, run=None, **hands):
    """Play a script on the DS; returns {frame: result} and the Follower. on_frame(follower) is called every DS frame.
    run: the port's run to follow (build/oracle/port/<name>); another one has no checkpoints."""
    d, shots, best = run or PORT / name, {} if run else shots_of(name), {}
    env = khrun.script_env(playtest.INPUT_DIR / (name + ".txt"))
    cheats = env.get("KHR_CHEAT", "")
    hands["warps"] = dsfollow.warps_of(env)
    for key in ("god", "strong"):
        hands[key] = hands.get(key) or key in cheats
    trace = dsfollow.read_trace(d / "sync.txt")
    end = min(until or max(shots, default=0) + NEAR, max(trace))
    pictures = {f: dsoracle.read_ppm(d / ("frame_%05d.ppm" % f)) for f in shots if f <= end}
    ds = dsoracle.DS(d / "start.sav")
    fo = dsfollow.Follower(ds, dsfollow.Script(playtest.INPUT_DIR / (name + ".txt")), trace, log=log, **hands)
    fo.stops |= {f - NEAR - 6 for f in pictures}
    moved, last = 0, 0
    fo.speed, turn = {}, None  # place -> turns of the main loop, the DS's frames and the port's for them
    while fo.at < end:
        close = [f for f in pictures if abs(f - fo.at) <= NEAR]
        ahead = close or any(0 < f - fo.at <= NEAR + 4 for f in pictures)  # its 3D is drawn a frame before it shows
        picture = fo.step(look=bool(ahead))
        s = fo.state
        now = (ds.frame, fo.at, s.ticks, (s.scene, s.session))
        if turn is None or now[2] != turn[2]:
            if turn and now[2] == turn[2] + 1 and now[3] == turn[3] and 0 < now[1] - turn[1] <= 8 and now[0] - turn[0] <= 8:
                t = fo.speed.setdefault(now[3], [0, 0, 0])
                for i, v in enumerate((1, now[0] - turn[0], now[1] - turn[1])):
                    t[i] += v
            turn = now
        if on_frame:
            on_frame(fo)
        for f in close if picture is not None else ():
            m = float(np.abs(picture.astype(int) - pictures[f]).mean())
            if f not in best or m < best[f][0]:
                best[f] = (m, picture, ds.frame, fo.at)
        if fo.at > last:
            last, moved = fo.at, ds.frame
        elif ds.frame - moved > 6000:
            if log:
                log("DS %d: given up at script %d, the DS is at %s" % (ds.frame, fo.at, dsfollow.place(fo.state)))
            break
    rows = {}
    if run:
        return rows, fo
    for f, (m, picture, frame, at) in sorted(best.items()):
        rows[f] = dict(compare(picture, pictures[f]), label=shots[f], ds_frame=frame, at=at)
        write_picture(WORK / "follow" / name / ("%05d.png" % f), picture, pictures[f])
    (WORK / "follow").mkdir(parents=True, exist_ok=True)
    (WORK / "follow" / (name + ".json")).write_text(json.dumps(rows, indent=1))
    ds.save(WORK / "follow" / (name + ".sav"))
    return rows, fo


def cmd_follow(names, jobs, until, verbose, **hands):
    def go(name):
        lines = []
        rows, fo = follow(name, until, log=(lambda s: print(name, s, flush=True)) if verbose else lines.append, **hands)
        fo.ds.close()
        (WORK / "follow" / (name + ".log")).write_text("\n".join(lines) + "\n")
        return name, rows, fo

    with ThreadPoolExecutor(jobs) as ex:
        for name, rows, fo in ex.map(go, names):
            for f, r in rows.items():
                print("%-20s %6d  DS %6d  off %5d  far %5d  block %5.1f  %s" % (
                    name, f, r["ds_frame"], r["off"], r["far"], r["block"], r["label"]))
            print("%-20s got to %d of %d" % (name, fo.at, fo.last_frame), flush=True)
            for (scene, session), (turns, a, b) in sorted(fo.speed.items(), key=str):
                print("%-20s scene %s session state %s: %d turns, %.1f a second on the DS, %.1f in the port" % (
                    name, scene, session, turns, 59.8261 * turns / a, 59.8261 * turns / b))


# ---------------------------------------------------------------- sound

SOUNDS = [("newgame_to_field", 1100, 1680, "Title music"), ("traverse7", 2440, 2840, "First District (field)"),
          ("traverse7", 2850, 3100, "First District: a swing, the portal's Examine"),
          ("traverse7", 3700, 4700, "A system sector: its music and a fight")]


def read_wav(path):
    """(rate, float array of shape (frames, 2))"""
    b = Path(path).read_bytes()
    rate = int.from_bytes(b[24:28], "little")
    data = np.frombuffer(b[44:44 + (len(b) - 44) // 4 * 4], "<i2").reshape(-1, 2)
    return rate, data.astype(float)


def resample(x, src, dst):
    """Band-limited (by the spectrum), so that neither side loses treble."""
    n = int(len(x) * dst / src)
    f = np.fft.rfft(x, axis=0)[:n // 2 + 1]
    f = np.pad(f, ((0, max(0, n // 2 + 1 - len(f))), (0, 0)))
    return np.fft.irfft(f, n, axis=0) * (n / len(x))


def spectrum(x, rate):
    """Mean power on a grid of 1/20 semitones from 60 Hz to 8 kHz."""
    size = 16384
    win = np.hanning(size)
    frames = [np.abs(np.fft.rfft(x[i:i + size] * win)) ** 2 for i in range(0, len(x) - size, size // 2)]
    p = np.mean(frames, 0)
    grid = 60 * 2 ** (np.arange(0, 1690) / 240)
    return np.interp(grid, np.fft.rfftfreq(size, 1 / rate), p)


def compare_sound(ds, port, rate):
    """ds and port at one rate. Loudness (dB, port minus DS) of each side, the pitch between them in cents, how far apart
    they start (ms), how much faster the port plays (%), and the balance by octave (dB)."""
    n = min(len(ds), len(port))
    db = lambda x: 10 * np.log10(np.mean(x ** 2) + 1e-9)  # noqa: E731
    out = {"loud_l": db(port[:n, 0]) - db(ds[:n, 0]), "loud_r": db(port[:n, 1]) - db(ds[:n, 1])}
    a, b = spectrum(ds.mean(1), rate), spectrum(port.mean(1), rate)
    la, lb = np.log(a + a.max() * 1e-6), np.log(b + b.max() * 1e-6)
    la, lb = (v - np.convolve(v, np.ones(121) / 121, "same") for v in (la, lb))
    score = {k: float(np.corrcoef(la[260:-260], np.roll(lb, -k)[260:-260])[0, 1]) for k in range(-250, 251)}
    best = max(score, key=score.get)
    out["cents"], out["alike"] = best * 5, score[best]
    # tempo: how the level changes in 24 bands every 10 ms; the lag of the first and of the last third
    def changes(x):
        size, step = 1024, rate // 100
        t = x.mean(1)
        e = np.array([np.abs(np.fft.rfft(t[i:i + size] * np.hanning(size))) for i in range(0, len(t) - size, step)])
        cuts = np.unique(np.geomspace(2, size // 2, 25).astype(int))
        e = np.log(np.stack([e[:, lo:hi].sum(1) for lo, hi in zip(cuts, cuts[1:])], 1) + 300)
        d = np.diff(e, axis=0)
        return d - d.mean(0)

    ra, rb = changes(ds[:n]), changes(port[:n])
    third = len(ra) // 3

    def lag(start, most=100):
        best = (-1, 0)
        for k in range(-most, most + 1):
            lo, hi = max(start, start + k, 0), min(start + third, start + third + k, len(ra), len(rb))
            p, q = ra[lo - k:hi - k] if lo - k >= 0 else ra[:0], rb[lo:hi]
            m = min(len(p), len(q))
            if m > third // 2:
                p, q = p[:m], q[:m]
                best = max(best, (float((p * q).sum() / np.sqrt((p * p).sum() * (q * q).sum() + 1e-9)), k))
        return best

    (sure1, first), (sure2, last) = lag(0), lag(len(ra) - third)
    out["start_ms"], out["tempo_sure"] = first * 10, min(sure1, sure2)
    out["faster_pct"] = -100.0 * (last - first) / (len(ra) - third)
    edges = [60, 125, 250, 500, 1000, 2000, 4000, 8000]
    grid = 60 * 2 ** (np.arange(0, 1690) / 240)
    out["octaves"] = [round(float(10 * np.log10(b[(grid >= lo) & (grid < hi)].sum() / a[(grid >= lo) & (grid < hi)].sum())), 1)
                      for lo, hi in zip(edges, edges[1:])]
    return {k: round(float(v), 2) if isinstance(v, float) else v for k, v in out.items()}


def cmd_sound():
    d = WORK / "sound"
    d.mkdir(parents=True, exist_ok=True)
    for i, (name, a, b, label) in enumerate(SOUNDS):
        pw, dw = d / ("%d_port.wav" % i), d / ("%d_ds.wav" % i)
        run_port(name, {"KHR_SOUND_WAV": str(pw), "KHR_SOUND_WAV_FRAMES": "%d-%d" % (a, b), "KHR_DUMP_FRAME": str(b + 10),
                        "KHR_FAST": "2"}, d / "run")  # the DS's cycles per VBlank
        on = [False]

        def record(fo):
            if not on[0] and fo.at >= a and not fo.ahead:
                fo.ds.wav(dw)
                on[0] = True

        _, fo = follow(name, b, on_frame=record, run=d / "run")
        fo.ds.wav(None)
        fo.ds.close()
        (rp, port), (rd, ds) = read_wav(pw), read_wav(dw)
        r = compare_sound(resample(ds, rd, 32000), resample(port, rp, 32000), 32000)
        print("%s (%s %d-%d): port %.2f s, DS %.2f s\n    %s" % (label, name, a, b, len(port) / rp, len(ds) / rd, r), flush=True)


# ---------------------------------------------------------------- the gallery

PAGE = """<!doctype html><meta charset=utf-8><title>khReVita: DS and port</title>
<style>body{font:14px sans-serif;background:#181a20;color:#ddd;margin:16px}figure{display:inline-block;margin:6px;vertical-align:top}
img{width:768px;image-rendering:pixelated;display:block}figcaption{max-width:768px}h2{margin:24px 0 4px}a{color:#9cf}</style>
<h1>DS (emulated) | port | difference (x4)</h1><p>play: the ROM played the same script. drawing: the DS drew the port's own frame.
off: pixels more than 1/63 apart; far: more than 8/63; block: the largest difference of an 8x8 block's mean (0-255).</p>"""


def cmd_gallery():
    # with the main checkout's galleries, whichever worktree this runs in
    common = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"], cwd=REPO,
                            capture_output=True, text=True, check=True).stdout.strip()
    out = Path(common).parent / "docs" / "generated" / "oracle"
    out.mkdir(parents=True, exist_ok=True)
    page, count = [PAGE], 0
    for name in playtest.CHAIN:
        cells = []
        for kind, title in (("follow", "play"), ("replay", "drawing")):
            rows = WORK / kind / (name + ".json")
            for f, r in (json.loads(rows.read_text()) if rows.exists() else {}).items():
                src = WORK / kind / name / ("%05d.png" % int(f))
                fn = "%s_%s_%05d.png" % (name, title, int(f))
                shutil.copyfile(src, out / fn)
                cells.append((int(f), title, "<figure><img loading=lazy src='%s'><figcaption>%s %s, %s: %s (off %d, far %d, block %.0f)"
                              "</figcaption></figure>" % (fn, name, f, title, html.escape(r["label"]), r["off"], r["far"], r["block"])))
        if cells:
            page.append("<h2 id=%s>%s</h2>" % (name, name))
            page += [c for _, _, c in sorted(cells)]
            count += len(cells)
    (out / "index.html").write_text("\n".join(page))
    print("%d pictures: %s" % (count, out / "index.html"))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("what", choices=["port", "replay", "redraw", "follow", "sound", "gallery"])
    ap.add_argument("scripts", nargs="*", choices=[[], *playtest.CHAIN], metavar="SCRIPT")
    ap.add_argument("--jobs", type=int, default=3)
    ap.add_argument("--until", type=int, help="follow: stop at this script frame")
    ap.add_argument("--puppet", action="store_true", help="follow: put Sora where the port's stands (not a play-through)")
    ap.add_argument("--god", action="store_true", help="follow: Sora loses no HP (KHR_CHEAT, patched into the DS)")
    ap.add_argument("--strong", action="store_true", help="follow: his hits do 50 times the damage (likewise)")
    ap.add_argument("--soft", action="store_true", help="redraw: the software reference, not GL")
    ap.add_argument("--tag", default="now", help="redraw: the pictures go to build/oracle/redraw/TAG")
    ap.add_argument("-v", "--verbose", action="store_true", help="follow: say where the script's clock was moved")
    a = ap.parse_args()
    if a.what == "port":
        cmd_port(a.scripts, a.jobs)
    elif a.what == "replay":
        cmd_replay(a.scripts, a.jobs)
    elif a.what == "redraw":
        cmd_redraw(a.scripts, a.jobs, a.tag, a.soft)
    elif a.what == "follow":
        cmd_follow(a.scripts or list(playtest.CHAIN), a.jobs, a.until, a.verbose, puppet=a.puppet, god=a.god, strong=a.strong)
    elif a.what == "sound":
        cmd_sound()
    else:
        cmd_gallery()


if __name__ == "__main__":
    main()
