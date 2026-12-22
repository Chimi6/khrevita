"""The game's text as `key = text` lines (docs/mods.md "Text"). The same formats as port/mods/khr_mods_text.c."""
import re
import struct

LANGUAGES = ("ja", "en", "fr", "de", "it", "es", "xx")
NONE = 0xffffffff


def _line(text):
    """A text (characters below 0x20 and codes given as (code,) tuples) in the file's spelling."""
    out = []
    for c in text:
        if isinstance(c, tuple):
            out.append("{%X}" % c[0])
        elif c == "\n":
            out.append("\\n")
        elif c in "\\{":
            out.append("\\" + c)
        elif ord(c) < 0x20:
            out.append("{%X}" % ord(c))
        else:
            out.append(c)
    return "".join(out)


def _from16(b):
    out = []
    for u, in struct.iter_unpack("<H", b):
        out.append((u,) if 0xd800 <= u < 0xe000 or u >= 0xfffd else chr(u))
    return _line(out)


def _from8(b):
    out, i = [], 0
    while i < len(b):
        n = 1 if b[i] < 0x80 else 2 if 0xc2 <= b[i] < 0xe0 else 3 if 0xe0 <= b[i] < 0xf0 else 0
        try:
            out.append(b[i:i + n].decode("utf-8") if n else (b[i],))
        except UnicodeDecodeError:
            out.append((b[i],))
            n = 1
        i += n or 1
    return _line(out)


def _end16(d, at, end):
    while at + 2 <= end:
        if d[at] == 0 and d[at + 1] == 0:
            return at
        at += 2
    return None


def _list(d):
    if len(d) < 12:
        return None
    head, n = struct.unpack_from("<2I", d)
    if head != 8 or not 0 < n <= 20000:
        return None
    out, at = [], 8
    for i in range(n):
        if at + 4 > len(d):
            return None
        size, = struct.unpack_from("<I", d, at)
        if size < 6 or size & 1 or at + size > len(d) or d[at + size - 2:at + size] != b"\0\0":
            return None
        out.append((str(i), _from16(d[at + 4:at + size - 2]), size // 2 - 3))
        at += size
    return out if at == len(d) else None


def _row(d, at, end, prefix):
    out, i = [], 0
    while at < end:
        e = _end16(d, at, end)
        if e is None:
            break
        out.append(("%s%d" % (prefix, i), _from16(d[at:e]), (e - at) // 2))
        at, i = e + 2, i + 1
    return out


def _names(d, entry):
    if entry in (0, 1):
        second, = struct.unpack_from("<I", d)
        return _row(d, 4, second, "name.") + _row(d, second, len(d), "about.")
    if entry in (2, 7):
        return _row(d, 0x28, len(d), "")
    out = []
    n = struct.unpack_from("<I", d)[0] // 4
    for i in range(n):
        at, = struct.unpack_from("<I", d, i * 4)
        e = _end16(d, at, len(d))
        if e is None:
            return None
        out.append((str(i), _from16(d[at:e]), (e - at) // 2))
    return out


def _script(d):
    if len(d) < 8:
        return None
    w = struct.unpack("<%dI" % (len(d) // 4), d[:len(d) // 4 * 4])
    code = w[0]
    if code < 8 or code > len(d) or code & 3:
        return None
    pool = d[code:]
    pw = struct.unpack("<%dI" % (len(pool) // 4), pool[:len(pool) // 4 * 4])
    commands, i = [], 1
    while i < code // 4:
        n = w[i] >> 16
        if not n or i + n > code // 4:
            return None
        commands.append((i, w[i] & 0xffff, w[i + 1:i + n]))
        i += n
    out, seen, said, language, block_end = [], set(), [0] * 7, None, 0

    def text(at):
        end = pool.find(b"\0", at)
        return pool[at:end] if end >= 0 else None

    for i, op, args in commands:
        if i * 4 >= block_end:
            language = None
        if op == 0x500 and len(args) == 2:
            c = args[0] // 4
            if args[0] % 4 == 0 and pw[c:c + 4] == (0x40000, 0x1a020000, 3, 1) and c + 5 < len(pw) and 1 <= pw[c + 4] <= 5:
                language, block_end = pw[c + 4], args[1]
            continue
        if op == 0x103 and len(args) == 2 and args[0] == 2:
            s = text(args[1]) if args[1] < len(pool) else None
            if s is None:
                continue
            k = 6 if language is None else language
            out.append(("s%d.%s" % (said[k], LANGUAGES[k]), _from8(s), len(s)))
            said[k] += 1
            continue
        for j in range(0, len(args) - 1, 2):
            t = args[j + 1]
            if args[j] != 0x40 or t & 3 or t + 28 > len(pool) or t in seen:
                continue
            cells = pw[t // 4:t // 4 + 7]
            if all(c == NONE for c in cells):
                continue
            if any(c != NONE and (c >= len(pool) or (c and pool[c - 1]) or text(c) is None) for c in cells):
                continue
            for k, c in enumerate(cells):
                if c != NONE:
                    out.append(("%d.%s" % (len(seen), LANGUAGES[k]), _from8(text(c)), len(text(c))))
            seen.add(t)
    return out or None


def _members(d):
    if d[:4] != b"CAKP" or len(d) < 0x40:
        return [d]
    table, = struct.unpack_from("<I", d, 12)
    if table + 4 > len(d):
        return []
    n, = struct.unpack_from("<I", d, table)
    if n > 512 or table + 4 + n * 8 > len(d):
        return []
    places = struct.unpack_from("<%dI" % (2 * n), d, table + 4)
    return [d[a:a + s] for a, s in zip(places[:n], places[n:]) if a + s <= len(d) and a & 3 == 0]


def read(name, entry, data):
    """[(key, text as the .txt has it, length)] of a file's texts; None when it has none that can be edited."""
    low = name.lower()
    if re.fullmatch(r"db/(?!db)..\.p2", low) and entry is not None:
        return _names(data, entry)
    found = _list(data)
    if found:
        return found
    if low.startswith(("ev/ev_", "ev/2d/ev_", "mv/mv.", "mi/mi/")):
        for m in _members(data):
            found = _script(m)
            if found:
                return found
    return None


def file_language(name):
    """The language a file is for, by its name; None when it holds them all, or none."""
    m = re.search(r"(?:^|[/_])(en|fr|es|de|it|ja)(?=[/._]|$)", name.lower())
    return m.group(1) if m else None


LINE = re.compile(r"\\[n\\{]|\{([0-9A-Fa-f]{1,4})\}|[^\\{]")


SHORT = 31  # as port/mods/khr_mods_text.c's limits


def measure(value):
    """(characters, the longest line's, lines) of a text as the .txt has it."""
    lines = [0]
    for m in LINE.finditer(value):
        if m.group(0) == "\\n":
            lines.append(0)
        else:
            lines[-1] += 1
    return sum(lines) + len(lines) - 1, max(lines), len(lines)


def allowed(was, most, wide):
    """The largest (characters, line, lines) for a text of `was`' size in a file whose largest are `most`."""
    short = was[0] <= SHORT
    return (SHORT if short else max(SHORT, most[0]), max(was[1], SHORT, min(63, most[1])), was[2] if short and wide else most[2])


def parse(path):
    """(line, key, text, problem) of a .txt file's lines."""
    raw = open(path, "rb").read()
    out = []
    for n, line in enumerate(raw.split(b"\n"), 1):
        if n == 1 and line.startswith(b"\xef\xbb\xbf"):
            line = line[3:]
        line = line.rstrip(b"\r")
        if not line.strip(b" \t") or line.lstrip(b" \t").startswith(b"#"):
            continue
        if b"=" not in line:
            out.append((n, None, "", "has no '='"))
            continue
        key, value = line.split(b"=", 1)
        key = key.strip(b" \t").decode("utf-8", "replace")
        if value.startswith(b" "):
            value = value[1:]
        try:
            value = value.decode("utf-8")
        except UnicodeDecodeError:
            out.append((n, key, "", "is not UTF-8 (save the file as UTF-8)"))
            continue
        at, problem = 0, None
        while at < len(value):
            m = LINE.match(value, at)
            if not m or (m.group(1) and int(m.group(1), 16) == 0):
                problem = "'\\' must be followed by n, \\ or {, and {...} hold one to four hexadecimal digits, not 0"
                break
            c = m.group(0)
            if len(c) == 1 and (ord(c) > 0xffff or ord(c) < 0x20 or c == "\ufffd"):
                problem = "has a character the game has no picture for"
            at = m.end()
        out.append((n, key, value, problem))
    return out
