#!/usr/bin/env python3
"""The compiled shaders the Vita package carries (port/host/vita/shaders, app0:shaders), so that a first start does not
compile them (docs/port/vita.md "The first start").

    python3 tools/vita_shaders.py make [SECONDS]   # after a change to a shader: the installed app compiles all of them
    python3 tools/vita_shaders.py put              # them to the installed app (an update of eboot.bin alone lacks them)

`make` starts the installed build on the Vita with an empty cache of its own and test settings, waits (default 240 s),
fetches what it compiled and replaces the folder's files. The programs are ours, compiled by the console's own compiler; each
file's name is the hash of its source, so an old one is never used for another program, only compiled anew. It leaves env.txt as it was."""
import io
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import vita_deploy as v  # noqa: E402

FOLDER = Path(__file__).resolve().parents[1] / "port/host/vita/shaders"
CACHE = v.DATA + "/shaders_new"


def names(f, folder):
    try:
        return sorted(n.split("/")[-1] for n in f.nlst(folder) if n.endswith(".bin"))
    except v.ftplib.error_perm:
        return []


def get(f, path):
    out = io.BytesIO()
    f.retrbinary("RETR " + path, out.write)
    return out.getvalue()


def make(seconds):
    v.command("quit " + v.TITLE)
    time.sleep(3)
    f = v.ftp()
    try:
        env = get(f, v.DATA + "/env.txt")
    except v.ftplib.error_perm:
        env = None
    for n in names(f, CACHE):
        f.delete(CACHE + "/" + n)
    f.storbinary("STOR %s/env.txt" % v.DATA, io.BytesIO(
        ("KHR_SHADER_CACHE=%s\nKHR_SHADERS_SHIPPED=\nKHR_SAVE=%s/test.sav\nKHR_SETTINGS=%s/up_settings.txt\nKHR_SHARP=1\n" % (CACHE, v.DATA, v.DATA)).encode()))
    f.quit()
    try:
        v.command("launch " + v.TITLE)
        time.sleep(seconds)
    finally:
        v.command("quit " + v.TITLE)
        time.sleep(4)
        f = v.ftp()
        if env is None:
            f.delete(v.DATA + "/env.txt")
        else:
            f.storbinary("STOR %s/env.txt" % v.DATA, io.BytesIO(env))
    files = {n: get(f, CACHE + "/" + n) for n in names(f, CACHE)}
    for n in files:
        f.delete(CACHE + "/" + n)
    if files:
        f.rmd(CACHE)
    f.quit()
    if len(files) < 30:
        sys.exit("only %d programs: kept the old ones (wait longer?)" % len(files))
    FOLDER.mkdir(exist_ok=True)
    for old in FOLDER.glob("*.bin"):
        old.unlink()
    for n, data in files.items():
        (FOLDER / n).write_bytes(data)
    print("%d programs, %d bytes" % (len(files), sum(map(len, files.values()))))


def put():
    f = v.ftp()
    there = "ux0:app/%s/shaders" % v.TITLE
    v.mkdirs(f, there)
    for n in set(names(f, there)) - {p.name for p in FOLDER.glob("*.bin")}:
        f.delete(there + "/" + n)
    for p in sorted(FOLDER.glob("*.bin")):
        with open(p, "rb") as fh:
            f.storbinary("STOR %s/%s" % (there, p.name), fh)
    print("%d programs in %s" % (len(names(f, there)), there))
    f.quit()


if __name__ == "__main__":
    if sys.argv[1:2] == ["make"]:
        make(float(sys.argv[2]) if len(sys.argv) > 2 else 240)
    elif sys.argv[1:] == ["put"]:
        put()
    else:
        sys.exit(__doc__)
