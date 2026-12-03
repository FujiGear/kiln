#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""kiln-gameplay's prop placement hook sites inside gameplay/PlaceProp, on read-only copies of the game executables.

    python3 -I native/services/gameplay/tests/place_prop_sigdb_test.py --server <enshrouded_server.exe> \
        --client <enshrouded.exe> [--client <another enshrouded.exe> ...]

Since 0.2.0-dev.32.12 kiln-gameplay wraps PlaceProp from inside (hooks.cpp hk_prop_body / hk_prop_done) instead of
hooking its entry, which Building Tools compares (its first 12 bytes, sigdb/foreign/building-tools.json PropPlaceCall).
Checked here on every exe given: the sites resolve; gameplay/PlacePropBody is past those 12 bytes, on an instruction
boundary, after the prologue only (rcx, rdx and r8 are still the arguments, rsp is final) and before any branch;
gameplay/PlacePropFalse is the function's own `xor al, al` exit, the target of its first branch, whose epilogue restores
only what the prologue saved and releases the stack the prologue reserved (so a denial at the body resumes there);
gameplay/PlacePropDone follows the success path's `mov al, 1`, gameplay/PlacePropDoneFalse the exit's `xor al, al`;
every `ret` of the function passes one of them with the body's rsp, and no branch lands inside the bytes a mid hook
moves. Requires Capstone. No executable is launched or modified.
"""
import argparse
from pathlib import Path
import sys

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / "tools" / "sigport"))

from capstone import Cs, CS_ARCH_X86, CS_MODE_64  # noqa: E402
from capstone.x86 import X86_OP_IMM, X86_OP_MEM, X86_OP_REG, X86_REG_RIP  # noqa: E402
from peimg import Image  # noqa: E402
from sides import compose  # noqa: E402
from sigdb_check import Resolver  # noqa: E402

NAMES = ("gameplay/PlaceProp", "gameplay/PlacePropBody", "gameplay/PlacePropFalse", "gameplay/PlacePropDone",
         "gameplay/PlacePropDoneFalse")
FOREIGN_HEAD = 12  # Building Tools 0.35.2 compares PlaceProp's first 12 bytes (src/objects.h install_objects)
PATCH = 5          # a mid hook's jmp; it moves whole instructions
ARGS = {"rcx", "ecx", "cx", "cl", "rdx", "edx", "dx", "dl", "r8", "r8d", "r8w", "r8b"}
failures = 0


def check(ok, message):
    global failures
    if not ok:
        failures += 1
        print("FAIL " + message, flush=True)
    else:
        print("PASS " + message, flush=True)
    return ok


def resolve(side, image):
    symbols = {}
    for _, part, _ in compose(side):
        symbols.update(part.get("symbols", {}))
    found, _, _ = Resolver(image, {"symbols": symbols, "features": {}}).run()
    return {n: f.get("rva") for n, f in found.items() if f.get("ok") and not n.startswith("@")}, found


def text(i):
    return f"{i.mnemonic} {i.op_str}".strip()


def writes(i, regs):
    """i writes one of regs as its destination (the first operand of an instruction that stores into it)."""
    if i.mnemonic in ("cmp", "test", "push", "bt", "call", "ret") or i.mnemonic.startswith("j"):
        return False
    dst = i.op_str.split(",")[0].strip()
    return dst in regs


def moved(insns, at):
    """The instructions a mid hook at `at` moves: whole instructions until at least PATCH bytes."""
    out, n = [], 0
    for i in insns:
        if i.address < at:
            continue
        out.append(i)
        n += i.size
        if n >= PATCH:
            break
    return out


def frame_size(insns, upto):
    """The stack the prologue reserves: sub rsp, imm before `upto`."""
    subs = [i for i in insns if i.address < upto and i.mnemonic == "sub" and i.op_str.startswith("rsp,")]
    return int(subs[-1].op_str.split(",")[1], 16) if len(subs) == 1 else None


def restored_frame(head, tail):
    """Symbolically execute the prologue and denial epilogue, with entry rsp = 0. Fail closed on other work.

    Matching register names alone is insufficient: a restore from the wrong spill slot also has the right name.
    The integer addresses here prove the slots, rbp preservation and the exact stack/return address together.
    """
    preserved = ("rbx", "rbp", "rsi", "rdi", "r12", "r13", "r14", "r15")
    regs = {n: n for n in (*preserved, *ARGS, "r11")}
    regs["rsp"] = 0
    stack = {0: "return"}

    def address(op):
        if op.mem.index or op.mem.segment:
            raise ValueError("not a simple frame address")
        return regs[decoder.reg_name(op.mem.base)] + op.mem.disp

    decoder = Cs(CS_ARCH_X86, CS_MODE_64)
    try:
        body = None
        for sequence in (head, tail):
            for i in sequence:
                ops = i.operands
                if i.mnemonic == "push" and ops[0].type == X86_OP_REG:
                    regs["rsp"] -= 8
                    stack[regs["rsp"]] = regs[i.reg_name(ops[0].reg)]
                elif i.mnemonic == "pop" and ops[0].type == X86_OP_REG:
                    regs[i.reg_name(ops[0].reg)] = stack[regs["rsp"]]
                    regs["rsp"] += 8
                elif i.mnemonic in ("sub", "add") and i.op_str.startswith("rsp,") and ops[1].type == X86_OP_IMM:
                    regs["rsp"] += ops[1].imm * (-1 if i.mnemonic == "sub" else 1)
                elif i.mnemonic == "lea" and ops[0].type == X86_OP_REG and ops[1].type == X86_OP_MEM:
                    regs[i.reg_name(ops[0].reg)] = address(ops[1])
                elif i.mnemonic == "mov" and all(op.size == 8 for op in ops):
                    value = regs[i.reg_name(ops[1].reg)] if ops[1].type == X86_OP_REG else stack[address(ops[1])]
                    if ops[0].type == X86_OP_REG:
                        regs[i.reg_name(ops[0].reg)] = value
                    else:
                        stack[address(ops[0])] = value
                elif i.mnemonic == "ret" and i is tail[-1] and stack[regs["rsp"]] == "return":
                    regs["rsp"] += 8
                else:
                    return None
            if sequence is head:
                body = dict(regs)
        return body if regs["rsp"] == 8 and all(regs[n] == n for n in preserved) else None
    except (KeyError, TypeError, ValueError):
        return None


def frame_selfcheck():
    decoder = Cs(CS_ARCH_X86, CS_MODE_64)
    decoder.detail = True
    decode = lambda b: list(decoder.disasm(bytes.fromhex(b), 0))
    head = decode("48 89 74 24 18 48 89 7c 24 20 55 41 55 41 57 48 8d 6c 24 f0 48 81 ec 10 01 00 00")
    tail = "4c 8d 9c 24 10 01 00 00 49 8b 73 30 49 8b 7b 38 49 8b e3 41 5f 41 5d 5d c3"
    check(restored_frame(head, decode(tail)) is not None, "frame audit accepts the spill-slot epilogue")
    check(restored_frame(head, decode(tail.replace("73 30", "73 38"))) is None,
          "frame audit rejects the right register restored from the wrong spill slot")
    check(restored_frame(head, decode(tail.replace("10 01", "20 01"))) is None,
          "frame audit rejects the wrong stack release")
    check(restored_frame(head, decode(tail.replace("5d c3", "5e c3"))) is None,
          "frame audit rejects a lost frame pointer")
    check(restored_frame(head, decode("e8 00 00 00 00 " + tail)) is None,
          "frame audit rejects resource work on the denial epilogue")


def side_check(label, side, path):
    before = failures
    image = Image(Path(path))
    rva, found = resolve(side, image)
    for n in NAMES:
        if not check(n in rva, f"{label}: {n} resolves"):
            return
    check(found["@gameplay/PlaceProp.false"].get("ok", False), f"{label}: @gameplay/PlaceProp.false holds")
    entry, body, false, done, done_false = (rva[n] for n in NAMES)
    print(f"     PlaceProp {entry:#x}: body +{body - entry:#x}, false +{false - entry:#x}, done +{done - entry:#x}, "
          f"done-false +{done_false - entry:#x}", flush=True)
    decoder = Cs(CS_ARCH_X86, CS_MODE_64)
    decoder.detail = True
    insns = []
    for i in decoder.disasm(bytes(image.img[entry:entry + 0x500]), entry):
        insns.append(i)
        if i.mnemonic == "int3" and insns[-2].mnemonic == "ret":
            insns.pop()
            break
    by_addr = {i.address: i for i in insns}
    rets = [i for i in insns if i.mnemonic == "ret"]
    targets = {}
    for i in insns:
        if (i.mnemonic.startswith("j") or i.mnemonic == "call") and i.operands and i.operands[0].type == X86_OP_IMM:
            t = i.operands[0].imm
            if entry <= t <= insns[-1].address and i.mnemonic != "call":
                targets.setdefault(t, []).append(i.address)
    for n, at in (("body", body), ("false", false), ("done", done), ("done-false", done_false)):
        check(at in by_addr, f"{label}: the {n} site {at:#x} is on an instruction boundary")
    if failures != before:
        return

    # the body: after the 12 bytes Building Tools compares, after the prologue only, before any branch
    head = [i for i in insns if i.address < body]
    check(body >= entry + FOREIGN_HEAD, f"{label}: the body site is past Building Tools' {FOREIGN_HEAD} bytes (+{body - entry:#x})")
    check(not any(i.mnemonic.startswith("j") or i.mnemonic in ("call", "ret") for i in head),
          f"{label}: no branch or call before the body site")
    check(not any(writes(i, ARGS) for i in head), f"{label}: rcx, rdx and r8 are still the arguments at the body site")
    check(head[-1].mnemonic == "sub" and head[-1].op_str.startswith("rsp,"),
          f"{label}: the body site follows the prologue's sub rsp ({text(head[-1])})")
    reserved = frame_size(insns, body)
    saved = [i for i in head if i.mnemonic == "push"]
    spilled = [i for i in head if i.mnemonic == "mov" and i.op_str.startswith("qword ptr [rsp +")]

    # every site's moved bytes: no branch, nothing rip-relative, no branch target inside
    for n, at in (("body", body), ("done", done), ("done-false", done_false)):
        m = moved(insns, at)
        check(sum(i.size for i in m) >= PATCH, f"{label}: the {n} site moves {[text(i) for i in m]}")
        check(not any(i.mnemonic.startswith("j") or i.mnemonic in ("call", "ret") for i in m),
              f"{label}: the {n} site moves no branch")
        check(not any(op.type == X86_OP_MEM and op.mem.base == X86_REG_RIP for i in m for op in i.operands),
              f"{label}: the {n} site moves nothing rip-relative")
        inside = [t for t in targets if at < t < m[-1].address + m[-1].size]
        check(not inside, f"{label}: no branch lands inside the {n} site's moved bytes")

    # the false exit: the function's first branch goes there; its path to ret only releases the prologue's frame
    first = next(i for i in insns if i.mnemonic.startswith("j"))
    check(text(by_addr[false]) == "xor al, al", f"{label}: gameplay/PlacePropFalse is xor al, al")
    check(first.mnemonic == "je" and first.operands[0].imm == false,
          f"{label}: the function's first branch ({text(first)} at +{first.address - entry:#x}) goes to it")
    check(all(not writes(i, {"rcx", "rdx", "r8", "rsp"}) for i in insns if body <= i.address < first.address),
          f"{label}: from the body site to that branch the frame is unchanged")
    ret = next(r for r in rets if r.address > false)
    tail = [i for i in insns if false < i.address <= ret.address]
    allowed = all(i.mnemonic in ("add", "lea", "mov", "pop", "ret") for i in tail)
    check(allowed, f"{label}: the false exit is an epilogue: {[text(i) for i in tail]}")
    frame = restored_frame(head, tail)
    check(frame is not None, f"{label}: denial restores the exact spill slots, all saved registers, rsp and return address")
    check(not any(writes(i, {"rbp", "ebp", "bp", "bpl"}) for i in insns if body <= i.address < min(done, done_false)),
          f"{label}: the body keeps its prologue's frame pointer")
    if frame is not None:
        aligned = []
        for i in insns:
            if body <= i.address < min(done, done_false) and i.mnemonic in ("movaps", "movdqa"):
                for op in i.operands:
                    if op.type == X86_OP_MEM:
                        base = i.reg_name(op.mem.base)
                        aligned.append(base in ("rsp", "rbp") and not op.mem.index and
                                       (8 + frame[base] + op.mem.disp) % 16 == 0)
        check(aligned and all(aligned), f"{label}: rsp/rbp-based aligned SIMD locals are 16-aligned after the prologue")
    pops = [i.op_str for i in tail if i.mnemonic == "pop"]
    check(pops == [i.op_str for i in reversed(saved)], f"{label}: it pops what the prologue pushed ({pops})")
    restores = [i.op_str.split(",")[0] for i in tail if i.mnemonic == "mov" and i.op_str.split(",")[0] not in ("rsp",)]
    check(sorted(restores) == sorted(i.op_str.split(",")[1].strip() for i in spilled),
          f"{label}: it restores only the registers the prologue spilled ({restores})")
    release = [i for i in tail if i.op_str.startswith("rsp,") or i.op_str.startswith("r11, [rsp +")]
    amount = int(release[0].op_str.split("+")[-1].strip(" ]"), 16) if release and "[" in release[0].op_str else \
        (int(release[0].op_str.split(",")[1], 16) if release else None)
    check(amount == reserved, f"{label}: it releases the {reserved:#x} bytes the prologue reserved")

    # done sites: al is the result there, rsp is the body's, every ret passes one of them
    check(text(by_addr[insns[insns.index(by_addr[done]) - 1].address]) == "mov al, 1" and done not in targets,
          f"{label}: gameplay/PlacePropDone follows the success path's mov al, 1 (al = 1)")
    check(text(insns[insns.index(by_addr[done_false]) - 1]) == "xor al, al",
          f"{label}: gameplay/PlacePropDoneFalse follows the exit's xor al, al")
    sites = (done, done_false)
    rsp_writes = [i for i in insns if body <= i.address and (i.mnemonic in ("push", "pop") or writes(i, {"rsp"}))]
    for i in rsp_writes:
        site = max((s for s in sites if s <= i.address), default=None)
        check(site is not None and not any(r for r in rets if site <= r.address < i.address),
              f"{label}: rsp changes after the body site only behind a done site ({text(i)} at +{i.address - entry:#x})")
    for r in rets:
        site = max(s for s in sites if s < r.address)
        between = [t for t in targets if site < t <= r.address]
        check(site > (max((x.address for x in rets if x.address < r.address), default=0)) and not between,
              f"{label}: the ret at +{r.address - entry:#x} is reached only through the site at +{site - entry:#x}")
    for s in sites:  # the path a done site runs to its ret (following unconditional jumps)
        path, at = [], s
        while at in by_addr and len(path) < 64:
            i = by_addr[at]
            path.append(i)
            if i.mnemonic == "ret":
                break
            at = i.operands[0].imm if i.mnemonic == "jmp" and i.operands[0].type == X86_OP_IMM else at + i.size
        check(path and path[-1].mnemonic == "ret" and not any(writes(i, {"al", "eax", "rax", "ax"}) for i in path),
              f"{label}: from the site at +{s - entry:#x} to its ret nothing writes al ({[text(i) for i in path]})")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--server", action="append", default=[])
    ap.add_argument("--client", action="append", default=[])
    args = ap.parse_args()
    if not args.server and not args.client:
        ap.error("give at least one --server or --client executable (read-only copies)")
    frame_selfcheck()
    for side in ("server", "client"):
        for path in getattr(args, side):
            side_check(f"{side} {Path(path).parent.name or Path(path).name}", side, path)
    print(f"place_prop_sigdb_test: {failures} failures", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
