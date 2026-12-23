#!/usr/bin/env python3
"""The Vita's battery test (docs/port/vita.md "Battery"): the same scripted scene under each step of a list.

    python3 tools/battery_test.py start [--steps LIST] [--minutes N]   # Vita on, at its home screen
    python3 tools/battery_test.py table                                # the result, at any time
    python3 tools/battery_test.py end                                  # back to a normal start (env.txt)

LIST: steps by commas, the parts of a step joined by '/'. Default: the four power modes.
    sharp, auto, sharp-saver, saver      a power mode (performance: locked at 444/222, for comparison)
    333/111                              fixed clocks: CPU 333 or 444, GPU 55, 83, 111, 166 or 222
    menu                                 the settings menu, still: the screen and the system by themselves
then, if wanted: 60 or 30 (pictures a second), 1x, 2x or max (3D sharpness), 12m (just that many minutes).
    start --steps sharp,auto,saver,333/111/60,333/55/30,444/222/60/2x,menu/6m --minutes 8

`start` uploads the scene's script and an env.txt that asks for the test and launches khReVita. The game loads its
field by itself (about 40 s); then unplug the charger and leave the console alone: nothing is measured before it is
unplugged. Each step ends as soon as its figure is good to 5 %, after 6 minutes at the earliest and --minutes (20)
plus one at the latest; the app closes when all are done. The test plays from a save of its own
(ux0:data/khrevita/test.sav), never the player's. Standard library only."""
import argparse
import ftplib
import io
import re
import sys

import vita_deploy as vita

DATA = vita.DATA
SCRIPT = """1700-1705       A           # title screen: CONTINUE
2000-2003       A           # slot 1 (Traverse Town: First District)
2100-2103       LEFT        #   Yes
2140-2143       A
2400-2482       RIGHT
2620-9999999/360*180   LEFT   # to and fro along the plaza, for ever
2800-9999999/360*180   RIGHT
"""
NORMAL = """# khReVita: optional KEY=VALUE switches (docs/port/vita.md). Empty: a normal hand-played start
# (real clock, render thread, widescreen fields, sound, settings from settings.txt).
"""


MODES = ("sharp", "auto", "sharp-saver", "saver", "performance")
STEPS = ",".join(MODES[:4])


LEAST = 5


def step_minutes(step: str, minutes: int) -> tuple[int, int]:
    """The least and the most minutes a step takes; ValueError when it is none (the rules are khr_battery.c's)."""
    first, *rest = step.split("/")
    if first not in MODES + ("menu",):
        if first not in ("333", "444") or not rest or rest[0] not in ("55", "83", "111", "166", "222"):
            raise ValueError(f"{step!r} is no step: a mode, menu, or clocks such as 333/111")
        rest = rest[1:]
    least = min(LEAST, minutes)
    for part in rest:
        if re.fullmatch(r"[1-9][0-9]*m", part) and 2 <= int(part[:-1]) <= 600:
            least = minutes = int(part[:-1])
        elif part not in ("30", "60", "1x", "2x", "max"):
            raise ValueError(f"{part!r} in {step!r}: 30, 60, 1x, 2x, max or minutes such as 12m")
    return least, minutes


def test_env(steps: str, minutes: int) -> tuple[str, int, int]:
    """env.txt for the test, and the least and the most minutes it takes in all."""
    names = steps.split(",")
    if len(names) > 24:
        raise ValueError("24 steps at most")
    if any(len(name) > 31 for name in names):
        raise ValueError("a step's text is 31 characters at most")
    if minutes < 2:
        raise ValueError("2 minutes a step at least")
    times = [step_minutes(name, minutes) for name in names]
    env = (f"KHR_SAVE={DATA}/test.sav\nKHR_INPUT=@{DATA}/battery_script.txt\nKHR_FAST_UNTIL=2600\n"
           f"KHR_BATTERY_TEST={minutes}\nKHR_BATTERY_STEPS={steps}\nKHR_BATTERY_FILE={DATA}/battery.txt\nKHR_PROF=0\n")
    return env, sum(t[0] + 1 for t in times), sum(t[1] + 1 for t in times)


def store(f: ftplib.FTP, text: str, name: str) -> None:
    f.storbinary(f"STOR {DATA}/{name}", io.BytesIO(text.encode()))


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("what", choices=("start", "table", "end"))
    ap.add_argument("minutes_each", nargs="?", type=int, help=argparse.SUPPRESS)  # (the older form: start 20)
    ap.add_argument("--steps", default=STEPS)
    ap.add_argument("--minutes", type=int, default=20)
    args = ap.parse_args(argv)
    if args.what == "start":
        try:
            env, least, most = test_env(args.steps, args.minutes_each or args.minutes)
        except ValueError as e:
            ap.error(str(e))
    f = vita.ftp()
    if args.what == "table":
        out = io.BytesIO()
        f.retrbinary(f"RETR {DATA}/battery.txt", out.write)
        print(out.getvalue().decode(errors="replace"))
        return 0
    vita.main(["quit"])
    if args.what == "end":
        store(f, NORMAL, "env.txt")
        print("env.txt is the normal one again.")
        return 0
    store(f, SCRIPT, "battery_script.txt")
    store(f, env, "env.txt")
    vita.main(["launch"])
    print(f"Started. When the field shows, unplug the charger. It closes by itself after {least} to {most} minutes; then: "
          "python3 tools/battery_test.py table")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
