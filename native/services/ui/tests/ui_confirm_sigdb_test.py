#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Statically qualify the game's confirmation dialog on explicit read-only PE copies.

    python3 -I native/services/ui/tests/ui_confirm_sigdb_test.py --client <client.exe> --server <server.exe>

Requires Capstone. No game code is run, no file is mutated, and no hook/ABI is implemented.
The qualification metadata is a requirement for the future adapter, not a runtime SHA gate yet.
"""
import argparse
import copy
import hashlib
from pathlib import Path
import struct
import sys
import unittest

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / "tools" / "sigport"))

from capstone import CS_ARCH_X86, CS_MODE_64, Cs  # noqa: E402
from defs import Tree  # noqa: E402
from peimg import Image  # noqa: E402
from sigdb_check import Resolver, parse  # noqa: E402

FEATURE = "ui.confirm"
SHA = "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77"
SERVER_SHA = "f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2"
RENDERER, FRAME = 0xB8E960, 0xBD0F90
CALLERS = [
    (0xB39970, 0xB39B5D), (0xB541A0, 0xB55F3D), (0xC1E320, 0xC1F255),
    (0xC5EF50, 0xC600FE), (0xC7D730, 0xC7EBFC), (0xC7ECE0, 0xC7FB6F),
]
OFFSETS = {
    "Renderer": 0, "Window": 0x30, "Zero": 0x136, "Title": 0x205, "Body": 0x28B,
    "YesText": 0x416, "Yes": 0x509, "NoText": 0x519, "No": 0x5FD,
    "Answer": 0x60C, "SelectedReturn": 0x640, "Return": 0x6D0,
}
NAMES = {"ui/Confirm" + name: RENDERER + offset for name, offset in OFFSETS.items()}
NAMES.update({"ui/ConfirmFrame": FRAME, "ui/ConfirmFrameZero": FRAME + 0x6F,
              "ui/ConfirmFramePublish": FRAME + 0x186,
              "ui/ConfirmFrameInsert": FRAME + 0x69B, "ui/ConfirmFrameClear": FRAME + 0x6A9,
              "ui/ConfirmUiApp": 0x283F4A8, "ui/ConfirmWindowName": 0x1D8CA38})
for number, (entry, site) in enumerate(CALLERS, 1):
    NAMES[f"ui/ConfirmCaller{number}"] = entry
    NAMES[f"ui/ConfirmCall{number}"] = site


def changed(image, edits):
    # Resolver.scan reads img, not text. Keep the PE layout and all changes in memory.
    raw = bytearray(image.img)
    for at, data in edits:
        raw[at:at + len(data)] = data
    out = copy.copy(image)
    out.img = bytes(raw)
    return out


def qualified(image, doc, sha):
    # Model the required measured-build prerequisite without introducing runtime code.
    gate = doc.get("features", {}).get(FEATURE, {}).get("qualification", {})
    return gate.get("side") == "client" and gate.get("exe_sha256") == sha and bool(
        Resolver(image, doc).run()[2].get(FEATURE))


def cases(client, server):
    class ConfirmSigdbTest(unittest.TestCase):
        @classmethod
        def setUpClass(cls):
            cls.image, cls.server = Image(client), Image(server)
            cls.tree = Tree(ROOT / "sigdb" / "symbols" / "client.json")
            cls.server_tree = Tree(ROOT / "sigdb" / "symbols" / "server.json")
            cls.doc = {
                "symbols": {n: d for n, d in cls.tree.doc["symbols"].items() if n in NAMES},
                "features": {n: d for n, d in cls.tree.doc["features"].items() if n == FEATURE},
                # An unrelated capability must survive every refusal fixture.
                "constants": {"fixture/unrelated": {"value": 1}},
            }
            cls.doc["features"]["fixture.unrelated"] = {"constants": ["fixture/unrelated"]}
            cls.symbols, _, cls.features = Resolver(cls.image, cls.doc).run()
            cls.decoder = Cs(CS_ARCH_X86, CS_MODE_64)
            cls.decoder.detail = True
            cls.ins = {i.address - RENDERER: i for i in cls.decoder.disasm(
                cls.image.img[RENDERER:RENDERER + 0x741], RENDERER)}

        def require_resolution(self):
            if not self.features.get(FEATURE):
                self.skipTest("confirmation signature resolution is checked separately")

        def instruction(self, offset, mnemonic, operands):
            self.assertIn(offset, self.ins)
            i = self.ins[offset]
            self.assertEqual((i.mnemonic, i.op_str), (mnemonic, operands))

        def assert_refused(self, edits, symbol=None, reason=None):
            image = changed(self.image, edits)
            symbols, _, features = Resolver(image, self.doc).run()
            self.assertFalse(features.get(FEATURE), features)
            self.assertTrue(features["fixture.unrelated"])
            self.assertFalse(qualified(image, self.doc, SHA))
            if symbol:
                self.assertFalse(symbols.get(symbol, {}).get("ok"), symbols.get(symbol))
                if reason:
                    self.assertIn(reason, symbols[symbol].get("error", ""))

        def test_pinned_images(self):
            for path, sha in ((client, SHA), (server, SERVER_SHA)):
                with path.open("rb") as stream:
                    self.assertEqual(hashlib.file_digest(stream, "sha256").hexdigest(), sha)
            self.assertFalse(self.tree.problems, self.tree.problems)
            self.assertFalse(self.server_tree.problems, self.server_tree.problems)

        def test_client_resolution_is_unique_and_function_scoped(self):
            self.assertEqual(set(self.doc["symbols"]), set(NAMES) - {"ui/ConfirmUiApp", "ui/ConfirmWindowName"})
            self.assertEqual(set(self.doc["features"].get(FEATURE, {}).get("symbols", [])), set(NAMES))
            for name, want in NAMES.items():
                with self.subTest(symbol=name):
                    result = self.symbols.get(name, {})
                    self.assertTrue(result.get("ok"), f"{name}: {result or 'definition missing'}")
                    self.assertEqual(result["rva"], want)
                    for spec in self.doc["symbols"].get(name, {}).get("find", []):
                        lo, hi = self.image.text_va, self.image.text_va + len(self.image.text)
                        if "scope" in spec:
                            lo = self.symbols[spec["scope"]["symbol"]]["rva"]
                            hi = min(hi, lo + spec["scope"]["size"])
                        else:
                            self.assertIn(name, ["ui/ConfirmRenderer", "ui/ConfirmFrame"] +
                                          [f"ui/ConfirmCaller{n}" for n in range(1, 7)])
                        self.assertEqual(Resolver(self.image, {}).scan(parse(spec["pattern"])[0], lo, hi),
                                         [want - spec.get("offset", 0)])
            self.assertTrue(self.features.get(FEATURE), "ui.confirm is missing or unavailable")
            print("RESOLVED client: " + ", ".join(f"{n}={a:#x}" for n, a in NAMES.items()), flush=True)

        def test_measured_build_qualification(self):
            gate = self.doc["features"].get(FEATURE, {}).get("qualification", {})
            self.assertEqual(gate.get("side"), "client")
            self.assertEqual(gate.get("exe_sha256"), SHA)
            self.assertEqual(gate.get("level"), "static")
            self.assertTrue(qualified(self.image, self.doc, SHA))
            # Identical code patterns do not qualify an unmeasured PE (even a non-code change).
            self.assertFalse(qualified(self.image, self.doc, "0" * 64))
            self.assertFalse(qualified(self.image, self.doc, SERVER_SHA))
            # A PE overlay change leaves the mapped code/signatures intact, but must lose qualification.
            raw = client.read_bytes()
            overlay_sha = hashlib.sha256(raw + b"\x00").hexdigest()
            self.assertFalse(qualified(self.image, self.doc, overlay_sha))
            # The name is data, not .text: signatures alone cannot reject a changed window string.
            renamed = changed(self.image, [(NAMES["ui/ConfirmWindowName"], b"destructivx\x00")])
            renamed_raw = raw.replace(b"destructive\x00", b"destructivx\x00")
            self.assertNotEqual(renamed_raw, raw)
            self.assertTrue(Resolver(renamed, self.doc).run()[2].get(FEATURE))
            self.assertFalse(qualified(renamed, self.doc, hashlib.sha256(renamed_raw).hexdigest()))

        def test_no_other_capability_depends_on_confirmation_anchors(self):
            self.assertIn(FEATURE, self.tree.doc["features"])
            for name, definition in self.tree.doc["features"].items():
                if name != FEATURE:
                    with self.subTest(feature=name):
                        self.assertFalse(set(definition.get("symbols", [])) & set(NAMES))

        def test_zero_server_resolution(self):
            self.assertNotIn(FEATURE, self.server_tree.doc["features"])
            self.assertFalse(set(NAMES) & set(self.server_tree.doc["symbols"]))
            symbols, _, features = Resolver(self.server, self.doc).run()
            self.assertFalse([n for n, r in symbols.items() if r.get("ok")], symbols)
            self.assertFalse(features.get(FEATURE))
            self.assertFalse(qualified(self.server, self.doc, SERVER_SHA))
            self.assertTrue(features["fixture.unrelated"])

        def test_five_borrowed_text_argument_contract(self):
            for offset, dest, source in ((0x26, "rdi", "r9"), (0x2D, "rsi", "r8"),
                                         (0x3F, "r14", "rdx"), (0x46, "rbx", "rcx")):
                self.instruction(offset, "mov", f"{dest}, {source}")
            self.instruction(0x14, "lea", "rbp, [rax - 0x778]")
            self.instruction(0x519, "mov", "rax, qword ptr [rbp + 0x7a0]")
            self.assertEqual(-0x778 + 0x7A0, 0x28, "fifth Win64 argument is entry rsp+0x28")
            for offset, mnemonic, operands in (
                (0x205, "movups", "xmm0, xmmword ptr [r14]"),
                (0x213, "movsd", "xmm1, qword ptr [r14 + 0x10]"),
                (0x28B, "movsd", "xmm1, qword ptr [rsi + 0x10]"),
                (0x2BF, "movups", "xmm0, xmmword ptr [rsi]"),
                (0x416, "movsd", "xmm1, qword ptr [rdi + 0x10]"),
                (0x44A, "movups", "xmm0, xmmword ptr [rdi]"),
                (0x541, "movsd", "xmm1, qword ptr [rax + 0x10]"),
                (0x546, "movups", "xmm0, xmmword ptr [rax]"),
            ):
                self.instruction(offset, mnemonic, operands)
            for offset, target in ((0x232, 0xB1DA10), (0x2D5, 0xB1DA10),
                                   (0x509, 0xB6CE60), (0x5FD, 0xB6CE60)):
                self.instruction(offset, "call", hex(target))

        def test_destructive_window_and_layer(self):
            self.instruction(0x30, "lea", "rax, [rip + 0x11fe0a1]")
            name = self.ins[0x30].address + self.ins[0x30].size + self.ins[0x30].operands[1].mem.disp
            self.assertEqual(name, NAMES["ui/ConfirmWindowName"])
            self.assertEqual(self.image.img[name:name + 12], b"destructive\0")
            self.instruction(0x49, "mov", "qword ptr [rbp - 0x28], 0xb")
            self.instruction(0x51, "mov", "r9d, 0x1c")
            self.instruction(0x6D, "call", "0xa3f530")

        def test_answer_and_finished_pending_returns(self):
            for offset, mnemonic, operands in (
                (0x136, "xor", "r15d, r15d"), (0x50E, "test", "al, al"),
                (0x510, "je", hex(RENDERER + 0x519)), (0x512, "mov", "al, 1"),
                (0x514, "jmp", hex(RENDERER + 0x608)), (0x602, "test", "al, al"),
                (0x604, "je", hex(RENDERER + 0x647)), (0x606, "xor", "al, al"),
                (0x60C, "mov", "byte ptr [rbx], al"),
                (0x640, "xor", "bl, bl"), (0x642, "jmp", hex(RENDERER + 0x6FF)),
                (0x6D0, "call", "0xda6830"), (0x6EA, "mov", "byte ptr [rbx], r15b"),
                (0x6ED, "xor", "bl, bl"), (0x6EF, "jmp", hex(RENDERER + 0x6FF)),
                (0x6F6, "mov", "byte ptr [rbx], r15b"), (0x6F9, "xor", "bl, bl"),
                (0x6FB, "jmp", hex(RENDERER + 0x6FF)), (0x6FD, "mov", "bl, 1"),
                (0x71F, "movzx", "eax, bl"), (0x740, "ret", ""),
            ):
                self.instruction(offset, mnemonic, operands)
            self.assertEqual(sum(i.size for i in self.ins.values()), 0x741)
            # r15 remains zero through the cancellation stores (calls preserve it on Win64).
            writes = [i for off, i in self.ins.items() if off < 0x6FD and
                      any(i.reg_name(r).startswith("r15") for r in i.regs_access()[1])]
            self.assertEqual([(i.mnemonic, i.op_str) for i in writes], [("xor", "r15d, r15d")])

        def test_in_frame_candidate_bracketed_by_uiapp(self):
            ins = {i.address - FRAME: i for i in self.decoder.disasm(self.image.img[FRAME:FRAME + 0x6D0], FRAME)}
            for offset, mnemonic, operands in (
                (0x181, "lea", "rax, [rsp + 0x60]"),
                (0x186, "mov", "qword ptr [rip + 0x1c6e38b], rax"),
                (0x69B, "lea", "rcx, [rbp + 0xb0]"), (0x6A2, "call", "0xa40070"),
                (0x6A9, "mov", "qword ptr [rip + 0x1c6de68], r12"),
            ):
                self.assertIn(offset, ins)
                self.assertEqual((ins[offset].mnemonic, ins[offset].op_str), (mnemonic, operands))
            for offset in (0x186, 0x6A9):
                i = ins[offset]
                self.assertEqual(i.address + i.size + i.operands[0].mem.disp, NAMES["ui/ConfirmUiApp"])
            zeros = [i for i in ins.values() if i.mnemonic == "xor" and i.op_str == "r12d, r12d"]
            self.assertEqual(len(zeros), 1)
            self.assertLess(zeros[0].address, FRAME + 0x186)

        def test_all_six_direct_vanilla_calls(self):
            raw, lo = self.image.img, self.image.text_va
            hi = lo + len(self.image.text)
            hits = [at for at in range(lo, hi - 4) if raw[at] == 0xE8 and
                    at + 5 + struct.unpack_from("<i", raw, at + 1)[0] == RENDERER]
            self.assertEqual(hits, [site for _, site in CALLERS])
            # Decode from each real parent function, not from arbitrary E8 bytes or chained unwind chunks.
            for root, site in CALLERS:
                code = {i.address: i for i in self.decoder.disasm(raw[root:site + 5], root)}
                self.assertIn(site, code)
                self.assertEqual((code[site].mnemonic, code[site].op_str), ("call", hex(RENDERER)))
            self.assertEqual(CALLERS[-1][1] - CALLERS[-1][0], 0xE8F)

        def test_missing_or_mutated_anchor_refuses_only_confirmation(self):
            self.require_resolution()
            for name, definition in self.doc["symbols"].items():
                spec = definition["find"][0]
                at = self.symbols[name]["rva"] - spec.get("offset", 0)
                with self.subTest(symbol=name):
                    self.assert_refused([(at, bytes([self.image.img[at] ^ 1]))], name, "0 matches")
            # Answer values, layer, argument registers, common store and return values are literal guards.
            for offset in (0x28, 0x2F, 0x41, 0x48, 0x53, 0x513, 0x607, 0x60D, 0x641,
                           0x6EC, 0x6EE, 0x6F8, 0x6FA, 0x6FE, 0x721):
                with self.subTest(renderer_offset=hex(offset)):
                    at = RENDERER + offset
                    self.assert_refused([(at, bytes([self.image.img[at] ^ 1]))])
            for _, at in CALLERS:
                with self.subTest(call_target=hex(at)):
                    self.assert_refused([(at + 1, bytes([self.image.img[at + 1] ^ 1]))])

        def test_publish_clear_capture_disagreement_refuses_confirmation(self):
            self.require_resolution()
            # Publish and clear must refer to the same UiApp global, not merely each match once.
            at = FRAME + 0x6AC
            self.assert_refused([(at, bytes([self.image.img[at] ^ 1]))],
                                "ui/ConfirmUiApp", "captures disagree")

        def test_ambiguous_anchors_and_out_of_function_decoys(self):
            self.require_resolution()
            for name, definition in self.doc["symbols"].items():
                spec = definition["find"][0]
                size = parse(spec["pattern"])[2]
                at = self.symbols[name]["rva"] - spec.get("offset", 0)
                raw = self.image.img[at:at + size]
                outside = self.image.text_va + len(self.image.text) - size
                with self.subTest(symbol=name):
                    if "scope" not in spec:
                        self.assert_refused([(outside, raw)], name, "2+ matches")
                        continue
                    symbols, _, features = Resolver(changed(self.image, [(outside, raw)]), self.doc).run()
                    self.assertTrue(features[FEATURE], "out-of-function decoy must not compete")
                    self.assertEqual(symbols[name]["rva"], self.symbols[name]["rva"])
                    scope = self.symbols[spec["scope"]["symbol"]]["rva"]
                    inside = scope + 0x80
                    self.assertLess(inside + size, scope + spec["scope"]["size"])
                    self.assertTrue(inside + size <= at or at + size <= inside)
                    self.assert_refused([(inside, raw)], name, "2+ matches")
                    self.assert_refused([(outside, raw), (at, b"\x90")], name, "0 matches")

    return ConfirmSigdbTest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--client", type=Path, required=True)
    parser.add_argument("--server", type=Path, required=True)
    args = parser.parse_args()
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(cases(args.client, args.server))
    return 0 if unittest.TextTestRunner(verbosity=2).run(suite).wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
