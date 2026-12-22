#!/usr/bin/env python3
"""For people who make mods for khReVita (docs/mods.md).

    python3 tools/mods.py dump --rom <your rom.nds> [--out dump] [names...]
        writes the game's files, text, textures and 2D pictures under the names a mod gives them.
        What it writes is the game's data: keep it to yourself, never share it.
    python3 tools/mods.py check <mod folder> [--rom <your rom.nds>]
        looks for mistakes; with the ROM also whether the names, sizes and lines are the game's.
    python3 tools/mods.py pack <mod folder> [--rom ...] [--out <file.zip>]
        checks, then makes a .zip to share: whoever gets it unpacks it into their mods folder.

Needs Python 3.8 or newer and nothing else."""
import argparse
import re
import sys
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from modkit import image, rom as romfile, text  # noqa: E402

FOLDERS = ("files", "text", "textures", "graphics", "sounds")
GROW = 1024 * 1024
REPO = Path(__file__).resolve().parent.parent


def default_rom():
    found = sorted(REPO.parent.glob("*.nds"))
    return str(found[0]) if found else None


# --- dump --------------------------------------------------------------------------------------------------

def write(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def safe(name):
    return re.sub(r"[^A-Za-z0-9_.@-]", "_", name)


def text_lines(name, entry, found, every):
    own = text.file_language(name)
    if own and own != "en" and not every:
        return None
    lines = ["# %s%s: change the lines you want and leave out the others (docs/mods.md)" % (name, "" if entry is None else "#%d" % entry)]
    for key, value, _ in found:
        language = key.rsplit(".", 1)[-1]
        if language in text.LANGUAGES and language != "en" and not every:
            continue
        if re.match(r"s\d+\.", key) and value == "{1}":
            continue  # a subtitle taken off the screen
        if value or every:
            lines.append("%s = %s" % (key, value))
    return "\n".join(lines) + "\n" if len(lines) > 1 else None


def dump(args):
    r = romfile.Rom(args.rom)
    out = Path(args.out)
    want = args.kinds.split(",")
    count = dict.fromkeys(("files", "text", "textures", "graphics"), 0)
    seen = set()
    for i, name in r.files():
        if args.names and not any(name.lower().startswith(n.lower()) for n in args.names):
            continue
        for entry, data, _ in r.parts(i):
            label = name if entry is None else "%s#%d" % (name, entry)
            if not data:
                continue
            if "files" in want:
                kind = "" if entry is None else romfile.MAGIC.get(bytes(data[:4]), ".bin")
                write(out / "files" / (label + kind), data)
                count["files"] += 1
            if name.lower().endswith((".mods", ".sdat")):
                continue
            if "text" in want:
                found = text.read(name, entry, data)
                lines = found and text_lines(name, entry, found, args.all_languages)
                if lines:
                    write(out / "text" / (label + ".txt"), lines.encode())
                    count["text"] += 1
            if "textures" in want:
                for block in image.textures(data):
                    for tex, param, pal, at in image.pairs(block):
                        got = block.picture(param, at)
                        if not got or got[:2] in seen:
                            continue
                        seen.add(got[:2])
                        file = "%s-%08x_%08x.png" % (safe(tex), got[0], got[1])
                        write(out / "textures" / label / file, image.png(got[2], got[3], got[4]))
                        count["textures"] += 1
            if "graphics" in want:
                for n, w, h, px, palette in image.sheets(data):
                    write(out / "graphics" / label / "chr" / ("%d.png" % n), image.png(w, h, px, palette))
                    count["graphics"] += 1
    if "sounds" in want:
        names = sound_names(r)
        if names:
            write(out / "sounds.txt", ("\n".join(names) + "\n").encode())
    print("%s: %s" % (out, ", ".join("%d %s" % (n, k) for k, n in count.items())))
    print("This is the game's data: for your own use, never to be shared.")
    return 0


def sound_names(r):
    """The names a mod's sounds go by (sounds/<name>.wav or .ogg)."""
    import struct
    i = r.find("sd/sound_data.sdat")
    if i is None:
        return []
    d = r.raw(i)
    symb = struct.unpack_from("<I", d, 0x10)[0]

    def string(at):
        return d[symb + at:d.index(b"\0", symb + at)].decode("latin-1") if at else None
    out = []
    for kind, word in (("seq/", 8), ("strm/", 0x24)):
        at = symb + struct.unpack_from("<I", d, symb + word)[0]
        for k in range(struct.unpack_from("<I", d, at)[0]):
            n = string(struct.unpack_from("<I", d, at + 4 + k * 4)[0])
            if n:
                out.append(kind + n)
    at = symb + struct.unpack_from("<I", d, symb + 12)[0]
    for k in range(struct.unpack_from("<I", d, at)[0]):
        n_at, sub = struct.unpack_from("<2I", d, at + 4 + k * 8)
        n = string(n_at)
        if n and sub:
            for j in range(struct.unpack_from("<I", d, symb + sub)[0]):
                e = string(struct.unpack_from("<I", d, symb + sub + 4 + j * 4)[0])
                if e:
                    out.append("seqarc/%s/%s" % (n, e))
    return out


# --- check -------------------------------------------------------------------------------------------------

class Report:
    def __init__(self):
        self.errors = self.notes = 0

    def error(self, where, what):
        self.errors += 1
        print("ERROR  %s: %s" % (where, what))

    def note(self, where, what):
        self.notes += 1
        print("note   %s: %s" % (where, what))


def manifest(folder, rep):
    path = folder / "mod.ini"
    if not path.is_file():
        rep.error("mod.ini", "is missing: name, author, version, description, order")
        return {}
    got = {}
    for n, line in enumerate(path.read_text("utf-8-sig", "replace").splitlines(), 1):
        line = line.strip()
        if not line or line[0] in "#;[":
            continue
        if "=" not in line:
            rep.error("mod.ini", "line %d has no '='" % n)
            continue
        k, v = (x.strip() for x in line.split("=", 1))
        got[k.lower()] = v
    for k in ("name", "author", "version", "description"):
        if not got.get(k):
            rep.note("mod.ini", "has no %s" % k)
    if not re.fullmatch(r"-?\d{1,5}", got.get("order", "0")):
        rep.error("mod.ini", "order must be a number")
    return got


def target(r, name, where, rep):
    """(file id, entry) of "<file>[#<entry>[.x]]"; None and an error when the game has no such file."""
    entry = None
    if "#" in name:
        name, tail = name.rsplit("#", 1)
        m = re.fullmatch(r"(\d+)(\..*)?", tail)
        if not m or int(m.group(1)) > 511:
            rep.error(where, "after '#' there must be an entry's number")
            return None
        entry = int(m.group(1))
    if r is None:
        return None
    i = r.find(name)
    if i is None:
        rep.error(where, "the game has no file \"%s\"" % name)
        return None
    pack = romfile.open_pack(r.raw(i))
    if entry is not None and (not pack or entry >= pack.count):
        rep.error(where, "%s has %s" % (name, "entries 0 to %d" % (pack.count - 1) if pack else "no entries"))
        return None
    return i, entry


def check_file(r, i, entry, path, where, rep):
    name = r.names[i]
    data = path.read_bytes()
    raw = r.raw(i)
    pack = romfile.open_pack(raw)
    if not data:
        return rep.error(where, "is empty")
    if pack and entry is None:
        new = romfile.open_pack(data)
        if not new or new.count < pack.count:
            rep.error(where, "is no container of at least %d entries, as the original is" % pack.count)
        return None
    was = r.part(i, entry)
    if data[0] in (0x10, 0x11) and (not was or was[0] not in (0x10, 0x11)):
        try:
            data = romfile.lz_decode(data)
        except ValueError:
            pass
    magic = bytes(was[:4])
    if magic in romfile.MAGIC:
        if data[:4] != magic:
            return rep.error(where, "is not the kind of file it replaces (that begins with \"%s\")" % magic.decode())
        if magic in list(romfile.MAGIC)[:13] and (len(data) < 16 or int.from_bytes(data[8:12], "little") > len(data)):
            return rep.error(where, "is cut short or damaged")
    elif len(data) < len(was):
        return rep.error(where, "is %d bytes, shorter than the original's %d" % (len(data), len(was)))
    if len(data) > len(was) + GROW and not name.lower().endswith((".mods", ".sdat")):
        rep.error(where, "is more than 1 MiB larger than the original")
    return None


def check_text(r, where_id, path, where, rep):
    lines = text.parse(path)
    known = None
    if where_id:
        i, entry = where_id
        found = text.read(r.names[i], entry, r.part(i, entry) or b"")
        if not found:
            return rep.error(where, "that file holds no text that can be edited%s" % (
                "" if entry is not None or not romfile.open_pack(r.raw(i)) else " (name the entry: <file>#<number>.txt)"))
        known = {k.lower(): text.measure(v) for k, v, _ in found}
        most = [max(m[j] for m in known.values()) for j in range(3)]
        wide = not re.match(r"s?\d+\.[a-z]{2}$", found[0][0])
    for n, key, value, problem in lines:
        if problem:
            rep.error(where, "line %d %s" % (n, problem))
        elif known is not None:
            if key.lower() not in known:
                rep.error(where, "line %d: there is no text \"%s\"" % (n, key))
                continue
            now, limit = text.measure(value), text.allowed(known[key.lower()], most, wide)
            if any(x > y for x, y in zip(now, limit)):
                rep.error(where, "line %d is too long (%d characters, %d in a line, %d lines; at most %d, %d, %d)" % ((n,) + now + limit))
    return None


def check(folder, rom_path):
    folder = Path(folder)
    rep = Report()
    if not folder.is_dir():
        rep.error(str(folder), "is no folder")
        return rep, []
    if len(folder.resolve().name.encode()) > 63 or re.search(r"[=\x00-\x1f\x7f\\]", folder.resolve().name):
        rep.error(folder.resolve().name, "a mod's folder name may have at most 63 bytes, and no '='")
    r = romfile.Rom(rom_path) if rom_path else None
    manifest(folder, rep)
    files = []
    for path in sorted(folder.rglob("*")):
        rel = path.relative_to(folder)
        where = rel.as_posix()
        if any(p.startswith(".") for p in rel.parts):
            continue
        if path.is_symlink():
            rep.error(where, "is a link: a mod's files must be in its folder")
            continue
        if path.is_dir():
            continue
        files.append((path, where))
        if len(rel.parts) == 1:
            continue
        top, inside = rel.parts[0].lower(), "/".join(rel.parts[1:])
        if top not in FOLDERS:
            rep.error(where, "is not in %s: the game will not use it" % ", ".join(FOLDERS))
        elif top == "files":
            at = target(r, inside, where, rep)
            if at:
                check_file(r, *at, path, where, rep)
        elif top == "text":
            if not inside.lower().endswith(".txt"):
                rep.error(where, "a text file's name ends in .txt")
            else:
                check_text(r, target(r, inside[:-4], where, rep), path, where, rep)
        elif top == "textures":
            if not re.search(r"(^|[-_ ])[0-9a-f]{8}(_[0-9a-f]{8})?\.png$", rel.name, re.I):
                rep.error(where, "a texture's name must end in its number, as the dump names it")
                continue
            try:
                w, h, _ = image.png_info(path)
                if w & (w - 1) or h & (h - 1) or w < 8 or h < 8 or w > 1024 or h > 1024:
                    rep.error(where, "is %d x %d: 1, 2, 4 or 8 times the original's size, at most 1024 a side" % (w, h))
            except ValueError as e:
                rep.error(where, str(e))
        elif top == "graphics":
            m = re.fullmatch(r"(.+)/chr/(\d+)\.png", inside, re.I)
            if not m:
                rep.error(where, "a 2D picture goes in graphics/<file>#<entry>/chr/<number>.png")
                continue
            at = target(r, m.group(1), where, rep)
            try:
                w, h, kind = image.png_info(path)
                if kind != 3:
                    rep.error(where, "must be an indexed PNG, as the dump's are")
                elif at:
                    size = {n: (sw, sh) for n, sw, sh, _, _ in image.sheets(r.part(*at) or b"")}.get(int(m.group(2)))
                    if size is None:
                        rep.error(where, "the file has no 2D picture with that number")
                    elif size != (w, h):
                        rep.error(where, "is %d x %d, the original %d x %d" % (w, h, *size))
            except ValueError as e:
                rep.error(where, str(e))
        elif top == "sounds":
            if not re.search(r"\.(wav|ogg)$", inside, re.I):
                rep.error(where, "a sound is a .wav or an .ogg (Vorbis)")
            elif r is not None and inside.rsplit(".", 1)[0].lower() not in {n.lower() for n in sound_names(r)}:
                rep.error(where, "the game has no sound with that name (the dump's sounds.txt lists them)")
    if not any("/" in w for _, w in files):
        rep.note(str(folder), "replaces nothing")
    return rep, files


def say(rep):
    print("%d mistakes, %d notes" % (rep.errors, rep.notes) if rep.errors or rep.notes else "no mistakes found")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="what", required=True)
    p = sub.add_parser("dump")
    p.add_argument("names", nargs="*", help="only files whose path begins so (ui/menu, ev/EV_W01...)")
    p.add_argument("--rom", default=default_rom())
    p.add_argument("--out", default="dump")
    p.add_argument("--kinds", default="files,text,textures,graphics,sounds")
    p.add_argument("--all-languages", action="store_true", help="text in every language, not only English")
    p = sub.add_parser("check")
    p.add_argument("folder")
    p.add_argument("--rom", default=default_rom())
    p = sub.add_parser("pack")
    p.add_argument("folder")
    p.add_argument("--rom", default=default_rom())
    p.add_argument("--out")
    args = ap.parse_args(argv)
    if args.what == "dump":
        if not args.rom:
            ap.error("--rom: which file is your ROM?")
        return dump(args)
    rep, files = check(args.folder, args.rom)
    say(rep)
    if not args.rom:
        print("(without --rom: names, sizes and text lines were not compared with the game's)")
    if rep.errors:
        if args.what == "pack":
            print("not packed")
        return 1
    if args.what == "pack":
        name = Path(args.folder).resolve().name
        out = Path(args.out or name + ".zip")
        with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
            for path, where in files:
                z.write(path, "%s/%s" % (name, where))
        print("%s: %d files. Unpack it into the mods folder." % (out, len(files)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
