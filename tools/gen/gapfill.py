"""Gap fills: decomp C that is not (yet) matched for US, used by the port.

`port/gapfill.json` lists functions boot needs that have no US C unit, each with a
source inside the decomp checkout (an EU file under `eu/`, or a draft) that does
the same work. The port compiles it like a game unit (with the same flags and the
fixed-address redirection) and the link treats it as the C unit at that US
address, with the bindings given. This is the design's separated non-matching
area: nothing here is counted as matched, and the decomp is not edited.

    [{"module": "arm9", "symbol": "func_02002088", "source": "eu/libs/...c",
      "source_symbol": "OS_InitLock", "bindings": {"OS_LockByWord": "0x020021a4"},
      "why": "..."}]
"""

from __future__ import annotations

import json
from dataclasses import dataclass, field
from pathlib import Path, PurePosixPath

from .decomp import REPO_ROOT, ToolError

DEFAULT = REPO_ROOT / "port" / "gapfill.json"


@dataclass
class GapFill:
    module: str
    symbol: str
    source: str
    source_symbol: str
    bindings: dict[str, int] = field(default_factory=dict)
    why: str = ""


def load(path: Path | None = None, root: Path | None = None) -> list[GapFill]:
    path = Path(path or DEFAULT)
    if not path.is_file():
        return []
    result = []
    for e in json.loads(path.read_text(encoding="utf-8")):
        src = PurePosixPath(e["source"])
        if src.is_absolute() or ".." in src.parts or src.parts[:1] not in (("eu",), ("src",)):
            raise ToolError(f"gap fill {e['symbol']}: source must be under eu/ or src/: {src}")
        if root is not None and not (Path(root) / src).is_file():
            raise ToolError(f"gap fill {e['symbol']}: {src} does not exist in the decomp")
        result.append(GapFill(e["module"], e["symbol"], e["source"], e["source_symbol"],
                              {k: int(v, 0) for k, v in e.get("bindings", {}).items()},
                              e.get("why", "")))
    return result
