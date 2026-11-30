#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Qualify the jump chooser's shared return on explicit, read-only executable copies.

    python3 -I native/services/players/tests/jump_sigdb_test.py --server <server.exe> --client <client.exe>

Requires Capstone. No executable is launched or modified; mutations affect an in-memory image only.
The control-flow check is intraprocedural: calls are assumed to return, not executed.
"""
import argparse
import copy
import hashlib
import json
from pathlib import Path
import sys
import unittest

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / "tools" / "sigport"))

from capstone import CS_ARCH_X86, CS_GRP_JUMP, CS_GRP_RET, CS_MODE_64, Cs  # noqa: E402
from capstone.x86_const import X86_OP_IMM, X86_REG_RBX  # noqa: E402
from defs import Tree  # noqa: E402
from peimg import Image  # noqa: E402
from sigdb_check import Resolver, parse  # noqa: E402

CHOOSER = "players/JumpTypeChooser"
SITE = "players/JumpTypeChosen"
FEATURE = "players.jump_type"
SIZE = 0x37E
EPILOGUE = 0x360
PINNED = {
    "server": ("f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2", 0x1C4D50),
    "client": ("5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77", 0x425570),
}
JUMP_TYPES = [
    "Invalid", "Default", "DoubleDefault", "DoubleSprint", "DoubleMountain", "Sprint",
    "DefaultSubmerged", "StruggleSubmerged", "Glider", "HookSwingEnter", "HookSwingDefaultExit",
    "HookSwingSprintExit", "LadderClimbing", "FreeClimbing", "Mountain", "Slide", "Attack",
    "Airwolf", "NpcMovement", "JumpPad",
]


def changed(image, edits):
    # Match rules_sigdb_test.py: keep the PE layout, replace only the in-memory bytes used by Resolver.scan.
    raw = bytearray(image.img)
    for at, data in edits:
        raw[at:at + len(data)] = data
    out = copy.copy(image)
    out.img = bytes(raw)
    return out


def reachable(edges, start, stop=None):
    seen, pending = set(), [start]
    while pending:
        at = pending.pop()
        if at in seen or at == stop:
            continue
        seen.add(at)
        pending.extend(edges[at])
    return seen


def cases(side, path):
    class JumpSigdbTest(unittest.TestCase):
        @classmethod
        def setUpClass(cls):
            cls.side = side
            cls.sha256, cls.start = PINNED[side]
            cls.site = cls.start + EPILOGUE
            cls.image = Image(path)
            cls.tree = Tree(ROOT / "sigdb" / "symbols" / (side + ".json"))
            # Isolate this optional feature, keeping mutation scans independent of other services.
            cls.doc = {
                "symbols": {n: d for n, d in cls.tree.doc["symbols"].items() if n in (CHOOSER, SITE)},
                "features": {n: d for n, d in cls.tree.doc["features"].items() if n == FEATURE},
            }
            cls.symbols, _, cls.features = Resolver(cls.image, cls.doc).run()
            decoder = Cs(CS_ARCH_X86, CS_MODE_64)
            decoder.detail = True
            cls.code = list(decoder.disasm(cls.image.img[cls.start:cls.start + SIZE], cls.start))
            cls.ins = {i.address - cls.start: i for i in cls.code}

        def require_resolution(self):
            if not self.symbols.get(SITE, {}).get("ok") or not self.features.get(FEATURE):
                self.skipTest("jump signature resolution is a prerequisite (checked separately)")

        def assert_unavailable(self, edits):
            symbols, _, features = Resolver(changed(self.image, edits), self.doc).run()
            self.assertFalse(symbols.get(SITE, {}).get("ok"), symbols.get(SITE))
            self.assertFalse(features.get(FEATURE), features)

        def test_pinned_image(self):
            with path.open("rb") as stream:
                self.assertEqual(hashlib.file_digest(stream, "sha256").hexdigest(), self.sha256)
            self.assertFalse(self.tree.problems, self.tree.problems)

        def test_enum(self):
            record = json.loads((ROOT / "sigdb" / "types" / side / (self.sha256 + ".json")).read_text())
            self.assertEqual(record["exe_sha256"], self.sha256)
            enums = [row for row in record["types"] if row.get("qualifiedName") == "keen::actor::JumpType"]
            self.assertEqual(len(enums), 1)
            enum = enums[0]
            self.assertEqual(int(enum["hash"], 16), 0x6C948603)
            self.assertEqual((enum["kind"], enum["size"], enum["align"], enum["inner"]), (12, 1, 1, "keen::uint8"))
            self.assertEqual(enum["values"], [{"name": name, "value": value} for value, name in enumerate(JUMP_TYPES)])
            self.assertEqual((JUMP_TYPES[1], JUMP_TYPES[14]), ("Default", "Mountain"))

        def test_resolution(self):
            for name, want in ((CHOOSER, self.start), (SITE, self.site)):
                with self.subTest(symbol=name):
                    result = self.symbols.get(name, {})
                    self.assertTrue(result.get("ok"), f"{side} {name}: {result or 'definition missing'}")
                    self.assertEqual(result["rva"], want)
                    for spec in self.doc["symbols"][name]["find"]:
                        lo, hi = self.image.text_va, self.image.text_va + len(self.image.text)
                        if "scope" in spec:
                            lo = self.symbols[spec["scope"]["symbol"]]["rva"]
                            hi = min(hi, lo + spec["scope"]["size"])
                        hits = Resolver(self.image, {}).scan(parse(spec["pattern"])[0], lo, hi)
                        self.assertEqual(hits, [want - spec.get("offset", 0)])
            self.assertTrue(self.features.get(FEATURE), f"{side} {FEATURE} missing or unavailable")
            self.assertEqual(set(self.doc["features"][FEATURE]["symbols"]), {CHOOSER, SITE})
            print(f"RESOLVED {side}: {SITE} = {self.site:#x} (chooser {self.start:#x} + 0x360)", flush=True)

        def test_all_returns_pass_the_site(self):
            self.assertEqual(sum(i.size for i in self.code), SIZE, "the complete chooser must decode")
            self.assertEqual([i.address - self.start for i in self.code if i.group(CS_GRP_RET)], [0x37D])
            self.assertEqual(self.ins[EPILOGUE].mnemonic, "movaps")
            self.assertEqual(self.ins[EPILOGUE].op_str, "xmm6, xmmword ptr [rsp + 0x40]")
            edges = {}
            addresses = {i.address for i in self.code}
            for i in self.code:
                successors = []
                if i.group(CS_GRP_JUMP):
                    self.assertEqual(i.operands[0].type, X86_OP_IMM, "no indirect or escaping tail jump")
                    successors.append(i.operands[0].imm)
                if not i.group(CS_GRP_RET) and i.mnemonic != "jmp":
                    successors.append(i.address + i.size)
                self.assertTrue(all(at in addresses for at in successors), f"branch/fallthrough outside chooser at {i.address:#x}")
                edges[i.address] = successors
            seen = reachable(edges, self.start)
            self.assertEqual(seen, addresses, "every decoded instruction is reachable in the chooser CFG")
            self.assertIn(self.site, seen)
            self.assertNotIn(self.start + 0x37D, reachable(edges, self.start, stop=self.site),
                             "the epilogue site must dominate the only ret")
            reverse = {at: [] for at in addresses}
            for at, targets in edges.items():
                for target in targets:
                    reverse[target].append(at)
            self.assertEqual(reachable(reverse, self.start + 0x37D), seen, "every reachable block can reach the shared return")
            self.assertFalse([(at, target) for at, targets in edges.items() for target in targets
                              if at < self.site < target], "no branch skips the start of the epilogue")

        def test_result_register_contract(self):
            before = [i for i in self.code if i.address < self.site]
            # These Windows x64 nonvolatile registers survive calls. No instruction in the chooser changes them again.
            for register, expected in (("rbx", "rcx"), ("rdi", "rdx"), ("rbp", "r8"), ("r12", "r9")):
                writes = [i for i in before if any(i.reg_name(r) in {
                    "rbx": {"rbx", "ebx", "bx", "bl", "bh"},
                    "rdi": {"rdi", "edi", "di", "dil"},
                    "rbp": {"rbp", "ebp", "bp", "bpl"},
                    "r12": {"r12", "r12d", "r12w", "r12b"},
                }[register] for r in i.regs_access()[1])]
                self.assertEqual([(i.mnemonic, i.op_str) for i in writes], [("mov", f"{register}, {expected}")])
            self.assertEqual((self.ins[0x274].mnemonic, self.ins[0x274].op_str), ("mov", "rcx, qword ptr [rdi]"))
            zeros = [i for i in before if any(i.reg_name(r) in {"r13", "r13d", "r13w", "r13b"} for r in i.regs_access()[1])]
            self.assertEqual([(i.mnemonic, i.op_str) for i in zeros], [("xor", "r13d, r13d")])
            stores = [i for i in before if i.mnemonic == "mov" and i.operands[0].type != X86_OP_IMM
                      and i.op_str.startswith(("byte ptr [rbx", "dword ptr [rbx"))]
            self.assertTrue(stores)
            self.assertTrue(all(i.operands[0].mem.base == X86_REG_RBX and i.operands[0].mem.index == 0 for i in stores))
            types = {i.address - self.start: i.op_str for i in stores if i.operands[0].mem.disp == 8}
            self.assertEqual(types, {
                0x16C: "byte ptr [rbx + 8], r13b", 0x175: "byte ptr [rbx + 8], 6",
                0x17E: "byte ptr [rbx + 8], 7", 0x1AA: "byte ptr [rbx + 8], 0xc",
                0x1C4: "byte ptr [rbx + 8], 0xd", 0x1DE: "byte ptr [rbx + 8], r13b",
                0x1FF: "byte ptr [rbx + 8], sil", 0x215: "byte ptr [rbx + 8], r13b",
                0x313: "byte ptr [rbx + 8], 0xf", 0x319: "byte ptr [rbx + 8], 0xe",
                0x33C: "byte ptr [rbx + 8], 0xe", 0x34C: "byte ptr [rbx + 8], 5",
                0x352: "byte ptr [rbx + 8], 1",
            })
            status = {i.address - self.start: i.op_str for i in stores if i.operands[0].mem.disp == 0}
            self.assertEqual(status, {0x1E2: "byte ptr [rbx], 0x1e", 0x219: "byte ptr [rbx], 0x20",
                                      0x307: "byte ptr [rbx], r13b", 0x356: "byte ptr [rbx], r13b"})
            self.assertEqual((self.ins[0x35D].mnemonic, self.ins[0x35D].op_str), ("mov", "rax, rbx"))

        def test_epilogue_mutations_refuse_resolution(self):
            self.require_resolution()
            for offset, data in ((EPILOGUE, b"\x90"), (0x36C, b"\x6b"), (0x37D, b"\xc2")):
                with self.subTest(offset=hex(offset)):
                    self.assert_unavailable([(self.start + offset, data)])

        def test_guard_mutations_refuse_resolution(self):
            self.require_resolution()
            # Entry register setup; result/status/return registers; Mountain/Default values and the Mountain branch.
            for offset, data in ((0x29, b"\xf9"), (0x30, b"\xda"), (0x33, b"\xe2"), (0x36, b"\xe9"),
                                 (0x309, b"\x2a"), (0x33E, b"\x09"), (0x33F, b"\x01"), (0x341, b"\x15"),
                                 (0x355, b"\x0e"), (0x358, b"\x33"), (0x35F, b"\xc2")):
                with self.subTest(offset=hex(offset)):
                    self.assert_unavailable([(self.start + offset, data)])

        def test_ambiguity_and_scope(self):
            self.require_resolution()
            for name in (CHOOSER, SITE):
                spec = self.doc["symbols"][name]["find"][0]
                size = parse(spec["pattern"])[2]
                at = self.symbols[name]["rva"] - spec.get("offset", 0)
                duplicate = self.image.text_va + len(self.image.text) - size
                raw = self.image.img[at:at + size]
                self.assertGreater(duplicate, self.start + SIZE)
                with self.subTest(symbol=name, fixture="duplicate outside chooser"):
                    if name == CHOOSER:
                        self.assert_unavailable([(duplicate, raw)])
                    else:
                        symbols, _, features = Resolver(changed(self.image, [(duplicate, raw)]), self.doc).run()
                        self.assertTrue(features[FEATURE], "a similar tail elsewhere is outside the chooser's scope")
                        self.assertEqual(symbols[SITE]["rva"], self.site)
                        # The same complete guarded tail twice *inside* the chooser is ambiguous and must fail.
                        inside = self.start + 0x180
                        self.assertLessEqual(inside + size, at)
                        self.assert_unavailable([(inside, raw)])
            # A bare matching epilogue elsewhere must not become a fallback when the chooser's Mountain store changes.
            tail = self.image.img[self.site:self.start + SIZE]
            duplicate = self.image.text_va + len(self.image.text) - len(tail)
            self.assert_unavailable([(duplicate, tail), (self.start + 0x33F, b"\x01")])

    JumpSigdbTest.__name__ = side.title() + "JumpSigdbTest"
    JumpSigdbTest.__qualname__ = JumpSigdbTest.__name__
    return JumpSigdbTest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--server", type=Path, required=True)
    parser.add_argument("--client", type=Path, required=True)
    args = parser.parse_args()
    suite = unittest.TestSuite(unittest.defaultTestLoader.loadTestsFromTestCase(cases(side, path))
                               for side, path in (("server", args.server), ("client", args.client)))
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    return 0 if result.wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
