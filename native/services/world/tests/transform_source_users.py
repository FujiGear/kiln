#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Every Kiln DLL that decodes transforms through transform_layout.h must resolve its own transform source.

The source (g_transform_source) is an inline variable: each DLL that includes the header has its own copy, unresolved
(every field -1) until that DLL calls read_transform_source. A module that decodes without resolving refuses every
read on every build. Modules: native/services/<name> and native/plugins/<name> (one DLL each; tests/ left out)."""
import re
import sys
from pathlib import Path

USE = re.compile(r"\b(transform_decode|transform_position)\s*\(|\bg_transform_source\b")
RESOLVE = re.compile(r"\bread_transform_source\s*\([^;]*\bg_transform_source\b", re.S)


def sources(module: Path):
    for path in sorted(module.rglob("*")):
        if path.suffix in {".cpp", ".h", ".hpp"} and "tests" not in path.relative_to(module).parts:
            if path.name != "transform_layout.h":
                yield path


def main(root: Path) -> int:
    native = root / "native"
    bad, users = [], 0
    for group in ("services", "plugins"):
        for module in sorted(p for p in (native / group).iterdir() if p.is_dir()):
            text = {p: p.read_text(errors="replace") for p in sources(module)}
            uses = [p for p, t in text.items() if USE.search(t)]
            if not uses:
                continue
            users += 1
            if not any(RESOLVE.search(t) for t in text.values()):
                bad.append(f"{module.relative_to(root)}: decodes transforms ({', '.join(p.name for p in uses)}) "
                           "but never calls read_transform_source for its own copy")
    for line in bad:
        print("FAIL", line)
    print(f"transform source users: {users} module(s), {len(bad)} unresolved")
    return 1 if bad or not users else 0


if __name__ == "__main__":
    sys.exit(main(Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[4]))
