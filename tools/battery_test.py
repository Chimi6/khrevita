#!/usr/bin/env python3
"""The Vita's battery test (docs/port/vita.md "Battery test"): the same scripted scene under each power mode.

    python3 tools/battery_test.py start [minutes per mode, default 20]   # Vita on, at its home screen
    python3 tools/battery_test.py table                                  # the result, at any time
    python3 tools/battery_test.py end                                    # back to a normal start (env.txt)

`start` uploads the scene's script and an env.txt that asks for the test and launches khReVita. The game loads its
field by itself (about 40 s); then unplug the charger and leave the console alone: nothing is measured before it is
unplugged. The four modes take (minutes + 1) each; the app then closes. The test plays from a save of its own
(ux0:data/khrevita/test.sav), never the player's. Standard library only."""
import ftplib
import io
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


def store(f: ftplib.FTP, text: str, name: str) -> None:
    f.storbinary(f"STOR {DATA}/{name}", io.BytesIO(text.encode()))


def main(argv: list[str]) -> int:
    what = argv[0] if argv else ""
    if what not in ("start", "table", "end"):
        print(__doc__)
        return 2
    f = vita.ftp()
    if what == "table":
        out = io.BytesIO()
        f.retrbinary(f"RETR {DATA}/battery.txt", out.write)
        print(out.getvalue().decode(errors="replace"))
        return 0
    vita.main(["quit"])
    if what == "end":
        store(f, NORMAL, "env.txt")
        print("env.txt is the normal one again.")
        return 0
    minutes = int(argv[1]) if len(argv) > 1 else 20
    store(f, SCRIPT, "battery_script.txt")
    store(f, f"KHR_SAVE={DATA}/test.sav\nKHR_INPUT=@{DATA}/battery_script.txt\nKHR_FAST_UNTIL=2600\n"
             f"KHR_BATTERY_TEST={minutes}\nKHR_BATTERY_FILE={DATA}/battery.txt\nKHR_PROF=0\n", "env.txt")
    vita.main(["launch"])
    print(f"Started. When the field shows, unplug the charger; about {4 * (minutes + 1)} minutes later: "
          "python3 tools/battery_test.py table")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
