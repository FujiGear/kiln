#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify the named altar UI site on supplied, read-only game images."""

import argparse
import json
from pathlib import Path
import sys

from capstone import Cs, CS_ARCH_X86, CS_MODE_64

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / "tools/sigport"))

from peimg import Image  # noqa: E402
from sigdb_check import Resolver, parse  # noqa: E402

NAME = "limits/AltarUiFill"
FEATURE = "limits.altar_ui_layout"
DOC = ROOT / "sigdb/symbols/client.d/altar-ui-guard.json"


def check(path, side, doc):
    image = Image(path)
    symbols, constants, features = Resolver(image, doc).run()
    found = symbols[NAME]
    if side == "server":
        assert not found["ok"] and "0 matches" in found["error"], found
        print(f"{path.parent.name}: no base-menu match")
        return

    assert found["ok"] and features[FEATURE], found
    values = {name.removeprefix("limits/ui."): row["value"] for name, row in constants.items()}
    assert values["count"] == values["array"] + 8
    assert values["used"] == values["list"] + 8
    assert values["capacity"] == values["list"] + 16
    assert values["grow"] == values["list"] + 24
    strategy, = doc["symbols"][NAME]["find"]
    _, _, length = parse(strategy["pattern"])
    # Match the live code range the native installer checks before patching.
    assert length == 85 and strategy["offset"] == 8
    site = found["rva"]
    start = site - strategy["offset"]
    disasm = Cs(CS_ARCH_X86, CS_MODE_64)
    code = list(disasm.disasm(image.img[start:start + length], start))
    load_base, _, compare, branch, *_, push = code
    assert load_base.mnemonic == "movzx" and load_base.op_str.startswith("r15d, byte ptr")
    assert compare.address == site and compare.size == 7
    assert compare.mnemonic == "cmp" and compare.op_str == f"r15, qword ptr [r13 + {values['count']:#x}]"
    assert branch.mnemonic == "jae" and branch.size == 6
    assert push.mnemonic == "call" and push.op_str == "rax"
    assert int(branch.op_str, 16) >= start + length
    print(f"{path.parent.name}: cmp RVA {site:#x}, jae {branch.op_str}, UI array {values['array']:#x}, "
          f"base stride {values['stride']:#x}, altar vector {values['list']:#x}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--client", type=Path, action="append", required=True)
    parser.add_argument("--server", type=Path, action="append", default=[])
    args = parser.parse_args()
    doc = json.loads(DOC.read_text())
    for path in args.client:
        check(path, "client", doc)
    for path in args.server:
        check(path, "server", doc)


if __name__ == "__main__":
    main()
