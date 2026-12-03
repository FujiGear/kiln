#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check active-altar hook contracts on read-only game copies, using a matching build record."""
import argparse
import hashlib
import json
from pathlib import Path
import sys

from capstone import Cs, CS_ARCH_X86, CS_MODE_64

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools" / "sigport"))
from peimg import Image  # noqa: E402


def check(condition, message):
    if not condition:
        raise AssertionError(message)
    print("PASS " + message)


def run(side, exe, scan):
    image = Image(str(exe))
    report = json.loads(scan.read_text())
    check(report["sha256"] == hashlib.sha256(exe.read_bytes()).hexdigest() and report["side"] == side,
          f"{side} build record identifies this PE image")
    decoder = Cs(CS_ARCH_X86, CS_MODE_64)

    def symbol(name):
        return int(report["symbols"][name], 16)

    def constant(name):
        return int(report["constants"][name], 16)

    def decode(addr, size):
        return [(i.address, f"{i.mnemonic} {i.op_str}".strip())
                for i in decoder.disasm(image.img[addr:addr + size], addr)]

    def instructions(addr, size):
        return [op for _, op in decode(addr, size)]

    check(report["features"]["rules.active_altar_placement"], f"{side} scoped placement feature resolves")
    check(report["features"]["rules.active_altar_removal"], f"{side} scoped removal feature resolves")
    outer = symbol("rules/CursorFlags")
    core = symbol("rules/AltarCursorMain")
    call_return = symbol("rules/AltarCursorMainReturn")
    capture = symbol("rules/AltarPlacementCapture")
    final = symbol("rules/AltarPlacementFinal")
    removal = symbol("rules/AltarRemovalInhibitor")
    item_offset = constant("rules/altar.query_item")
    zones = constant("rules/altar.zones")
    helper_frame = -constant("rules/altar.helper_frame")
    outer_locals = constant("rules/altar.outer_locals")
    bounds = constant("rules/altar.bounds")
    bounds_end = constant("rules/altar.bounds_end")
    check(instructions(outer, 32)[3:] == ["push rbp", "push r14", "push r15", "lea rbp, [rsp - 0x40]", f"sub rsp, {outer_locals:#x}"],
          f"{side} outer caller frame is rsp + {outer_locals + 32:#x}")
    check(instructions(call_return - 5, 5) == [f"call {core:#x}"], f"{side} capture's return address follows the helper call")
    prologue = instructions(core, 47)
    check(prologue[:7] == ["mov rax, rsp", "push rbp", "push rsi", "push rdi", "push r12", "push r13", f"lea rbp, [rax - {helper_frame:#x}]"],
          f"{side} helper caller return is at rbp + {helper_frame:#x}")
    check(all(x in prologue for x in ["mov rdi, rcx", f"mov rcx, qword ptr [r9 + {item_offset:#x}]", "mov r13, r9", "mov rsi, rdx"]),
          f"{side} helper keeps flags, query and Access in rdi, r13 and rsi")
    coverage_args = instructions(capture, 43)
    check(coverage_args[:2] == [f"mov rcx, qword ptr [rsi + {zones:#x}]", f"lea rdx, [rbp + {bounds:#x}]"] and
          f"lea rdx, [rbp + {bounds_end:#x}]" in coverage_args and bounds_end - bounds == 24,
          f"{side} capture is before the game's two ordered bounds at rbp + {bounds:#x} and {bounds_end:#x}")
    check(instructions(final, 20)[:4] == [f"lea r11, [rsp + {outer_locals:#x}]", "mov rbx, qword ptr [r11 + 0x20]",
                                         "mov rsi, qword ptr [r11 + 0x28]", "mov rdi, qword ptr [r11 + 0x30]"],
          f"{side} final hook comes before restoring flags, Access and query registers")
    check(outer < symbol("rules/CursorFlagsStored") < symbol("rules/CursorFlagsOccupied") < final,
          f"{side} scoped verdict follows both stock waiver sites")

    report_site = symbol("rules/CursorReported")
    report_ctx = constant("rules/cursor.cctx")
    primary = constant("rules/cursor.primary")
    secondary = constant("rules/cursor.secondary")
    report_bytes = instructions(report_site - 0x100, 0x108)
    check(f"lea rdx, [rbp + {report_ctx:#x}]" in report_bytes and f"call {outer:#x}" in report_bytes and
          all(f"or dword ptr [rax + {off:#x}], 0x100" in report_bytes for off in (primary, secondary)),
          f"{side} authority merges reported occupancy only after checking placement")
    # Verify the authority computes the two words that it later merges. Each call receives the same cursor
    # and Access whose pointers the scoped report checks, with its own primary or secondary output word.
    calls = []
    for at in range(report_site - 560, report_site):
        if image.img[at] != 0xE8 or at + 5 + int.from_bytes(image.img[at + 1:at + 5], "little", signed=True) != outer:
            continue
        start = image.img.rfind(bytes.fromhex("48 8B 8D"), at - 70, at)
        if start >= 0:
            calls.append(instructions(start, at + 5 - start))
    check(len(calls) == 2 and calls[0][0] == calls[1][0] and
          all(args[-1] == f"call {outer:#x}" and f"lea rdx, [rbp + {report_ctx:#x}]" in args and
              f"add rcx, {off:#x}" in args for args, off in zip(calls, (primary, secondary))),
          f"{side} both authority calls provide the observed Access and the matching output words")
    handle = constant("rules/altar.removal_handle")
    kind = constant("rules/altar.removal_kind")
    removal_layout = symbol("rules/AltarRemovalLayout")
    check(removal_layout < removal < removal_layout + 256, f"{side} removal target layout belongs to the matched path")
    validate = instructions(removal_layout, 33)
    check(validate[0] == f"mov rbx, qword ptr [rsi + {handle:#x}]" and
          f"cmp byte ptr [rsi + {kind:#x}], r15b" in validate,
          f"{side} removal reads the same target handle and kind as the game's validation")
    result = constant("rules/altar.removal_result")
    remove_args = instructions(removal - 19, 33)
    check(f"lea rcx, [rsp + {result:#x}]" in remove_args and f"cmp byte ptr [rsp + {result:#x}], 0" in remove_args,
          f"{side} removal waiver targets only the byte returned by the inhibitor check")
    check(all(constant(n) == val for n, val in {"tools/area.bases": 0x10, "tools/area.count": 0x18,
          "tools/area.shape": 0x44, "tools/area.abandoned": 0x46, "build/zone.stride": 0x48}.items()),
          f"{side} base records retain the checked bounds layout")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("side", choices=("client", "server"))
    p.add_argument("exe", type=Path)
    p.add_argument("record", type=Path)
    args = p.parse_args()
    run(args.side, args.exe, args.record)


if __name__ == "__main__":
    main()
