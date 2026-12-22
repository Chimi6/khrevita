import shutil
import subprocess

import pytest

from tools.gen import elf32, link
from tools.gen.elf32 import ObjectSymbols
from tools.gen.link import DsdSymbol, Module, Unit


def modules():
    arm9 = Module("arm9", spans=[("code", 0x02000000, 0x02001000),
                                 ("bss", 0x02001000, 0x02002000)])
    for name, kind, addr, size in [("func_02000000", "function", 0x02000000, 0x40),
                                   ("func_02000040", "function", 0x02000040, 0x40),
                                   ("func_02000080", "function", 0x02000080, 0x40),
                                   ("data_02001000", "bss", 0x02001000, 0),
                                   ("data_02001100", "bss", 0x02001100, 0)]:
        arm9.symbols[addr] = DsdSymbol(name, kind, addr, size)
    ov0 = Module("ov000", spans=[("code", 0x02100000, 0x02100100)])
    ov0.symbols[0x02100000] = DsdSymbol("func_ov000_02100000", "function", 0x02100000, 0x40)
    ov1 = Module("ov001", spans=[("code", 0x02100000, 0x02100100)])
    ov1.symbols[0x02100000] = DsdSymbol("func_ov001_02100000", "function", 0x02100000, 0x40)
    return {"arm9": arm9, "ov000": ov0, "ov001": ov1}


def obj(defined=(), undefined=(), called=()):
    o = ObjectSymbols()
    for name in defined:
        o.defined[name] = "func"
        o.sizes[name] = 4
    for name in undefined:
        o.undefined[name] = name in called
    return o


def c_unit(source, module, symbol, source_symbol, address, bindings=None):
    return Unit(source, module, "c", symbol, source_symbol, address, 0x40, 0, bindings or {})


def test_bound_name_becomes_alias_to_the_definition():
    units = {"a.c": c_unit("a.c", "arm9", "func_02000000", "First_02000000", 0x02000000),
             "b.c": c_unit("b.c", "arm9", "func_02000040", "Second_02000040", 0x02000040,
                           {"First": 0x02000001})}
    objs = {"a.c": obj(["First_02000000"]), "b.c": obj(["Second_02000040"], ["First"], ["First"])}
    res = link.resolve(modules(), units, objs, set())
    assert res.aliases == {"First": "First_02000000"}
    assert not res.renames and not res.stubs


def test_missing_function_and_data_become_stubs():
    units = {"b.c": c_unit("b.c", "arm9", "func_02000040", "Second_02000040", 0x02000040,
                           {"Helper": 0x02000080, "gBuf": 0x02001000})}
    objs = {"b.c": obj(["Second_02000040"], ["Helper", "gBuf"], ["Helper"])}
    res = link.resolve(modules(), units, objs, set())
    assert res.stubs["func_02000080"].kind == "func"
    assert res.stubs["data_02001000"].kind == "data"
    assert res.stubs["data_02001000"].size == 0x100   # gap to the next DS symbol
    assert res.aliases["Helper"] == "func_02000080"
    text = link.stubs_c(res)
    assert 'khr_stub_hit("func_02000080", "arm9", 0x02000080u)' in text
    assert "unsigned char data_02001000[256]" in text


def test_overlay_duplicates_are_renamed_and_references_follow():
    units = {"x.c": c_unit("x.c", "ov000", "func_ov000_02100000", "Same_02100000", 0x02100000),
             "y.c": c_unit("y.c", "ov001", "func_ov001_02100000", "Same_02100000", 0x02100000),
             "z.c": c_unit("z.c", "ov001", "func_02000000", "Caller_02000000", None,
                           {"Same_02100000": 0x02100000})}
    objs = {"x.c": obj(["Same_02100000"]), "y.c": obj(["Same_02100000"]),
            "z.c": obj(["Caller_02000000"], ["Same_02100000"], ["Same_02100000"])}
    res = link.resolve(modules(), units, objs, set())
    assert res.renames["y.c"] == {"Same_02100000": "Same_02100000__ov001"}
    assert res.renames["z.c"] == {"Same_02100000": "Same_02100000__ov001"}
    assert [d["name"] for d in res.duplicates] == ["Same_02100000"]


def test_same_module_duplicates_are_weakened():
    units = {"p.c": c_unit("p.c", "arm9", "func_02000000", "P_02000000", 0x02000000),
             "q.c": c_unit("q.c", "arm9", "func_02000040", "Q_02000040", 0x02000040)}
    objs = {"p.c": obj(["P_02000000", "sShared"]), "q.c": obj(["Q_02000040", "sShared"])}
    res = link.resolve(modules(), units, objs, set())
    assert "sShared" in res.weaken["q.c"] and "p.c" not in res.weaken
    assert "q.c" not in res.renames


def test_host_names_are_renamed_and_never_aliased():
    units = {"m.c": c_unit("m.c", "arm9", "func_02000000", "main", 0x02000000),
             "s.c": c_unit("s.c", "arm9", "func_02000040", "strlen_02000040", 0x02000040),
             "u.c": c_unit("u.c", "arm9", "func_02000080", "User_02000080", 0x02000080,
                           {"strlen": 0x02000040})}
    objs = {"m.c": obj(["main"]), "s.c": obj(["strlen_02000040"]),
            "u.c": obj(["User_02000080"], ["strlen", "memcpy"], ["strlen", "memcpy"])}
    res = link.resolve(modules(), units, objs, {"strlen", "memcpy"} | link.RESERVED_HOST)
    assert res.renames["m.c"] == {"main": "khr_game_main"}
    assert res.renames["u.c"] == {"strlen": "strlen_02000040"}   # not an alias
    assert "strlen" not in res.aliases
    assert res.left_to_host == {"memcpy": ["u.c"]}


def test_absolute_addresses_get_absolute_symbols():
    units = {"b.c": c_unit("b.c", "arm9", "func_02000040", "B_02000040", 0x02000040,
                           {"REG_X": 0x04000208})}
    objs = {"b.c": obj(["B_02000040"], ["REG_X"])}
    res = link.resolve(modules(), units, objs, set())
    assert res.aliases["abs_04000208"] == "khr_hw_io + 0x208"   # the register model
    assert res.aliases["REG_X"] == "abs_04000208"


def test_host_storage_follows_khr_hw_mapping():
    assert link.host_storage(0x02fffc30) == "khr_hw_shared + 0xc30"
    assert link.host_storage(0x027ffc30) == "khr_hw_shared + 0xc30"
    assert link.host_storage(0x04100010) == "khr_hw_io + 0x2010"
    assert link.host_storage(0x05000400) == "khr_hw_pal + 0x400"
    assert link.host_storage(0x00000040) is None


def test_port_definition_replaces_stub_and_overrides_game_unit():
    units = {"a.c": c_unit("a.c", "arm9", "func_02000000", "First_02000000", 0x02000000),
             "b.c": c_unit("b.c", "arm9", "func_02000040", "Second_02000040", 0x02000040,
                           {"First": 0x02000001, "Asm": 0x02000080})}
    objs = {"a.c": obj(["First_02000000"]),
            "b.c": obj(["Second_02000040"], ["First", "Asm"], ["First", "Asm"])}
    port = {"First_02000000": ("arm9", 0x02000000), "Asm_02000080": ("arm9", 0x02000080)}
    res = link.resolve(modules(), units, objs, set(), port)
    assert res.aliases["Asm"] == "Asm_02000080" and not res.stubs
    assert res.aliases["First"] == "First_02000000"
    assert "First_02000000" in res.weaken["a.c"]          # the game's copy yields
    assert res.overridden == ["a.c:First_02000000"]


def test_port_reference_to_a_game_name_resolves():
    units = {"a.c": c_unit("a.c", "arm9", "func_02000000", "First_02000000", 0x02000000)}
    objs = {"a.c": obj(["First_02000000"])}
    res = link.resolve(modules(), units, objs, set(), {}, {"data_02001000": False})
    assert res.stubs["data_02001000"].kind == "data"


def test_placed_module_data_moves_into_runtime_storage():
    mods = modules()
    mods["dtcm"] = Module("dtcm", spans=[("data", 0x027e0000, 0x027e0100)])
    mods["dtcm"].symbols[0x027e0058] = DsdSymbol("data_027e0058", "data", 0x027e0058, 0x10)
    units = {"d.c": Unit("d.c", "dtcm", "data", address=0x027e0058, end=0x027e0068)}
    o = ObjectSymbols()
    o.defined["data_027e0058"] = "object"
    o.sizes["data_027e0058"] = 0x10
    res = link.resolve(mods, units, {"d.c": o}, set())
    assert res.renames["d.c"] == {"data_027e0058": "khr_init_data_027e0058"}
    assert res.aliases["data_027e0058"] == "khr_hw_dtcm + 0x58"
    assert "khr_copy(khr_hw_dtcm + 0x58, khr_init_data_027e0058, 16u)" in link.stubs_c(res)


def test_module_image_keeps_ds_layout_and_drops_bss_copies():
    mods = modules()
    units = {"d.c": Unit("d.c", "arm9", "data", address=0x02001000, end=0x02001100),
             "b.c": Unit("b.c", "arm9", "data", address=0x02001100, end=0x02001140, bss=True)}
    d, b = ObjectSymbols(), ObjectSymbols()
    d.defined["data_02001000"] = "object"
    d.sizes["data_02001000"] = 8
    b.defined["data_02001100"] = "common"
    b.sizes["data_02001100"] = 0x40
    res = link.resolve(mods, units, {"d.c": d, "b.c": b}, set())
    assert res.images["arm9"] == ("khr_image_arm9", 0x02001000, 0x140)
    assert res.aliases["data_02001100"] == "khr_image_arm9 + 0x100"
    assert "data_02001100" in res.weaken["b.c"] and "b.c" not in res.renames
    text = link.stubs_c(res)
    assert "unsigned char khr_image_arm9[0x140]" in text
    assert 'khr_module_init(const char *module)' in text


def test_unbound_reference_resolves_by_name_in_own_module_first():
    data = Unit("d.c", "ov001", "data", address=0x02100080, end=0x02100090)
    units = {"d.c": data,
             "x.c": c_unit("x.c", "ov000", "func_ov000_02100000", "func_ov000_02100000", 0x02100000)}
    objs = {"d.c": obj([], ["func_ov001_02100000"]), "x.c": obj(["func_ov000_02100000"])}
    res = link.resolve(modules(), units, objs, set())
    assert "func_ov001_02100000" in res.stubs
    assert res.stubs["func_ov001_02100000"].module == "ov001"


def test_map_objects_by_path_tail():
    objects = ["/b/CMakeFiles/game.dir/external/kh/src/arm9/a.c.o",
               "/b/CMakeFiles/game.dir/patched/src/ov001/src/x.c.o"]
    mapping = link.map_objects(objects, {"src/arm9/a.c", "src/ov001/src/x.c"})
    assert mapping == {"src/arm9/a.c": objects[0], "src/ov001/src/x.c": objects[1]}


@pytest.mark.skipif(shutil.which("gcc") is None, reason="needs gcc")
def test_elf_reader_on_a_real_object(tmp_path):
    src = tmp_path / "t.c"
    src.write_text("extern int gData; extern void callee(void);\n"
                   "int defined_var = 1; int common_var;\n"
                   "void f(void) { callee(); gData = 2; }\n")
    out = tmp_path / "t.o"
    proc = subprocess.run(["gcc", "-m32", "-fcommon", "-fno-pie", "-O2", "-c", str(src),
                           "-o", str(out)], capture_output=True)
    if proc.returncode:
        pytest.skip("gcc -m32 not available")
    syms = elf32.read(out.read_bytes())
    assert syms.defined["f"] == "func" and syms.defined["defined_var"] == "object"
    assert syms.defined["common_var"] == "common"
    assert syms.undefined == {"callee": True, "gData": False}


def test_taken_address_binds_to_the_overlay_its_name_gives():
    # ov022 code stores ov001's callback (a Thumb address, not called) where
    # ov000 also has something at that address
    units = {"ov1.c": c_unit("ov1.c", "ov001", "func_ov001_02100000", "Cb_02100000", 0x02100000),
             "ov0.c": c_unit("ov0.c", "ov000", "func_ov000_02100000", "Other_02100000", 0x02100000),
             "m.c": c_unit("m.c", "arm9", "func_02000040", "Second_02000040", 0x02000040,
                           {"func_ov001_02100000": 0x02100001})}
    objs = {"ov1.c": obj(["Cb_02100000"]), "ov0.c": obj(["Other_02100000"]),
            "m.c": obj(["Second_02000040"], ["func_ov001_02100000"])}
    res = link.resolve(modules(), units, objs, set())
    assert res.aliases["func_ov001_02100000"] == "Cb_02100000"


def test_thumb_binding_named_for_the_wrong_overlay_goes_to_the_thumb_function():
    # ov001 calls func_ov000_02100000 with a Thumb address; ov000 has an ARM
    # routine there and ov001 the Thumb one: the instruction set decides
    mods = modules()
    mods["ov000"].symbols[0x02100000] = link.DsdSymbol("func_ov000_02100000", "function", 0x02100000, 0x90, False)
    mods["ov001"].symbols[0x02100000] = link.DsdSymbol("func_ov001_02100000", "function", 0x02100000, 0x34, True)
    units = {"ov1.c": c_unit("ov1.c", "ov001", "func_ov001_02100000", "Thumb_02100000", 0x02100000),
             "ov0.c": c_unit("ov0.c", "ov000", "func_ov000_02100000", "Arm_02100000", 0x02100000),
             "m.c": c_unit("m.c", "ov001", "func_ov001_02000040", "Caller_02000040", 0x02000040,
                           {"func_ov000_02100000": 0x02100001})}
    objs = {"ov1.c": obj(["Thumb_02100000"]), "ov0.c": obj(["Arm_02100000"]),
            "m.c": obj(["Caller_02000040"], ["func_ov000_02100000"])}
    res = link.resolve(mods, units, objs, set())
    assert res.aliases["func_ov000_02100000"] == "Thumb_02100000"


def test_pointers_in_a_data_stub_get_host_addresses_and_a_split_stub_is_merged():
    # ov001 data with no data unit (a stub filled from the ROM) holding two
    # pointers: one to an arm9 function, one past a bogus DS symbol at 0x02100086
    # that splits the table mid-word; both stubs become one, the second an alias
    mods = modules()
    ov1 = mods["ov001"]
    ov1.spans.append(("data", 0x02100080, 0x02100100))
    ov1.symbols[0x02100080] = DsdSymbol("data_ov001_02100080", "data", 0x02100080, 6)
    ov1.symbols[0x02100086] = DsdSymbol("data_ov001_02100086", "data", 0x02100086, 0xa)
    ov1.relocs[0x02100080] = (0x02000040, "main")
    ov1.relocs[0x02100084] = (0x02000000, "main")
    units = {"a.c": c_unit("a.c", "arm9", "func_02000000", "First_02000000", 0x02000000),
             "b.c": c_unit("b.c", "arm9", "func_02000040", "Second_02000040", 0x02000040),
             "u.c": c_unit("u.c", "ov001", "func_ov001_02100000", "User_02100000", 0x02100000,
                           {"gTable": 0x02100080, "gSplit": 0x02100086})}
    objs = {"a.c": obj(["First_02000000"]), "b.c": obj(["Second_02000040"]),
            "u.c": obj(["User_02100000"], ["gTable", "gSplit"])}
    res = link.resolve(mods, units, objs, set())
    assert "data_ov001_02100086" not in res.stubs
    assert res.aliases["data_ov001_02100086"] == "data_ov001_02100080 + 0x6"
    assert res.stubs["data_ov001_02100080"].size == 0x10
    assert res.stub_relocs == [("data_ov001_02100080", 0, "Second_02000040"),
                               ("data_ov001_02100080", 4, "First_02000000")]
    text = link.stubs_c(res)
    assert '{"ov001", 0x02100080u, 16u, data_ov001_02100080},' in text
    assert '{"ov001", data_ov001_02100080, 4u, (const char *)(const void *)First_02000000},' in text


def test_a_data_stub_runs_past_an_unreferenced_ds_symbol_inside_a_pointer_word():
    # the same kind of table with no size in symbols.txt: the bogus symbol at
    # 0x02100086 is not referenced, so it is no stub to merge, but the table's
    # size must not stop at it (the pointer at +8 would be lost)
    mods = modules()
    ov1 = mods["ov001"]
    ov1.spans.append(("data", 0x02100080, 0x02100100))
    ov1.symbols[0x02100080] = DsdSymbol("data_ov001_02100080", "data", 0x02100080, 0)
    ov1.symbols[0x02100086] = DsdSymbol("data_ov001_02100086", "data", 0x02100086, 0)
    ov1.symbols[0x0210008c] = DsdSymbol("data_ov001_0210008c", "data", 0x0210008c, 0)
    for site, to in ((0x02100080, 0x02000040), (0x02100084, 0x02000000), (0x02100088, 0x02000040)):
        ov1.relocs[site] = (to, "main")
    units = {"a.c": c_unit("a.c", "arm9", "func_02000000", "First_02000000", 0x02000000),
             "b.c": c_unit("b.c", "arm9", "func_02000040", "Second_02000040", 0x02000040),
             "u.c": c_unit("u.c", "ov001", "func_ov001_02100000", "User_02100000", 0x02100000,
                           {"gTable": 0x02100080})}
    objs = {"a.c": obj(["First_02000000"]), "b.c": obj(["Second_02000040"]),
            "u.c": obj(["User_02100000"], ["gTable"])}
    res = link.resolve(mods, units, objs, set())
    assert res.stubs["data_ov001_02100080"].size == 0xc
    assert res.stub_relocs == [("data_ov001_02100080", 0, "Second_02000040"),
                               ("data_ov001_02100080", 4, "First_02000000"),
                               ("data_ov001_02100080", 8, "Second_02000040")]


def shared_menu_modules():
    # two menu hosts (ov002, ov003) hold a routine at 0x02100000; ov004, a
    # sub-screen above both, calls it; ov005 lies over ov004 itself
    mods = modules()
    for n in ("ov002", "ov003"):
        m = Module(n, spans=[("code", 0x02100000, 0x02100100)])
        m.symbols[0x02100000] = DsdSymbol(f"func_{n}_02100000", "function", 0x02100000, 0x40)
        mods[n] = m
    mods["ov004"] = Module("ov004", spans=[("code", 0x02200000, 0x02200100)])
    m = Module("ov005", spans=[("code", 0x02200080, 0x02200200)])
    m.symbols[0x02100000] = DsdSymbol("func_ov005_02100000", "function", 0x02100000, 0x40)
    mods["ov005"] = m
    units = {f"{n}.c": c_unit(f"{n}.c", n, f"func_{n}_02100000", f"R{n}_02100000", 0x02100000)
             for n in ("ov002", "ov003")}
    objs = {f"{n}.c": obj([f"R{n}_02100000"]) for n in ("ov002", "ov003")}
    return mods, units, objs


def test_call_to_an_address_two_loadable_overlays_hold_goes_through_a_dispatch_thunk():
    mods, units, objs = shared_menu_modules()
    mods["ov004"].relocs[0x02200010] = (0x02100000, "overlays(2,3)")
    units["c.c"] = c_unit("c.c", "ov004", "func_ov004_02200000", "Caller_02200000", 0x02200000,
                          {"func_ov002_02100000": 0x02100000})
    objs["c.c"] = obj(["Caller_02200000"], ["func_ov002_02100000"], ["func_ov002_02100000"])
    res = link.resolve(mods, units, objs, set())
    thunk = "khr_dispatch_02100000_ov002_ov003"
    assert res.aliases["func_ov002_02100000"] == thunk
    assert res.dispatch[thunk] == (0x02100000, [("ov002", "Rov002_02100000"),
                                                ("ov003", "Rov003_02100000")])
    text = link.stubs_c(res)
    assert "static const unsigned char ids[] = {2, 3};" in text
    assert "fns[khr_overlay_pick(ids, 2, 0x02100000u)]" in text


def test_relocation_and_overlap_overrule_the_overlay_a_name_gives():
    # ov004 names ov005's routine, but ov005 lies over ov004 (never loaded with
    # it) and the relocation names ov003
    mods, units, objs = shared_menu_modules()
    mods["ov004"].relocs[0x02200010] = (0x02100000, "overlay(3)")
    units["c.c"] = c_unit("c.c", "ov004", "func_ov004_02200000", "Caller_02200000", 0x02200000,
                          {"func_ov005_02100000": 0x02100000})
    objs["c.c"] = obj(["Caller_02200000"], ["func_ov005_02100000"], ["func_ov005_02100000"])
    res = link.resolve(mods, units, objs, set())
    assert res.aliases["func_ov005_02100000"] == "Rov003_02100000"
    assert not res.dispatch


def test_relocation_overrules_a_bound_name_another_overlay_defines():
    # ov004 calls 0x02100000 by ov002's unit name; the relocation names ov003
    mods, units, objs = shared_menu_modules()
    mods["ov004"].relocs[0x02200010] = (0x02100000, "overlay(3)")
    units["c.c"] = c_unit("c.c", "ov004", "func_ov004_02200000", "Caller_02200000", 0x02200000,
                          {"Rov002_02100000": 0x02100000})
    objs["c.c"] = obj(["Caller_02200000"], ["Rov002_02100000"], ["Rov002_02100000"])
    res = link.resolve(mods, units, objs, set())
    assert res.renames["c.c"] == {"Rov002_02100000": "Rov003_02100000"}

def test_library_symbols_reads_static_archives():
    from tools.gen import elf32
    # an archive with a symbol table member and no ELF members: no names, no error
    body = b"\0\0\0\0"
    header = b"/".ljust(16) + b"0".ljust(12) + b"0".ljust(6) + b"0".ljust(6) + b"644".ljust(8) \
        + str(len(body)).encode().ljust(10) + b"`\n"
    assert elf32.library_symbols(b"!<arch>\n" + header + body) == set()


def test_data_globals_without_an_address_suffix_are_placed_in_reverse_source_order():
    text = ("#include \"x.h\"\n\nextern void Enter(void);\n\nvoid (*gTail[3])(void) = {\n    Enter,\n};\n\n"
            "void (*gFirst[1])(void) = {\n    Enter,\n};\n")
    unit = Unit("t.c", "arm9", "data", address=0x02001000, end=0x02001010,
                definitions=link.DEFINITION_RE.findall(text))
    assert unit.definitions == ["gTail", "gFirst"]
    o = ObjectSymbols()
    o.defined.update(gTail="object", gFirst="object")
    o.sizes.update(gTail=12, gFirst=4)
    user = c_unit("b.c", "arm9", "func_02000040", "Second_02000040", 0x02000040, {"gTable": 0x02001000})
    res = link.resolve(modules(), {"t.c": unit, "b.c": user},
                       {"t.c": o, "b.c": obj(["Second_02000040"], ["gTable"])}, set())
    assert unit.addresses == {"gFirst": 0x02001000, "gTail": 0x02001004}
    assert not res.stubs and not res.problems
    assert {(p[1], p[3]) for p in res.placed} == {("gFirst", 0), ("gTail", 4)}
