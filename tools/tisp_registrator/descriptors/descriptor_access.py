"""Operator descriptor file listing for the tool: the master JSONs in jsons/<LIB>/."""

import pathlib

OPERATORS_DIR = pathlib.Path(__file__).resolve().parents[3] / "jsons"


def operator_files(dirs=None) -> list:
    """Sorted descriptor paths (jsons/<LIB>/*.json); a name in two files is an error."""
    seen = {}
    for d in dirs or [OPERATORS_DIR]:
        for path in pathlib.Path(d).glob("*/*.json"):
            if path.stem in seen:
                raise ValueError(f"Operator '{path.stem}' is defined twice: {seen[path.stem]} and {path}")
            seen[path.stem] = path
    return [seen[name] for name in sorted(seen)]


def is_inplace(desc: dict) -> bool:
    """True when the operator declares memory.inplace: its output buffer is its input buffer."""
    return bool((desc.get("memory") or {}).get("inplace", False))
