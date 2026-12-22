#!/usr/bin/env python3
"""Checking builds over the whole scripted route (docs/port/sanitize.md).

    python3 tools/sansweep.py libs                       # libasan/libubsan i686 into build/sanlibs (no root)
    python3 tools/sansweep.py run san --out build/sweep/san        # the play-test chain with build/san
    python3 tools/sansweep.py report build/sweep/san               # its reports, one line per site
    python3 tools/sansweep.py run linux --out build/sweep/base
    python3 tools/sansweep.py compare build/sweep/base build/sweep/san   # frames and saves
    python3 tools/sansweep.py calls build/calls build/sweep/calls  # indirect calls against their targets

The frames, saves and logs under build/ are game data: never committed. Standard library only.
"""
import argparse
import array
import collections
import hashlib
import json
import os
import re
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(1, str(Path(__file__).resolve().parent.parent))
import khrun  # noqa: E402
import playtest  # noqa: E402

REPO = playtest.REPO
SUPPRESS = REPO / "tools" / "sansweep.supp"
ASAN = "halt_on_error=0:detect_leaks=0:detect_stack_use_after_return=0:print_legend=0"
UBSAN = "print_stacktrace=1"


def container(cmd, **kw):
    if not os.environ.get("CONTAINER_ID"):
        cmd = [str(REPO / "tools" / "container.sh"), "run", *cmd]
    return subprocess.run(cmd, cwd=REPO, **kw)


# ---------------------------------------------------------------- libs

def cmd_libs(_args):
    """The sanitizer runtimes unpacked from Fedora's packages under build/ (gcc has the compiler half)."""
    out = REPO / "build" / "sanlibs"
    out.mkdir(parents=True, exist_ok=True)
    container(["sh", "-c", "cd build/sanlibs && dnf download libasan.i686 libubsan.i686 && rpm -K *.rpm && "
               "for r in *.rpm; do rpm2cpio $r | cpio -idmu --quiet; done && rm *.rpm && cd usr/lib && "
               "for l in asan ubsan; do ln -sf lib$l.so.[0-9]*.*.* lib$l.so; done && "
               "ln -sf libasan.so libasan.so.8 && ln -sf libubsan.so libubsan.so.1 && ls -l"], check=True)
    print("configure with -DKHR_SAN_LIBDIR=%s" % (out / "usr" / "lib"))


# ---------------------------------------------------------------- run

def binary_of(name):
    p = Path(name)
    if not p.exists():
        p = REPO / "build" / name
    return (p / "khrevita" if p.is_dir() else p).resolve()


def cmd_run(args):
    binary, out = binary_of(args.build), Path(args.out).resolve()
    names = playtest.resolve_scripts(args.scripts or list(playtest.CHAIN))
    out.mkdir(parents=True, exist_ok=True)
    extra = dict(e.split("=", 1) for e in args.env)
    done = {}
    t0 = time.time()

    def job(n):
        wd = out / n
        wd.mkdir(exist_ok=True)
        for old in wd.iterdir():
            old.unlink()
        shots = sorted({f for f, _ in playtest.parse_shots((playtest.INPUT_DIR / (n + ".txt")).read_text())})
        src = playtest.CHAIN[n]
        save = wd / "run.sav"
        if src:
            base = Path(args.saves_from).resolve() if args.saves_from else out
            khrun.prepare_save(playtest.INPUT_DIR / (n + ".txt"), base / src / "run.sav", save)
        env = {"KHR_HEADLESS": "1", "KHR_SAVE": str(save), "KHR_DUMP_DIR": str(wd),
               "KHR_INPUT": "@" + str(playtest.INPUT_DIR / (n + ".txt")),
               "KHR_DUMP_FRAME": ",".join(map(str, shots)), "ASAN_OPTIONS": ASAN, "UBSAN_OPTIONS": UBSAN}
        env.update(khrun.script_env(playtest.INPUT_DIR / (n + ".txt")))    # cheats and warps: without them it plays elsewhere
        env.update({k: v.replace("{script}", n).replace("{dir}", str(wd)) for k, v in extra.items()})
        t = time.time()
        with open(wd / "log.txt", "wb") as log:
            try:
                cmd = playtest.game_command(binary, env, args.rom)
                at = cmd.index(str(binary))  # the limit inside the container: killing its wrapper leaves the game
                cmd[at:at] = ["timeout", "-k", "5", str(args.timeout)]
                rc = subprocess.run(cmd, cwd=REPO, stdout=log, stderr=subprocess.STDOUT,
                                    timeout=args.timeout + 60).returncode
            except subprocess.TimeoutExpired:
                rc = 124
        got = 0
        for f in shots:
            one = wd / ("frame_%05d_one.ppm" % f)
            if one.exists():
                one.unlink()  # the same picture through the one-screen layout
            ppm = wd / ("frame_%05d.ppm" % f)
            if ppm.exists():
                got += 1
                (wd / ("%05d.png" % f)).write_bytes(playtest.write_png(*playtest.read_ppm(ppm.read_bytes())))
                ppm.unlink()
        print("%s: %.0fs, exit %s, %d of %d frames" % (n, time.time() - t, rc, got, len(shots)), flush=True)
        return rc

    pending = list(names)
    if args.saves_from:  # every script from another run's saves: all at once, none depends on another
        with ThreadPoolExecutor(args.jobs) as ex:
            done = dict(zip(pending, ex.map(job, pending)))
        pending = []
    while pending:
        ready = [n for n in pending if not playtest.CHAIN[n] or playtest.CHAIN[n] in done]
        with ThreadPoolExecutor(args.jobs) as ex:
            done.update(zip(ready, ex.map(job, ready)))
        pending = [n for n in pending if n not in done]
    (out / "run.json").write_text(json.dumps({"binary": str(binary), "exit": done}, indent=1))
    print("%.0fs" % (time.time() - t0))
    return 0 if all(rc == 0 for rc in done.values()) else 1


# ---------------------------------------------------------------- compare

def cmd_compare(args):
    a, b = Path(args.a), Path(args.b)
    total = differ = 0
    for n in playtest.CHAIN:
        if not (a / n).is_dir() or not (b / n).is_dir():
            continue
        bad, missing = [], 0
        for png in sorted((a / n).glob("*.png")):
            total += 1
            other = b / n / png.name
            if not other.exists():
                missing += 1
            elif png.read_bytes() != other.read_bytes():
                bad.append("%s %d px" % (png.stem, playtest.count_diff_pixels(playtest.png_pixels(png),
                                                                               playtest.png_pixels(other))))
        sa, sb = (hashlib.sha1((d / n / "run.sav").read_bytes()).hexdigest() if (d / n / "run.sav").exists() else None
                  for d in (a, b))
        differ += len(bad) + missing
        if missing:
            bad.append("%d missing" % missing)
        if bad or sa != sb:
            print("%s: save %s; %s" % (n, "same" if sa == sb else "DIFFERS", ", ".join(bad) or "frames same"))
    print("%d frames, %d differ" % (total, differ))
    return 1 if differ else 0


# ---------------------------------------------------------------- report

ASAN_RE = re.compile(r"==\d+==ERROR: AddressSanitizer: (\S+)")
UBSAN_RE = re.compile(r"^(\S+?):(\d+):(\d+): runtime error: (.*)$")
FRAME_RE = re.compile(r"^\s+#(\d+) 0x[0-9a-f]+ in (\S+) (.*)$")
# the copies the game calls: the site is their caller
HAL_FRAMES = re.compile(r"port/hal/mi_copy\.c|port/runtime/khr_sanheap\.c|sanitizer_common|asan_interceptors|port/hal/bios\.c")


def short_path(p):
    p = re.sub(r"^.*/(patched|gen/redirect)/", "", p)
    p = re.sub(r"^.*/external/kh-recoded-decomp/", "", p)
    return p.replace(str(REPO) + "/", "")


def section_of(address):
    """Where the address of an object-size report is: the program's static data, or a stack."""
    if address is None:
        return ""
    return "stack" if 0x40000000 <= address < 0x80000000 else "static"


def parse_log(text):
    """[(tool, kind, func, file:line, stack tuple, detail)] in order."""
    lines = text.splitlines()
    found = []
    i = 0
    while i < len(lines):
        m = ASAN_RE.search(lines[i])
        u = UBSAN_RE.match(lines[i])
        if not m and not u:
            i += 1
            continue
        stack, detail = [], ""
        j = i + 1
        while j < len(lines) and not FRAME_RE.match(lines[j]) and j < i + 8:
            if m and re.match(r"^(READ|WRITE) of size", lines[j]):
                detail = lines[j].split(" at ")[0]
            j += 1
        while j < len(lines) and FRAME_RE.match(lines[j]):
            f = FRAME_RE.match(lines[j])
            stack.append((f.group(2), short_path(f.group(3))))
            j += 1
        while m and j < len(lines) and j < i + 80 and "SUMMARY" not in lines[j]:
            v = re.match(r"^\s+\[(\d+), (\d+)\).*'(\S+)' (.*)$", lines[j])
            if v and "<==" in v.group(4):
                detail += "; '%s' [%s,%s) %s" % (v.group(3), v.group(1), v.group(2), v.group(4))
            if "is located in stack of" in lines[j] or "is located" in lines[j] and "stack" in lines[j]:
                off = re.search(r"at offset (\d+) in frame", lines[j])
                if off:
                    detail += "; at frame offset " + off.group(1)
            j += 1
        if m:
            top = next((s for s in stack if not HAL_FRAMES.search(s[1])), stack[0] if stack else ("?", "?"))
            found.append(("asan", m.group(1), top[0], re.sub(r":\d+$", "", top[1]) if top[1].count(":") > 1 else top[1],
                          tuple(s[0] for s in stack[:7]), detail))
        else:
            msg = u.group(4)
            addr = re.search(r"address 0x([0-9a-f]+)", msg)
            where = section_of(int(addr.group(1), 16)) if addr else ""
            kind = ("object-size-" + where if "insufficient space" in msg else "alignment" if "misaligned" in msg
                    else "null" if "null pointer" in msg else "shift" if "shift" in msg else "bounds" if "out of bounds" in msg
                    else "float-cast" if "outside the range" in msg else "pointer-overflow" if "overflow" in msg and "pointer" in msg
                    else "other")
            found.append(("ubsan", kind, stack[0][0] if stack else "?", "%s:%s" % (short_path(u.group(1)), u.group(2)),
                          tuple(s[0] for s in stack[:7]), msg))
        i = j
    return found


def load_suppressions():
    """tools/sansweep.supp: `kind  regex  # reason` per line; the regex is searched in `file:line f1 < f2 < ...`."""
    rules = []
    if SUPPRESS.exists():
        for line in SUPPRESS.read_text().splitlines():
            body, _, reason = line.partition("#")
            if body.strip():
                kind, pattern = body.split(None, 1)
                rules.append((kind, re.compile(pattern.strip()), reason.strip()))
    return rules


def cmd_report(args):
    sites = collections.OrderedDict()
    for d in args.dirs:
        for n in playtest.CHAIN:
            log = Path(d) / n / "log.txt"
            if not log.exists():
                continue
            text = log.read_text(errors="replace")
            for tool, kind, func, where, stack, detail in parse_log(text):
                s = sites.setdefault((kind, func, where), {"scripts": [], "stack": stack, "detail": detail, "n": 0})
                s["n"] += 1
                if n not in s["scripts"]:
                    s["scripts"].append(n)
    rules = load_suppressions()
    counts, shown, by_rule = collections.Counter(), 0, collections.Counter()
    for (kind, func, where), s in sites.items():
        rule = next((r for r in rules if re.fullmatch(r[0], kind) and r[1].search(where + " " + " < ".join(s["stack"]))), None)
        counts[kind, bool(rule)] += 1
        if rule:
            by_rule[rule[2]] += 1
            if not args.all:
                continue
        shown += 1
        print("%s  %s  %s\n    %s\n    %s\n    from %s%s" % (kind, func, where, s["detail"][:300],
              " < ".join(s["stack"]), ", ".join(s["scripts"]), "  [suppressed: %s]" % rule[2] if rule else ""))
    print("\n%d sites, %d shown" % (len(sites), shown))
    for (kind, sup), c in sorted(counts.items()):
        print("  %-22s %4d%s" % (kind, c, " suppressed" if sup else ""))
    for reason, c in by_rule.most_common():
        print("  suppressed %4d: %s" % (c, reason))
    return 1 if shown else 0


# ---------------------------------------------------------------- calls

GIMPLE_LOC_RE = re.compile(r"\[([^\[\]\s]+):(\d+):(\d+)(?: discrim \d+)?\] ?")
GIMPLE_CALL_RE = re.compile(r"^(?:(.+?) = )?(_\d+|[A-Za-z_][\w.]*) \((.*)\);(?: \[.*\])?$")


def split_args(text):
    text = text.replace("->", ".")
    out, depth, cur, quoted = [], 0, "", False
    for c in text:
        if c == '"':
            quoted = not quoted
        if not quoted:
            depth += c in "([{<"
            depth -= c in ")]}>"
            if c == "," and depth == 0:
                out.append(cur.strip())
                cur = ""
                continue
        cur += c
    return out + [cur.strip()] if cur.strip() else out


def split_definition(line):
    """(return type, name, parameters) of a dump's `type name (params)` line; the name is the identifier whose
    parenthesis closes the line (the type itself can hold some: `void (*T) (void) name (int a)`)."""
    depth = 0
    for i in range(len(line) - 1, -1, -1):
        depth += (line[i] == ")") - (line[i] == "(")
        if depth == 0:
            m = re.match(r"^(.*?)([A-Za-z_]\w*) $", line[:i]) if line.endswith(")") else None
            return (m.group(1).strip(), m.group(2), line[i + 1:-1]) if m and m.group(1) else None
    return None


def read_gimple(build):
    """(functions, calls) of the units' dumps: functions[file, name] = (return type, [params], variadic, params
    the body uses); calls[file, line] = [[what is called, arguments, "" or "value" or "returned"
    (its result dropped, used, handed on by the caller)]]."""
    functions, calls = {}, collections.defaultdict(list)
    objects = (Path(build) / "link" / "game_objects.txt").read_text().split()  # only units still built
    for path in (g for o in objects for g in Path(o).parent.glob(re.sub(r"\.o$", "", Path(o).name) + ".*.gimple")):
        head = last = None
        body = []
        unit = short_path(re.sub(r"\.\w+\.\d+t\.gimple$", "", str(path)))
        for raw in path.read_text(errors="replace").splitlines():
            loc = GIMPLE_LOC_RE.search(raw)
            line = GIMPLE_LOC_RE.sub("", raw).strip()
            if raw and not raw[0].isspace() and raw[0] not in "[{}":
                head = split_definition(raw.strip())
                body = []
                continue
            if head and raw[:1] in "[{" and line == "{":
                where = unit
                params = [p for p in split_args(head[2]) if p != "void"]
                variadic = "..." in params
                params = [p for p in params if p != "..."]
                functions[where, head[1]] = [head[0], params, variadic, body]
                head = None
                continue
            body.append(line)
            m = GIMPLE_CALL_RE.match(line)
            if m and loc and m.group(2) not in ("if", "switch", "return"):
                where = GIMPLE_LOC_RE.search(raw)
                got = [m.group(2), split_args(m.group(3)), "value" if m.group(1) else ""]
                calls[short_path(where.group(1)), int(where.group(2))].append(got)
                last = (m.group(1), got)
            elif last and line == "return %s;" % last[0]:
                last[1][2] = "returned"  # the caller hands the result on: used only if its own is
    return functions, calls


def addr2line(binary, addresses):
    out = container(["addr2line", "-f", "-e", str(binary)], input="\n".join("%x" % a for a in addresses), text=True,
                    capture_output=True, check=True).stdout.splitlines()
    res = {}
    for a, name, where in zip(addresses, out[::2], out[1::2]):
        f, _, line = re.sub(r" \(discriminator \d+\)", "", where).rpartition(":")
        res[a] = (name, short_path(f), int(line) if line.isdigit() else 0)
    return res


def text_section(binary):
    data = Path(binary).read_bytes()
    shoff = int.from_bytes(data[0x20:0x24], "little")
    n = int.from_bytes(data[0x30:0x32], "little")
    for i in range(n):
        h = [int.from_bytes(data[shoff + i * 40 + 4 * k:shoff + i * 40 + 4 * k + 4], "little") for k in range(10)]
        if h[1] == 1 and h[2] & 4 and h[5] > 0x10000:  # the large executable section
            return h[3], data[h[4]:h[4] + h[5]]
    raise SystemExit("no text section")


def symbols_of(binary):
    """(function starts: address -> name, every global name -> address, functions local to a unit) of the linked
    program, the link's aliases too."""
    out = container(["nm", str(binary)], text=True, capture_output=True, check=True).stdout
    rows = [line.split() for line in out.splitlines() if len(line.split()) == 3]
    return ({int(a, 16): n for a, t, n in rows if t in "tTW"}, {n: int(a, 16) for a, t, n in rows if t != "t"},
            {int(a, 16) for a, t, _ in rows if t == "t"} - {int(a, 16) for a, t, _ in rows if t in "TW"})


def rom_facts():
    """What the ROM's code reads and passes (the decomp's abi_rom, tools/romdis.py): a function that gives, for
    (caller key, callee key), a line of text; keys are (source, C name)."""
    import romdis
    program = romdis.abi_rom.cached_program(REPO / "build" / "abi_rom")
    where = {}
    by_symbol = {(m, f.name): f.address for m, mod in program.modules.items() for f in mod.functions.values()}
    for m in json.loads((REPO / "external/kh-recoded-decomp/matches.json").read_text())["matches"]:
        where[m["source"], m["source_symbol"]] = (m["module"], by_symbol.get((m["module"], m["symbol"])))

    def facts(caller, callee):
        c, t = where.get(caller), where.get(callee)
        if not t or t not in program.analyses:
            return "ROM: callee not analysed"
        out = "ROM: callee reads r%s, returns %s" % (sorted(program.params.get(t, ())),
                                                      " | ".join(sorted(map(str, program.analyses[t].return_r0)))[:160])
        if c in program.analyses:
            sites = [x for x in program.analyses[c].calls if x.target and (x.target == t or x.target[1] == t[1])]
            out += "; at the call " + " / ".join("r0-r3=%s%s" % (x.values, " r0 used" if x.r0_used_after else "")
                                                  for x in sites[:3])
        return out
    return facts


def is_indirect_call(text, end):
    """Whether the code before offset `end` is `call *...` (FF /2 in any of its lengths)."""
    for n, mods in ((2, (0xd0,)), (2, (0x10,)), (3, (0x50, 0x14)), (4, (0x54,)), (6, (0x90, 0x15)), (7, (0x94,))):
        if end - n >= 0 and text[end - n] == 0xff:
            m = text[end - n + 1]
            if m in mods or (m & 0xf8) in mods and mods[0] in (0xd0, 0x10, 0x50, 0x90):
                return True
    return False


def cmd_calls(args):
    """The calls of the program against both ends' C: indirect ones as the route made them, or (--static) direct
    ones as the link bound them."""
    binary = binary_of(args.build)
    starts, address_of, local = symbols_of(binary)
    hooks = {fn for fn, name in starts.items() if name.startswith("__cyg_profile_func")}
    base, text = text_section(binary)
    direct, indirect = set(), set()
    o = text.find(b"\xe8")
    while 0 <= o < len(text) - 5:
        fn = (base + o + 5 + int.from_bytes(text[o + 1:o + 5], "little")) & 0xffffffff
        if fn in starts and fn not in hooks:
            direct.add((fn, base + o + 5))
        o = text.find(b"\xe8", o + 1)
    for d in args.dirs:
        for f in Path(d).glob("*/calls.txt"):
            for line in f.read_text().splitlines():
                fn, site = line.split()
                pair = (int(fn, 16), int(site, 16))
                # an inlined function reports its host's caller: only a site that calls through a pointer
                # counts, and no function that is local to a unit
                if pair not in direct and is_indirect_call(text, pair[1] - base) and pair[0] not in local:
                    indirect.add(pair)
    every = direct | indirect
    where = addr2line(binary, sorted({f for f, _ in every} | {s - 1 for _, s in every}))
    functions, calls = read_gimple(binary.parent)
    by_name = collections.defaultdict(list)
    for key in functions:
        by_name[key[1]].append(key)

    # the DS address behind every name a unit uses
    bindings, ds_address = {}, {}
    for m in json.loads((REPO / "external/kh-recoded-decomp/matches.json").read_text())["matches"]:
        bindings[m["source"]] = {n: int(v, 16) for n, v in m.get("bindings", {}).items()}
        suffix = re.search(r"0[12][0-9a-f]{6}$", m["symbol"])
        ds_address[m["source"]] = int(suffix.group(0), 16) if suffix else None

    def definition(fn):
        name, ffile, _ = where[fn]
        return (ffile, name) if (ffile, name) in functions else by_name[name][0] if len(by_name[name]) == 1 else None

    def source_calls(fn, site, is_direct):
        """The C calls at the site's line that can be this one."""
        name = where[fn][0]
        _, sfile, sline = where[site - 1]
        here = calls.get((sfile, sline), [])
        suffix = re.search(r"0[12][0-9a-f]{6}$", name)
        address = int(suffix.group(0), 16) if suffix else ds_address.get(where[fn][1])
        bound = bindings.get(sfile, {})
        exact = [c for c in here if address_of.get(c[0]) == fn or bound.get(c[0], 0) & ~1 == address]
        if exact:
            return exact
        here = [c for c in here if c[0] not in address_of and c[0] not in bound]
        cand = [c for c in here if c[0] == name or suffix and c[0].endswith(suffix.group(0))]
        if not cand and is_direct:
            cand = [c for c in here if not c[0].startswith("_")]
        elif not cand:  # a call through an expression, not a name
            cand = [c for c in here if re.match(r"_\d+$|D\.\d+$", c[0])] or [c for c in here if not c[0].startswith("__")]
        return cand

    resolved, unmatched = [], []
    for fn, site in sorted(every):
        is_direct = (fn, site) in direct
        key, cand = definition(fn), source_calls(fn, site, is_direct)
        if key and cand:
            resolved.append((is_direct, key, definition_of_site(where[site - 1], functions, by_name), where[site - 1], cand))
        elif where[site - 1][1].startswith(("src/", "eu/")) and where[fn][1].startswith(("src/", "eu/")):
            unmatched.append((where[fn][0], where[fn][1]) + where[site - 1])
    # void functions, and those that only hand on such a function's "result"
    junk = {k for k, d in functions.items() if d[0] == "void"}
    while True:
        more = {caller for _, key, caller, _, cand in resolved
                if key in junk and caller and caller not in junk and any(c[2] == "returned" for c in cand)}
        if not more:
            break
        junk |= more
    facts = rom_facts() if args.rom else None
    problems, unread = [], 0
    for is_direct, key, caller, (name, sfile, sline), cand in resolved:
        if is_direct != args.static:
            continue
        ret, params, _variadic, body = functions[key]
        given = min(len(c[1]) for c in cand)
        if args.sites:
            print("site %s:%d uses %s given %d -> %s" % (sfile, sline, cand[0][2] or "none", given, key[1]))
        missing = []
        for p in params[given:]:
            pname = re.search(r"([A-Za-z_]\w*)\W*$", p)
            if pname and any(re.search(r"\b%s\b" % re.escape(pname.group(1)), b) for b in body):
                missing.append(p)
        if ret == "void" and params and "*" in params[0] and given == len(params) - 1 and any(c[2] == "value" for c in cand):
            continue  # `T v = f(a)` for `void f(T *out, a)`: the same call (the redirect pass's aggregate rule)
        why = []
        if key in junk and any(c[2] == "value" for c in cand):
            why.append("result used, the function %s" % ("is void" if ret == "void" else "hands on a void one's"))
        if missing:
            why.append("passes %d, reads %s" % (given, ", ".join(missing)))
        if args.floats and re.search(r"\b(float|double)\b", ret + " " + " ".join(params)):
            why.append("floating point: %s(%s)" % (ret, ", ".join(params)))
        if why:
            rom = facts(caller, key) if facts else ""
            regs = re.search(r"callee reads r\[([\d, ]*)\]", rom)
            if regs and len(why) == 1 and why[0].startswith("passes") and given + len(missing) <= 4 and \
                    not any(int(r) >= given for r in regs.group(1).split(",") if r.strip()):
                unread += 1  # the C names a parameter the ROM's code never looks at
                continue
            problems.append((sfile, sline, name, key, "; ".join(why), rom))
    for sfile, sline, caller, key, why, rom in sorted(set(problems)):
        print("%s:%d %s\n    -> %s (%s)\n    %s%s" % (sfile, sline, caller, key[1], key[0], why, "\n    " + rom if rom else ""))
    if args.unmatched:
        for u in sorted(set(unmatched)):
            print("unmatched: %s (%s) from %s %s:%d" % u)
    if unread:
        print("%d calls pass fewer arguments than the C declares, none of which the ROM reads" % unread)
    print("%d direct and %d indirect calls, %d matched to both ends' C, %d not; %d to look at"
          % (len(direct), len(indirect), len(resolved), len(unmatched), len(set(problems))))


def definition_of_site(where, functions, by_name):
    name, f, _ = where
    return (f, name) if (f, name) in functions else by_name[name][0] if len(by_name[name]) == 1 else None


# ---------------------------------------------------------------- prototypes

WIDE_RE = re.compile(r"\b(u64|s64|vu64|vs64|fx64c?|double|OSTick|(?:unsigned )?long long)\b")
NARROW_RE = re.compile(r"^(?:const |volatile )*(u8|s8|u16|s16|fx16|(?:un)?signed char|char|short(?: int)?|"
                       r"unsigned short(?: int)?|short unsigned int)\b[^*\[(]*$")
DECL_RE = re.compile(r"(?m)^[ \t]*(?:extern\s+)?((?:(?:const|volatile|unsigned|signed|struct|short|long|int|char)\s+)*"
                     r"[A-Za-z_]\w*[\s\*]+)([A-Za-z_]\w*)\s*\(([^;{}]*)\)\s*;")


def cmd_prototypes(args):
    """Declarations against the definitions they are bound to, where the ARM EABI and CodeWarrior part: a 64-bit
    argument on one side only (the EABI starts it at an even register or an 8-aligned stack slot). With --narrow
    also 8- and 16-bit parameters the caller declares wider (the callee on ARM trusts the whole register)."""
    from tools.gen.hwaddr import strip_comments
    decomp = REPO / "external" / "kh-recoded-decomp"
    functions, _ = read_gimple(binary_of(args.build).parent)
    matches = json.loads((decomp / "matches.json").read_text())["matches"]
    at = collections.defaultdict(list)
    for m in matches:
        suffix = re.search(r"0[12][0-9a-f]{6}$", m["symbol"])
        if suffix and (m["source"], m["source_symbol"]) in functions:
            at[int(suffix.group(0), 16)].append((m["module"], (m["source"], m["source_symbol"])))
    found = 0
    for m in matches:
        patched = REPO / "build" / Path(args.build).name / "patched" / m["source"]
        path = patched if patched.exists() else decomp / m["source"]
        if not path.exists():
            continue
        bindings = m.get("bindings", {})
        for d in DECL_RE.finditer(strip_comments(path.read_text(errors="replace"))):
            if d.group(2) not in bindings or d.group(1).split()[0] == "return":
                continue
            here = at.get(int(bindings[d.group(2)], 16) & ~1, [])
            declared = [p for p in split_args(d.group(3)) if p != "void"]
            for key in [k for mod, k in here if mod == m["module"]] or [k for _, k in here]:
                params = functions[key][1]
                wide = [["*" not in p and bool(WIDE_RE.search(p)) for p in side] for side in (declared, params)]
                bad = any(map(any, wide)) and wide[0] != wide[1]
                narrow = args.narrow and any(NARROW_RE.match(p) and not NARROW_RE.match(q)
                                             for q, p in zip(declared, params))
                if bad or narrow:
                    found += 1
                    print("%s: %s(%s)\n    -> %s(%s)" % (m["source"], d.group(2), " ".join(d.group(3).split()), key[1],
                                                      ", ".join(params)))
    print("%d declarations to look at" % found)
    return 0


# ---------------------------------------------------------------- the order of calls

def call_sequences(path):
    """{function: [(what it calls, line, column), ...]} in the order GCC makes the calls, from a unit's gimple dump."""
    out, name = {}, None
    for raw in path.read_text(errors="replace").splitlines():
        if raw and not raw[0].isspace() and raw[0] not in "[{}":
            head = split_definition(GIMPLE_LOC_RE.sub("", raw).strip())
            name = head[1] if head else None
            continue
        loc = GIMPLE_LOC_RE.search(raw)
        m = GIMPLE_CALL_RE.match(GIMPLE_LOC_RE.sub("", raw).strip())
        if name and m and loc and m.group(2) not in ("if", "switch", "return"):
            what = "(pointer)" if re.match(r"_\d+$", m.group(2)) else m.group(2)
            out.setdefault(name, []).append((what, int(loc.group(2)), int(loc.group(3))))
    return out


def cmd_order(args):
    """Functions whose calls GCC makes in another order on x86 than on ARM: C leaves the order open between the
    arguments of a call and the operands of an expression, GCC's targets choose differently, and the ROM has one order
    (tools/romdis.py). It matters where two of the calls have effects on each other, as two random numbers do."""
    builds = [binary_of(b).parent for b in (args.build, args.arm)]
    objects = [Path(o) for o in (builds[0] / "link" / "game_objects.txt").read_text().split()]
    found = 0
    for o in objects:
        rel = o.relative_to(builds[0]) if o.is_absolute() else o
        stem = re.sub(r"\.o$", "", rel.name) + ".*.gimple"
        pair = [next(iter((b / rel).parent.glob(stem)), None) for b in builds]
        if None in pair:  # a unit of data
            continue
        x86, arm = map(call_sequences, pair)
        for name in sorted(set(x86) & set(arm)):
            sides, common = [x86[name], arm[name]], set(x86[name]) & set(arm[name])
            if [c[0] for c in sides[0]] == [c[0] for c in sides[1]]:  # GCC may give one call the place of its expression
                sides = [[c for c in side if c in common] for side in sides]
            if sides[0] == sides[1]:
                continue
            found += 1
            print("%s: %s" % (re.sub(r"^.*?/((?:src|eu)/)", r"\1", str(rel)[:-2]), name))
            moved = [i for i, (a, b) in enumerate(zip(*sides)) if a != b] or [0]
            for side, seq in zip(("x86", "ARM"), sides):
                print("    %s: %s" % (side, ", ".join("%s %d:%d" % c for c in seq[moved[0]:moved[-1] + 1][:12])))
    print("%d functions with calls in another order" % found)
    return 0


# ---------------------------------------------------------------- two runs' calls

def names_at(binary):
    """{address: every name of the function there}: the link's aliases differ between two builds."""
    out = container(["nm", str(binary)], text=True, capture_output=True, check=True).stdout
    names = collections.defaultdict(set)
    for line in out.splitlines():
        w = line.split()
        if len(w) == 3 and w[1] in "tTW" and not w[2].startswith("$"):
            names[int(w[0], 16) & ~1].add(re.sub(r"\.(isra|constprop|part|cold)[.\d]*", "", w[2]))
    return names


def cmd_part(args):
    """Where two runs' KHR_CALLLOG files part: the first call one of them makes and the other does not (calls made in
    another order within `slack` calls are GCC's choice, `order` lists them), or Sora's and the random state differing as the
    same function is entered; with the calls before it."""
    runs = []
    for build, log in ((args.build, args.log), (args.arm, args.arm_log)):
        names = names_at(binary_of(build))
        words = array.array("I", Path(log).read_bytes())
        runs.append([(names.get(fn & ~1, {"?"}), state) for fn, state in zip(words[::2], words[1::2])])
    a, b = runs
    shared = collections.defaultdict(set)  # one name for the aliases of a function in both programs
    for names, _ in a:
        for x in names:
            shared[x] |= names
    label = lambda names: min(set().union(names, *(shared.get(x, ()) for x in names)))  # noqa: E731
    a, b = ([(label(names), state) for names, state in run] for run in runs)
    odd, since, i, at = collections.Counter(), None, 0, None
    n = min(len(a), len(b))
    for i in range(n):
        for (what, _), sign in ((a[i], 1), (b[i], -1)):
            odd[what] += sign
            if not odd[what]:
                del odd[what]
        since = since if odd and since is not None else i if odd else None
        if since is not None and i - since > args.slack:
            at = since
            break
        if not odd and a[i][1] != b[i][1] and a[i][0] == b[i][0]:
            at = i
            break
    if at is None:
        print("%d calls, the same but for their order" % n)
        return 0
    print("call %d of %d and %d; left over: %s" % (at, len(a), len(b), dict(odd)))
    for i in range(max(0, at - args.before), min(n, at + args.after)):
        print("%s %-52s %s" % (" " if a[i][1] == b[i][1] else "S", a[i][0], "" if a[i][0] == b[i][0] else b[i][0]))
    return 1


# ---------------------------------------------------------------- warnings

WARNINGS = ("-Wreturn-type -Wuninitialized -Wmaybe-uninitialized -Warray-bounds=1 -Wstringop-overflow -Wstringop-overread "
            "-Wreturn-local-addr -Wdangling-pointer=2 -Wsequence-point -Wshift-count-overflow -Wshift-count-negative "
            "-Wfree-nonheap-object -Wnonnull -Wrestrict").split()
WARN_RE = re.compile(r"^(\S+?):(\d+):(\d+): warning: (.*) \[(-W[^\]=]+)=?\d?\]$")


def cmd_warnings(args):
    """GCC's own flow analysis over every game unit, on the route or not (the build itself hides warnings)."""
    build = binary_of(args.build).parent
    if not os.environ.get("CONTAINER_ID"):  # the whole pass inside the container
        return container(["python3", "tools/sansweep.py", "warnings", str(build)]).returncode
    ninja = subprocess.run(["ninja", "-C", str(build), "-t", "compdb"], capture_output=True, text=True, check=True).stdout
    commands = [c for c in json.loads(ninja) if "CMakeFiles/game.dir" in c.get("output", "") and " -c " in c["command"]]

    def one(c):
        cmd = c["command"].replace(" -w ", " -w ".replace("-w", " ".join(WARNINGS)))
        cmd = re.sub(r" -o \S+", " -o /dev/null", re.sub(r" -M[DTF]+ (\S+)?", lambda m: " ", cmd)).replace(" -g ", " ")
        cmd = re.sub(r" -MF \S+| -MT \S+| -MD", "", cmd)
        return subprocess.run(cmd, shell=True, cwd=c["directory"], capture_output=True, text=True).stderr

    seen = collections.OrderedDict()
    with ThreadPoolExecutor(os.cpu_count()) as ex:
        for err in ex.map(one, commands):
            for line in err.splitlines():
                m = WARN_RE.match(line)
                if m:
                    seen[m.group(5), short_path(m.group(1)), int(m.group(2)), m.group(4)] = 1
    for kind, f, line, msg in sorted(seen):
        print("%s %s:%d %s" % (kind, f, line, msg))
    print(len(commands), "units;", ", ".join("%s %d" % kc for kc in collections.Counter(k[0] for k in seen).most_common()))
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("libs").set_defaults(fn=cmd_libs)
    p = sub.add_parser("run")
    p.add_argument("build", help="a folder under build/, or a binary")
    p.add_argument("--out", required=True)
    p.add_argument("--rom", default=os.environ.get("KHR_ROM") or str(playtest.DEFAULT_ROM))
    p.add_argument("--scripts", nargs="+", choices=list(playtest.CHAIN))
    p.add_argument("--saves-from", help="another run whose saves the scripts start from (a script then does not "
                   "inherit an earlier one's difference, and all run at once)")
    p.add_argument("--env", action="append", default=[], metavar="NAME=VALUE", help="{script} and {dir} are replaced")
    p.add_argument("--jobs", type=int, default=8)
    p.add_argument("--timeout", type=int, default=900, help="seconds a script may take (exit 124: a hang)")
    p.set_defaults(fn=cmd_run)
    p = sub.add_parser("compare")
    p.add_argument("a")
    p.add_argument("b")
    p.set_defaults(fn=cmd_compare)
    p = sub.add_parser("report")
    p.add_argument("dirs", nargs="+")
    p.add_argument("--all", action="store_true", help="show suppressed sites too")
    p.set_defaults(fn=cmd_report)
    p = sub.add_parser("calls")
    p.add_argument("build", help="the KHR_CALLTRACE build")
    p.add_argument("dirs", nargs="*", help="runs with --env KHR_CALLTRACE={dir}/calls.txt")
    p.add_argument("--static", action="store_true", help="every direct call in the program instead, as the link bound it")
    p.add_argument("--rom", action="store_true", help="what the ROM does at each (capstone and an extracted decomp "
                   "checkout: tools/romdis.py)")
    p.add_argument("--floats", action="store_true", help="also list calls of functions with floating point parameters")
    p.add_argument("--sites", action="store_true", help="every call matched, with what it passes and uses")
    p.add_argument("--unmatched", action="store_true")
    p.set_defaults(fn=cmd_calls)
    p = sub.add_parser("prototypes")
    p.add_argument("build", help="the KHR_CALLTRACE build")
    p.add_argument("--narrow", action="store_true")
    p.set_defaults(fn=cmd_prototypes)
    p = sub.add_parser("order")
    p.add_argument("build", help="the x86 KHR_CALLTRACE build")
    p.add_argument("arm", help="the armhf KHR_CALLTRACE build")
    p.set_defaults(fn=cmd_order)
    p = sub.add_parser("part")
    p.add_argument("build")
    p.add_argument("log", help="its KHR_CALLLOG file")
    p.add_argument("arm")
    p.add_argument("arm_log")
    p.add_argument("--before", type=int, default=20)
    p.add_argument("--after", type=int, default=6)
    p.add_argument("--slack", type=int, default=200)
    p.set_defaults(fn=cmd_part)
    p = sub.add_parser("warnings")
    p.add_argument("build", help="a plain build")
    p.set_defaults(fn=cmd_warnings)
    args = ap.parse_args(argv)
    return args.fn(args)


if __name__ == "__main__":
    sys.exit(main())
