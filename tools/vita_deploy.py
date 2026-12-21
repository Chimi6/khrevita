"""Talk to a PS Vita running vitacompanion (FTP on 1337, commands on 1338): install a build,
upload the ROM, launch, fetch the log. docs/port/vita.md.

    python3 tools/vita_deploy.py install build/vita/khrevita.vpk   # extract, upload, promote
    python3 tools/vita_deploy.py rom <rom.nds>                      # once: ux0:data/khrevita/rom.nds
    python3 tools/vita_deploy.py put <local> <remote>               # e.g. env.txt
    python3 tools/vita_deploy.py putdir <local dir> <remote dir>   # e.g. layouts ux0:app/KHRV00001/layouts
    python3 tools/vita_deploy.py launch | quit
    python3 tools/vita_deploy.py log [out]                          # ux0:data/khrevita/log.txt
    python3 tools/vita_deploy.py ls <remote dir>
    python3 tools/vita_deploy.py get <remote> [local]               # any file, e.g. crumbs.txt
    python3 tools/vita_deploy.py alive                              # exit 0 if vitacompanion answers

KHR_VITA_HOST (default 192.168.1.207), KHR_VITA_TITLEID (default KHRV00001).
"""

from __future__ import annotations

import ftplib
import os
import socket
import sys
import tempfile
import time
import zipfile
from pathlib import Path

HOST = os.environ.get("KHR_VITA_HOST", "192.168.1.207")
TITLE = os.environ.get("KHR_VITA_TITLEID", "KHRV00001")
DATA = "ux0:data/khrevita"
INSTALL = "ux0:data/khrevita_install"


def ftp() -> ftplib.FTP:
    f = ftplib.FTP()
    f.connect(HOST, 1337, timeout=30)
    f.login()
    return f


def mkdirs(f: ftplib.FTP, path: str) -> None:
    parts = path.split("/")
    for i in range(1, len(parts) + 1):
        try:
            f.mkd("/".join(parts[:i]))
        except ftplib.error_perm:
            pass


def put(f: ftplib.FTP, local: Path, remote: str) -> None:
    size = local.stat().st_size
    t = time.time()
    with open(local, "rb") as fh:
        f.storbinary(f"STOR {remote}", fh, blocksize=1 << 16)
    dt = max(time.time() - t, 1e-3)
    print(f"put {remote} {size} bytes in {dt:.1f} s ({size / dt / 1e6:.2f} MB/s)")


def command(line: str) -> str:
    with socket.create_connection((HOST, 1338), timeout=10) as s:
        s.sendall(line.encode() + b"\n")
        s.settimeout(5)
        try:
            return s.recv(4096).decode(errors="replace")
        except socket.timeout:
            return ""


def install(vpk: Path) -> None:
    remote = f"{INSTALL}/{TITLE}"
    with tempfile.TemporaryDirectory() as tmp:
        with zipfile.ZipFile(vpk) as z:
            z.extractall(tmp)
        f = ftp()
        mkdirs(f, remote)
        for path in sorted(Path(tmp).rglob("*")):
            rel = path.relative_to(tmp).as_posix()
            if path.is_dir():
                mkdirs(f, f"{remote}/{rel}")
            else:
                put(f, path, f"{remote}/{rel}")
        f.quit()
    print(command(f"promote {remote}").strip())


def main(argv: list[str]) -> int:
    if not argv:
        print(__doc__)
        return 2
    cmd = argv[0]
    if cmd == "install":
        install(Path(argv[1]))
    elif cmd == "rom":
        f = ftp()
        mkdirs(f, DATA)
        put(f, Path(argv[1]), f"{DATA}/rom.nds")
        f.quit()
    elif cmd == "put":
        f = ftp()
        put(f, Path(argv[1]), argv[2])
        f.quit()
    elif cmd == "putdir":
        # a folder's files (e.g. layouts/ to ux0:app/KHRV00001/layouts, the package's app0:layouts)
        f = ftp()
        mkdirs(f, argv[2])
        for path in sorted(Path(argv[1]).rglob("*")):
            rel = path.relative_to(argv[1]).as_posix()
            if path.is_dir():
                mkdirs(f, f"{argv[2]}/{rel}")
            else:
                put(f, path, f"{argv[2]}/{rel}")
        f.quit()
    elif cmd == "launch":
        # a crashed run stays open behind its error dialog and the launch is ignored: quit first
        command(f"quit {TITLE}")
        time.sleep(3)
        print(command(f"launch {TITLE}").strip())
    elif cmd == "quit":
        print(command(f"quit {TITLE}").strip())
    elif cmd == "log":
        out = Path(argv[1]) if len(argv) > 1 else Path("build/vita/log.txt")
        f = ftp()
        with open(out, "wb") as fh:
            f.retrbinary(f"RETR {DATA}/log.txt", fh.write)
        f.quit()
        sys.stdout.write(out.read_text(errors="replace"))
    elif cmd == "get":
        out = Path(argv[2]) if len(argv) > 2 else Path("build/vita") / Path(argv[1].split("/")[-1])
        f = ftp()
        with open(out, "wb") as fh:
            f.retrbinary(f"RETR {argv[1]}", fh.write)
        f.quit()
        sys.stdout.write(out.read_text(errors="replace"))
    elif cmd == "alive":
        try:
            reply = command("version").strip()
        except OSError as e:
            print(f"no answer: {e}")
            return 1
        print(reply or "no reply")
        return 0 if reply else 1
    elif cmd == "ls":
        f = ftp()
        f.retrlines(f"LIST {argv[1]}")
        f.quit()
    else:
        print(__doc__)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
