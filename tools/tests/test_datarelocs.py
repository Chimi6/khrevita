import shutil
import subprocess

import pytest

from tools.gen import datarelocs


@pytest.mark.skipif(not shutil.which("gcc") or not shutil.which("readelf"), reason="needs gcc and readelf")
def test_object_relocations_name_symbol_and_offset(tmp_path):
    src = tmp_path / "Data_arm9_02000000.c"
    src.write_text("extern int other;\n"
                   "int data_02000010[2] = {1, 2};\n"
                   "void *data_02000000[3] = {(void *)5, &other, data_02000010};\n")
    obj = tmp_path / "d.o"
    subprocess.run(["gcc", "-m32", "-g", "-c", str(src), "-o", str(obj)], check=True)
    rels = sorted(datarelocs.object_relocations(str(obj)))
    assert rels == [("data_02000000", 4, "other"), ("data_02000000", 8, "data_02000010")]
