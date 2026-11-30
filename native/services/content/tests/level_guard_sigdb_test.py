#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Qualify the item-level guard against the two pinned executables, read-only.

Run with python3 -I and explicit --server / --client paths. Requires Capstone.
No executable is launched or modified; all patch/failure cases use memory copies.
"""
import argparse
import copy
import hashlib
import json
from pathlib import Path
import sys

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / "tools" / "sigport"))

from capstone import Cs, CS_ARCH_X86, CS_MODE_64  # noqa: E402
from defs import Tree  # noqa: E402
from peimg import Image  # noqa: E402
from sigdb_check import Resolver, parse  # noqa: E402

SYMBOL = "content/LevelClamp"
FEATURE = "content.level_guard"
FIELDS = {"content/clamp.min_level": 0x674, "content/clamp.max_level": 0x678}
PINS = {
    "server": ("f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2", 0x1acba0),
    "client": ("5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77", 0x40b8a0),
}
checks = 0


def check(ok, message):
    global checks
    if not ok:
        raise AssertionError(message)
    checks += 1
    print("PASS " + message, flush=True)


def changed(image, at, data):
    raw = bytearray(image.img)
    raw[at:at + len(data)] = data
    out = copy.copy(image)
    out.img = bytes(raw)
    return out


def run(side, path):
    digest, entry = PINS[side]
    check(hashlib.sha256(path.read_bytes()).hexdigest() == digest, side + " pinned executable hash")
    own = json.loads((ROOT / "sigdb" / "symbols" / (side + ".d") / "content.json").read_text())
    check(SYMBOL in own["symbols"], side + " has an explicit level-clamp definition")
    tree = Tree(ROOT / "sigdb" / "symbols" / (side + ".json"))
    check(not tree.problems, side + " definition tree has no duplicate names")
    doc = {
        "symbols": {SYMBOL: tree.doc["symbols"][SYMBOL]},
        "constants": {name: tree.doc["constants"][name] for name in FIELDS},
        "features": {FEATURE: tree.doc["features"][FEATURE]},
    }
    image = Image(path)
    spec, = doc["symbols"][SYMBOL]["find"]
    rx, holes, length = parse(spec["pattern"])
    hits = Resolver(image, {}).scan(rx, image.text_va, image.text_va + len(image.text))
    check(len(hits) == 1, side + " level-clamp pattern matches exactly once")
    at, = hits
    symbols, constants, features = Resolver(image, doc).run()
    check(symbols[SYMBOL]["ok"] and features[FEATURE], side + " level guard resolves and is available")
    site = symbols[SYMBOL]["rva"]
    check(at == entry + 0x2a3 and site == entry + 0x2c4,
          f"{side} min-read match {at:#x}, patch byte {site:#x}")
    check({name for name, _, _ in holes} == set(FIELDS), side + " captures both range offsets")
    for name, expected in FIELDS.items():
        check(constants[name]["ok"] and constants[name]["value"] == expected,
              f"{side} {name} captures {expected:#x}")
    check(image.img[site] == 0xc8, side + " original patch byte is C8")
    record = json.loads((ROOT / "sigdb" / "builds" / side / (digest + ".json")).read_text())
    check(record["features"].get(FEATURE) and int(record["symbols"].get(SYMBOL, "0"), 16) == site and
          all(int(record["constants"].get(name, "0"), 16) == value for name, value in FIELDS.items()),
          side + " pinned build records the qualified symbol, fields and feature")
    content = record["services"]["content"]
    check(content["symbols"].get(SYMBOL) == "static" and content["features"].get(FEATURE) == "static" and
          all(content["constants"].get(name) == "static" for name in FIELDS),
          side + " new guard evidence is static, not a claimed runtime test")
    decoder = Cs(CS_ARCH_X86, CS_MODE_64)
    instructions = list(decoder.disasm(image.img[at:at + length], at))
    check(instructions[0].op_str == "ecx, dword ptr [r14 + 0x674]" and
          any(i.op_str == "eax, dword ptr [r14 + 0x678]" for i in instructions),
          side + " surrounding pattern includes both ItemInfo reads")
    check(any(i.address == entry + 0x2b5 and i.mnemonic == "jb" and int(i.op_str, 16) == entry + 0x2c5
              for i in instructions) and
          any(i.address == entry + 0x2c5 and i.mnemonic == "lea" and i.op_str == "r15d, [rdx + rcx]"
              for i in instructions), side + " lower clamp branches to the preserved enhancement re-add")
    original = next(decoder.disasm(image.img[site - 2:site + 1], site - 2))
    patched = changed(image, site, b"\xc9")
    replacement = next(decoder.disasm(patched.img[site - 2:site + 1], site - 2))
    check(original.mnemonic == "cmova" and original.op_str == "ecx, eax" and original.size == 3,
          side + " original instruction is cmova ecx,eax")
    check(replacement.mnemonic == "cmova" and replacement.op_str == "ecx, ecx" and
          replacement.size == original.size, side + " C9 copy decodes as same-length cmova ecx,ecx")
    check(patched.img[:site] == image.img[:site] and patched.img[site + 1:] == image.img[site + 1:] and
          image.img[site] == 0xc8, side + " only one byte of the memory copy changed")
    duplicate = image.text_va + len(image.text) - length
    check(duplicate >= at + length, side + " ambiguity mutation does not overlap the original")
    for mutant, reason in [(changed(image, at, b"\x90"), "missing"),
                           (changed(image, duplicate, image.img[at:at + length]), "ambiguous")]:
        syms, _, feats = Resolver(mutant, doc).run()
        check(not syms[SYMBOL]["ok"] and not feats[FEATURE], side + " " + reason + " match is unavailable, never guessed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--server", type=Path, required=True)
    parser.add_argument("--client", type=Path, required=True)
    args = parser.parse_args()
    run("server", args.server)
    run("client", args.client)
    print(f"level guard signatures: {checks} checks passed")


if __name__ == "__main__":
    main()
