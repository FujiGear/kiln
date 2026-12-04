#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify the named altar UI site on supplied, read-only game images."""

import argparse
import copy
import struct
import json
from pathlib import Path
import sys

from capstone import Cs, CS_ARCH_X86, CS_MODE_64, CS_GRP_CALL, CS_GRP_JUMP
from capstone.x86 import X86_OP_IMM

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / "tools/sigport"))

from peimg import Image  # noqa: E402
from sigdb_check import Resolver  # noqa: E402
import sides  # noqa: E402

NAME = "limits/AltarUiFill"
FEATURE = "limits.altar_ui_layout"
DOC = ROOT / "sigdb/symbols/client.d/altar-ui-guard.json"


CHAIN = ["@limits/AltarUiInit", "limits/AltarUiGrow", "@limits/AltarUiGrow.tail", "limits/AltarUiGrowTail",
         "@limits/AltarUiGrowTail.allocator"]


def allocator_chain(image, symbols, values):
    """The instructions behind limits/ui.allocator, independently of the capture patterns."""
    disasm = Cs(CS_ARCH_X86, CS_MODE_64)
    grow, tail = symbols["limits/AltarUiGrow"]["rva"], symbols["limits/AltarUiGrowTail"]["rva"]
    jump = [i for i in disasm.disasm(image.img[grow:grow + 80], grow) if i.mnemonic == "jmp"]
    assert jump and int(jump[0].op_str, 16) == tail, (hex(grow), jump)
    code = list(disasm.disasm(image.img[tail:tail + 0x100], tail))
    word = f"qword ptr [rcx + {values['allocator']:#x}]"
    assert any((i.mnemonic, i.op_str) == ("mov", "rax, " + word) for i in code)
    assert any((i.mnemonic, i.op_str) == ("test", f"byte ptr [rcx + {values['allocator']:#x}], 1") for i in code)
    assert all(symbols[name]["ok"] for name in CHAIN), {name: symbols[name] for name in CHAIN}


def lost_probes(image, doc):
    """A lost capture holds limits.altar_ui_layout and nothing else: the client's other features do not list them."""
    merged = sides.merged(ROOT / "sigdb/symbols/client.json")
    for name in CHAIN + ["limits/ui.allocator"]:
        users = {f for f, d in merged["features"].items() if name in d.get("symbols", []) + d.get("constants", [])}
        assert users == {FEATURE}, (name, users)
    for probe in [n for n in CHAIN if n.startswith("@")]:
        cut = copy.deepcopy(doc)
        del cut["symbols"][probe]
        _, _, features = Resolver(image, cut).run()
        assert not features[FEATURE], probe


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
    assert 0 < values["array"] <= 0x1000000 - 40 and values["array"] % 8 == 0
    assert 0 <= values["list"] <= 0x7f - 24 and values["list"] % 8 == 0
    assert values["list"] + 40 <= values["stride"] <= 0x10000 and values["stride"] % 8 == 0
    # Since 0.2.0-dev.32.16 the allocator word comes from the list's own grow callback: the base-info initializer
    # stores limits/AltarUiGrow into the list's grow slot, it tail-calls limits/AltarUiGrowTail, and that reads the
    # word (and its inline-storage bit) at the list + limits/ui.allocator: the word after grow.
    assert values["allocator"] == values["grow"] - values["list"] + 8, values
    assert values["list"] + values["allocator"] + 8 <= values["stride"]
    allocator_chain(image, symbols, values)
    lost_probes(image, doc)
    site = found["rva"]
    disasm = Cs(CS_ARCH_X86, CS_MODE_64)
    disasm.detail = True
    # Check the real instructions independently of where the porter's search pattern starts or ends.
    code = list(disasm.disasm(image.img[site - 8:site + 77], site - 8))
    load_base, index, compare, branch, array, stride, used, *_, push = code
    assert load_base.mnemonic == "movzx" and load_base.op_str.startswith("r15d, byte ptr [rbp")
    assert (index.mnemonic, index.op_str) == ("mov", "eax, r15d")
    assert compare.address == site and compare.size == 7
    assert (compare.mnemonic, compare.op_str) == ("cmp", f"r15, qword ptr [r13 + {values['count']:#x}]")
    assert (array.mnemonic, array.op_str) == ("mov", f"r14, qword ptr [r13 + {values['array']:#x}]")
    assert (stride.mnemonic, stride.op_str) == ("imul", f"rsi, rax, {values['stride']:#x}")
    assert (used.mnemonic, used.op_str) == ("mov", f"rdx, qword ptr [r14 + rsi + {values['used']:#x}]")
    for mnemonic, expected in [("lea", f"r8, [rdi + {values['capacity']:#x}]"),
                               ("mov", f"rax, qword ptr [rdi + {values['grow']:#x}]"),
                               ("lea", f"rcx, [rdi + {values['list']:#x}]")]:
        assert any((i.mnemonic, i.op_str) == (mnemonic, expected) for i in code)
    assert branch.mnemonic == "jae" and branch.size == 6
    assert push.mnemonic == "call" and push.op_str == "rax"
    target = int(branch.op_str, 16)
    assert target > push.address and target == symbols["limits/AltarUiNext"]["rva"]
    step = list(disasm.disasm(image.img[target:target + 35], target))
    assert [i.mnemonic for i in step] == ["mov", "lea", "mov", "call", "test", "jne", "mov"]
    assert step[4].op_str == "al, al" and int(step[5].op_str, 16) < load_base.address
    assert step[-1].op_str.startswith("r15, qword ptr [rsp + ")
    # The skipped index is dead until the next altar loads a fresh one. A failed
    # base query on that next iteration uses the same iterator path.
    loop = int(step[5].op_str, 16)
    lead = list(disasm.disasm(image.img[loop:load_base.address], loop))
    assert lead[-1].mnemonic == "jne" and int(lead[-1].op_str, 16) == target
    for ins in lead:
        assert all(not ins.reg_name(r).startswith("r15") for r in ins.regs_access()[0])
    # A far detour can relocate the first 20 bytes. No direct branch elsewhere
    # in this function may enter the middle of those relocated instructions.
    pdata, size = image.sections[".pdata"]
    first, end = next((first, end) for first, end, _ in struct.iter_unpack("<III", image.img[pdata:pdata + size // 12 * 12])
                      if first <= site < end)
    assert first <= loop and target + 35 <= end
    for ins in disasm.disasm(image.img[first:end], first):
        if (ins.group(CS_GRP_JUMP) or ins.group(CS_GRP_CALL)) and ins.operands[0].type == X86_OP_IMM:
            assert not site < ins.operands[0].imm < site + 20, ins
    # A jump into the remaining fill can still match the primary signature. The
    # feature's scoped iterator probe must refuse that destination during a port.
    changed = copy.copy(image)
    data = bytearray(image.img)
    struct.pack_into("<i", data, branch.address + 2, push.address + push.size - branch.address - branch.size)
    changed.img = data
    wrong_symbols, _, wrong_features = Resolver(changed, doc).run()
    assert wrong_symbols[NAME]["ok"] and not wrong_features[FEATURE]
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
