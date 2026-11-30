#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Static qualification of kiln.preview's future engine sites; never launch or modify either executable.

python3 -I native/services/ui/tests/character_preview_sigdb_test.py --client <client.exe> --server <server.exe>
Requires Capstone. Mutations replace an in-memory PE image only. GUID-data mutations are checked by the static data
assertions, not by pretending that sigdb's .text scanner reads .rdata. Calls are decoded, never executed.
"""
import argparse
import copy
import hashlib
import json
from pathlib import Path
import struct
import sys
import unittest
import uuid

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / "tools" / "sigport"))
from capstone import CS_ARCH_X86, CS_MODE_64, CS_AC_WRITE, Cs  # noqa: E402
from capstone.x86_const import X86_OP_IMM, X86_OP_MEM  # noqa: E402
from defs import Tree  # noqa: E402
from peimg import Image  # noqa: E402
from sigdb_check import Resolver, parse  # noqa: E402

FEATURE = "ui.character_preview_backend"
PREFIX = "preview/"
SHA = {
    "client": "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77",
    "server": "f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2",
}
ENTRIES = {
    "Factory": 0x241CC0, "Destroy": 0x242440, "Update": 0x243ED0, "Render": 0x243100,
    "EquipmentSelection": 0x384420, "AppearancePrefix": 0x12210C0,
    "ImageAllocate": 0x102CC50, "ImageRelease": 0x102ED30,
    "RenderGraphOwner": 0x907C20, "ImageFormat": 0x904920,
    "RecordFrame": 0x861990, "RecordHook": 0x861F7F, "FrameFinalize": 0x10A310, "LocalProducer": 0x388E60,
    "StockTarget": 0x858710, "Description": 0xBACD80, "ViewConfig": 0xB70E60, "PredicateResult": 0x388EF7,
}
CAPTURED = {
    "SelectionTarget": 0x384420, "DegreesToRadians": 0x13D6498, "UiContext": 0x283F4A8,
    "AnimationGuidText": 0x1D8BB98, "HashGuidText": 0x1D8BBC0,
    "Gender0Guid": 0x1D8AB20, "Gender1Guid": 0x1D8AB10,
}
GUIDS = {
    "AnimationGuidText": "d86c7efa-d930-40d3-b1df-348406c20af4",
    "HashGuidText": "001b080f-0069-419c-b981-5ca01ffcb1d1",
    "Gender0Guid": "853bc4c5-c554-4416-b5b9-122aed6659c6",
    "Gender1Guid": "67954a2b-7377-4add-b367-46ea8a4f17ce",
}
# Offset -> exact decoded instruction. These are independent of patterns generated from the executable.
INSTRUCTIONS = {
    "Factory": {0x2A: ("mov", "r15, rdx"), 0x2D: ("mov", "rdi, r8"), 0x35: ("mov", "r12, rcx"),
                0x3B: ("mov", "edx, 0x510"), 0x40: ("mov", "r8d, 8"), 0x49: ("call", "qword ptr [rax + 8]"),
                0x15A: ("mov", "rax, qword ptr [rdi]"), 0x161: ("mov", "rax, qword ptr [rdi + 0x10]"),
                0x169: ("mov", "rax, qword ptr [rdi + 0x18]"), 0x2F3: ("cmp", "byte ptr [rdi + 0x28], 0"),
                0x329: ("mov", "rax, qword ptr [rdi + 0x20]"), 0x332: ("mov", "rdx, qword ptr [rdi + 8]"),
                0x4C7: ("mov", "qword ptr [r12 + 8], r14"), 0x4D3: ("mov", "byte ptr [r12], 0"),
                0x4E0: ("mov", "dword ptr [r12 + 4], ebx"), 0x4E9: ("mov", "rax, r12")},
    "Destroy": {0x1F: ("mov", "rdi, rdx"), 0x22: ("mov", "r14, rcx"),
                0x36: ("mov", "byte ptr [rsp + 0x8f0], bl"), 0x10D: ("call", "qword ptr [rax + 0x10]")},
    "Update": {0xCB: ("cmp", "byte ptr [rbx + 0x8d0], r13b")},
    "ImageAllocate": {0xD: ("mov", "r14, r8"), 0x17: ("mov", "rbp, rdx"), 0x1A: ("mov", "rsi, rcx")},
    "FrameFinalize": {0x24A: ("mov", "qword ptr [r14], 0"), 0x259: ("mov", "qword ptr [r14 + 8], 0"),
                      0x261: ("mov", "qword ptr [r14 + 0x10], 0")},
    "Render": {0x10C: ("cmp", "byte ptr [rbx + 0x8d0], r13b"),
               0x6D7: ("mov", "byte ptr [rbp - 0x4c], 7"), 0x6DB: ("mov", "qword ptr [rbp - 0x48], 0x400")},
    "EquipmentSelection": {0x110: ("lea", "r13, [r12 + r12*2]"), 0x118: ("shl", "r13, 4"),
                           0x16F: ("cmp", "ebx, 0x17")},
    "AppearancePrefix": {0x643: ("add", "qword ptr [rsp + 0x30], 0x30"),
                         0x651: ("add", "rsi, 0x58"), 0x65D: ("cmp", "r13, 0x18")},
    "RenderGraphOwner": {0: ("mov", "rax, qword ptr [rcx + 0xe30]"), 7: ("ret", "")},
    "ImageRelease": {0x22F: ("movups", "xmmword ptr [rbp], xmm0")},
    "RecordFrame": {0x8E: ("mov", "qword ptr [rbp - 0x38], rax"),
                    0x39B: ("mov", "r8d, 0x8d4"), 0x3E8: ("mov", "r8, qword ptr [rbx + 0x47d4c8]"),
                    0x3F9: ("mov", "rdx, qword ptr [rbx + 0x47d4d0]"), 0x467: ("xor", "r8d, r8d"),
                    0x5EF: ("mov", "rcx, qword ptr [rbp - 0x38]")},
    "LocalProducer": {0x8B: ("movzx", "ecx, byte ptr [rcx + 0x1cd8]"), 0x97: ("test", "al, al")},
    "StockTarget": {0xEA: ("mov", "dword ptr [rbp - 0x28], 0x1010001"),
                    0x101: ("mov", "byte ptr [rbp - 0x23], al"),
                    0x117: ("mov", "word ptr [rbp - 0x22], 0x4c")},
    "Description": {0xC4E: ("movups", "xmm0, xmmword ptr [rax + 0x8d0]"),
                    0xC72: ("movups", "xmm0, xmmword ptr [rax + 0x910]")},
    "ViewConfig": {0x21F: ("movsd", "xmm2, qword ptr [rcx + 0xd168]")},
}
CALLS = {
    "Destroy": {0x2E: 0x242570, 0x48: 0x243ED0, 0x51: 0xF5760},
    "Render": {0x6E3: 0xF6870}, "AppearancePrefix": {0x7C: 0x45ACF0},
    "RecordFrame": {0x7C: 0xFDE00, 0x44A: 0x243ED0, 0x474: 0x243100, 0x5F3: 0x10A310},
    "LocalProducer": {0x79: 0x3BB740, 0x92: 0x12219F0, 0x2C9: 0x384420, 0x2FE: 0x12210C0},
    "StockTarget": {0xF5: 0x904920, 0x11D: 0x907C20, 0x12D: 0x102CC50, 0x1D5: 0x907C20, 0x1E4: 0x102ED30},
}


# Step 2b's COMPLETE direct-store inventory after the gate (+0x99) through ret (+0x38e).
# Addresses are 0x140388e60 + key. All 83 instructions are gate-true-only; the false edge joins at +0x35a.
# Stack writes below are scratch/arguments, not game components. Vector destinations are listed explicitly because
# Capstone omits CS_AC_WRITE on some movups/movsd instructions. No direct store is silently dropped for that reason.
SELECTION_ZERO_ROWS = [
    (0x0DC, 0x0E3, 0x0EA, 0x0F0, 0x0F7), (0x0FD, 0x104, 0x10B, 0x111, 0x118),
    (0x11E, 0x125, 0x12C, 0x132, 0x139), (0x13F, 0x146, 0x14D, 0x153, 0x15A),
    (0x160, 0x167, 0x16E, 0x174, 0x17B), (0x181, 0x188, 0x18F, 0x195, 0x19C),
    (0x1A2, 0x1A9, 0x1B0, 0x1B6, 0x1BD), (0x1C3, 0x1CA, 0x1D1, 0x1D7, 0x1DE),
    (0x1E4, 0x1EB, 0x1F2, 0x1F8, 0x1FF), (0x205, 0x209, 0x20D, 0x210, 0x217),
    (0x21A, 0x21E, 0x222, 0x225, 0x229), (0x22C, 0x230, 0x234, 0x237, 0x23B),
]
PRODUCER_STORE_GOLDEN = {
    0x0A1: ("mov", "dword ptr [rbp + 0x4c0], esi", "stack mask"),
    0x0AD: ("mov", "dword ptr [rbp + 0x4b8], esi", "stack mask"),
    0x251: ("mov", "qword ptr [rbp - 0x48], rax", "stack input"),
    0x268: ("mov", "qword ptr [rbp - 0x40], rax", "stack input"),
    0x275: ("mov", "qword ptr [rbp - 0x38], rax", "stack input"),
    0x27E: ("mov", "qword ptr [rbp - 0x30], rax", "stack input"),
    0x286: ("mov", "qword ptr [rbp - 0x28], rax", "stack input"),
    0x28E: ("mov", "qword ptr [rbp - 0x20], rax", "stack input"),
    0x296: ("mov", "qword ptr [rbp - 0x18], rax", "stack input"),
    0x29F: ("mov", "qword ptr [rbp - 0x10], rax", "stack input"),
    0x2A8: ("mov", "qword ptr [rbp - 8], rax", "stack input"),
    0x2B1: ("mov", "qword ptr [rbp], rax", "stack input"),
    0x2B9: ("mov", "qword ptr [rbp - 0x60], rax", "stack input"),
    0x2BD: ("mov", "qword ptr [rbp - 0x50], rdi", "stack input"),
    0x2C1: ("mov", "qword ptr [rbp - 0x58], 0x18", "stack input"),
    0x2EF: ("mov", "qword ptr [rsp + 0x28], rax", "stack call argument"),
    0x2F9: ("mov", "qword ptr [rsp + 0x20], rax", "stack call argument"),
    0x30E: ("mov", "dword ptr [rax + 0x112c], ecx", "P+0x112c prefix mask"),
    0x31F: ("mov", "dword ptr [rax + 0x1130], ecx", "P+0x1130 selection mask"),
    0x332: ("movups", "xmmword ptr [rcx + 0x1100], xmm0", "P+0x1100..0x110f CharacterSetup"),
    0x33D: ("movups", "xmmword ptr [rcx + 0x1110], xmm1", "P+0x1110..0x111f CharacterSetup"),
    0x349: ("movsd", "qword ptr [rcx + 0x1120], xmm0", "P+0x1120..0x1127 CharacterSetup"),
    0x354: ("mov", "dword ptr [rcx + 0x1128], eax", "P+0x1128..0x112b CharacterSetup"),
}
for record, row in enumerate(SELECTION_ZERO_ROWS):
    for at, mnemonic, size, displacement, value in zip(row, ("movups", "mov", "mov", "movups", "mov"),
            ("xmmword", "qword", "dword", "xmmword", "dword"),
            (-0x22C, -0x21C, -0x214, -0x240, -0x230), ("xmm0", "rdx", "edx", "xmm0", "esi")):
        disp = displacement + record * 0x30
        number = hex(-disp) if -disp >= 10 else str(-disp)
        PRODUCER_STORE_GOLDEN[at] = (mnemonic, f"{size} ptr [rax - {number}], {value}", "stack selection array")
# RAX starts at RBP+0x10 and advances 0x240 before each of TWO loop turns: the 60 store instructions above fill only
# [RBP+0x10, RBP+0x490), the producer's 24x0x30 local array. Other gate-only callees: +0xb7 memset of that local array;
# +0x2c9 selection outputs that array and local masks; +0x2fe writes the prefix at P+0x8c0..P+0x10ff and a local mask.
# BOTH PATHS: +0x368 -> 0x1409c2780 advances the query; its +0x2c9 (0x1409c2a49) increments [r9+8], the caller's ECS
# iteration context. R9=RCX on entry. Other iterator writes populate/advance the caller's STACK accessor buffer.
# Coordinator clarification: these both-path writes are NOT effects added by forcing the preview predicate result.
# Complete explicit memory-store inventory of that common iterator, address = 0x1409c2780 + key. The first eight save
# registers/locals on its own stack; the next seventeen update the producer's output accessor buffer at producer
# RSP+0x30; only +0x2c9 advances the caller-owned iteration context. None is introduced by forcing the gate true.
ITERATOR_STORE_GOLDEN = {
    0x032: ("mov", "qword ptr [rsp + 0x38], rbx"), 0x042: ("mov", "qword ptr [rsp + 0x40], rbp"),
    0x047: ("mov", "qword ptr [rsp + 0x48], rsi"), 0x04C: ("mov", "qword ptr [rsp + 0x18], r12"),
    0x059: ("mov", "qword ptr [rsp + 0x10], r13"), 0x061: ("mov", "qword ptr [rsp + 8], r14"),
    0x06E: ("mov", "qword ptr [rsp], r15"), 0x072: ("mov", "dword ptr [rsp + 0x30], ebx"),
    0x099: ("mov", "qword ptr [rbx + rcx + 8], r10"), 0x0F7: ("mov", "qword ptr [r8], rax"),
    0x162: ("mov", "qword ptr [rax - 0x10], rcx"), 0x169: ("mov", "qword ptr [rax - 8], r11"),
    0x183: ("mov", "qword ptr [rax - 0x10], rcx"), 0x19B: ("mov", "qword ptr [rax], r10"),
    0x1AC: ("mov", "qword ptr [rax + 8], rdx"), 0x1B5: ("mov", "word ptr [rax + 0x10], cx"),
    0x1B9: ("mov", "byte ptr [rax + 0x12], r15b"), 0x1CC: ("mov", "qword ptr [rax + 8], 0"),
    0x1DB: ("mov", "word ptr [rax + 0x10], cx"), 0x1DF: ("mov", "byte ptr [rax + 0x12], r15b"),
    0x1E3: ("mov", "qword ptr [rax + 0x18], rdx"), 0x218: ("add", "qword ptr [rcx], rax"),
    0x289: ("add", "qword ptr [r10 - 0x18], rax"), 0x28D: ("add", "qword ptr [r10], r8"),
    0x2B6: ("movdqu", "xmmword ptr [r10 - 0x10], xmm1"), 0x2C9: ("inc", "dword ptr [r9 + 8]"),
}


def memory_store(ins):
    return bool(ins.operands and ins.operands[0].type == X86_OP_MEM and
                (ins.operands[0].access & CS_AC_WRITE or ins.mnemonic in ("mov", "movups", "movsd", "movdqu")))


def changed(image, at, data):
    raw = bytearray(image.img)
    raw[at:at + len(data)] = data
    out = copy.copy(image)
    out.img = bytes(raw)
    return out


def cases(client, server):
    class CharacterPreviewSigdbTest(unittest.TestCase):
        @classmethod
        def setUpClass(cls):
            cls.client, cls.server = Image(client), Image(server)
            file = ROOT / "sigdb/symbols/client.d/character-preview.json"
            cls.doc = json.loads(file.read_text()) if file.exists() else {"symbols": {}, "constants": {}, "features": {}}
            cls.symbols, cls.constants, cls.features = Resolver(cls.client, cls.doc).run()
            cls.decoder = Cs(CS_ARCH_X86, CS_MODE_64)
            cls.decoder.detail = True

        def need_resolution(self):
            if not self.features.get(FEATURE):
                self.skipTest("feature resolution is a prerequisite, asserted separately")

        def decode(self, name):
            start = ENTRIES[name]
            return {i.address - self.client.base - start: i for i in
                    self.decoder.disasm(self.client.img[start:start + 0x1600], self.client.base + start)}

        def test_producer_store_golden_and_gate_path_partition(self):
            code = self.decode("LocalProducer")
            actual = {off: (ins.mnemonic, ins.op_str) for off, ins in code.items() if 0x99 <= off <= 0x38E and memory_store(ins)}
            expected = {off: fact[:2] for off, fact in PRODUCER_STORE_GOLDEN.items()}
            self.assertEqual(len(expected), 83)
            self.assertEqual(actual, expected)
            self.assertEqual((code[0x99].mnemonic, code[0x99].operands[0].imm), ("je", self.client.base + 0x3891BA))
            self.assertTrue(all(0x9F <= off < 0x35A for off in actual))
            self.assertEqual([off for off, fact in PRODUCER_STORE_GOLDEN.items() if fact[2].startswith("P+")],
                             [0x30E, 0x31F, 0x332, 0x33D, 0x349, 0x354])
            self.assertEqual((code[0xBC].mnemonic, code[0xBC].op_str), ("lea", "rax, [rbp + 0x10]"))
            self.assertEqual((code[0xC0].mnemonic, code[0xC0].op_str), ("mov", "ecx, 2"))
            self.assertEqual((code[0xD2].mnemonic, code[0xD2].op_str), ("lea", "rax, [rax + 0x240]"))
            calls = {off: ins.operands[0].imm - self.client.base for off, ins in code.items()
                     if 0x99 <= off <= 0x38E and ins.mnemonic == "call"}
            self.assertEqual(calls, {0xB7: 0x13CAD40, 0x2C9: 0x384420, 0x2FE: 0x12210C0, 0x368: 0x9C2780})
            # The false edge and successful refresh both join at +0x35a BEFORE the same iterator-advance call.
            iterator = list(self.decoder.disasm(self.client.img[0x9C2780:0x9C2A77], self.client.base + 0x9C2780))
            self.assertEqual({ins.address - self.client.base - 0x9C2780: (ins.mnemonic, ins.op_str)
                              for ins in iterator if memory_store(ins)}, ITERATOR_STORE_GOLDEN)
            self.assertEqual((code[0x360].mnemonic, code[0x360].op_str), ("lea", "rdx, [rsp + 0x30]"))
            by_address = {ins.address: ins for ins in iterator}
            self.assertEqual(by_address[self.client.base + 0x9C278F].op_str, "r9, rcx")
            inc = by_address[self.client.base + 0x9C2A49]
            self.assertEqual((inc.mnemonic, inc.op_str), ("inc", "dword ptr [r9 + 8]"))

        def test_prefix_copy_source_and_initializer_stay_in_preview_fields(self):
            producer, screen = self.decode("LocalProducer"), self.decode("Description")
            self.assertEqual((producer[0x2D7].mnemonic, producer[0x2D7].op_str), ("mov", "rcx, qword ptr [rsp + 0x78]"))
            self.assertEqual((producer[0x2E8].mnemonic, producer[0x2E8].op_str), ("add", "rcx, 0x8c0"))
            self.assertEqual((screen[0xB9F].mnemonic, screen[0xB9F].op_str), ("lea", "rdx, [r15 + 0x8c0]"))
            self.assertEqual((screen[0xBA6].mnemonic, screen[0xBA6].op_str), ("mov", "r8d, 0x840"))
            initializer = list(self.decoder.disasm(self.client.img[0x45ACF0:0x45B31D], self.client.base + 0x45ACF0))
            stores = [ins.operands[0] for ins in initializer if ins.mnemonic in ("movups", "movsd") and
                      ins.operands[0].type == X86_OP_MEM]
            self.assertEqual(len(stores), 144)
            self.assertTrue(all(self.decoder.reg_name(op.mem.base) == "rcx" and op.mem.index == 0 for op in stores))
            self.assertEqual([(op.mem.disp, op.size) for op in stores],
                             [(record * 0x58 + offset, size) for record in range(24)
                              for offset, size in ((0, 16), (0x10, 16), (0x20, 16), (0x30, 16), (0x40, 16), (0x50, 8))])
            self.assertEqual(max(op.mem.disp + op.size for op in stores), 0x840)
            self.assertFalse([ins for ins in initializer if ins.mnemonic == "call"])
            self.assertEqual(initializer[-1].mnemonic, "ret")

        def test_predicate_result_site_is_this_producer_only(self):
            definition = self.doc["symbols"].get("preview/PredicateResult")
            self.assertIsNotNone(definition, "new predicate-result site missing")
            spec = definition["find"][0]
            self.assertEqual(spec["scope"]["symbol"], "preview/LocalProducer")
            result = self.symbols["preview/PredicateResult"]
            self.assertEqual(result["rva"], ENTRIES["LocalProducer"] + 0x97)
            code = self.decode("LocalProducer")
            self.assertEqual(code[0x92].address + code[0x92].size, self.client.base + result["rva"])
            self.assertEqual((code[0x97].mnemonic, code[0x97].op_str), ("test", "al, al"))
            self.assertNotEqual(result["rva"], 0x12219F0)  # never hook the shared predicate itself

        def test_pinned_images(self):
            for side, path in (("client", client), ("server", server)):
                with path.open("rb") as stream:
                    self.assertEqual(hashlib.file_digest(stream, "sha256").hexdigest(), SHA[side])

        def test_composition_and_gate(self):
            tree = Tree(ROOT / "sigdb/symbols/client.json")
            self.assertFalse(tree.problems, tree.problems)
            self.assertEqual(self.doc.get("side"), "client")
            self.assertTrue(self.features.get(FEATURE), self.symbols)
            feature = self.doc["features"][FEATURE]
            self.assertEqual(set(feature["symbols"]), set(self.symbols))
            self.assertEqual(set(feature["constants"]), set(self.constants))
            server_tree = Tree(ROOT / "sigdb/symbols/server.json")
            self.assertNotIn(FEATURE, server_tree.doc["features"])
            for name in self.symbols:
                self.assertIn(name, tree.doc["symbols"] if name in self.doc["symbols"] else feature["symbols"])

        def test_every_entry_and_capture_resolves_once(self):
            for name, want in {**ENTRIES, **CAPTURED}.items():
                with self.subTest(name=name):
                    result = self.symbols.get(PREFIX + name, {})
                    self.assertTrue(result.get("ok"), result or "definition missing")
                    self.assertEqual(result["rva"], want)
                    print(f"RESOLVED {PREFIX + name} = {self.client.base + want:#x}", flush=True)
            for name, definition in self.doc["symbols"].items():
                for spec in definition["find"]:
                    lo, hi = self.client.text_va, self.client.text_va + len(self.client.text)
                    if "scope" in spec:
                        lo = self.symbols[spec["scope"]["symbol"]]["rva"]
                        hi = min(hi, lo + spec["scope"]["size"])
                    hits = Resolver(self.client, {}).scan(parse(spec["pattern"])[0], lo, hi)
                    self.assertEqual(len(hits), 1, (name, hits))

        def test_client_definitions_have_zero_server_resolutions(self):
            self.assertTrue(self.doc["symbols"], "definitions missing")
            symbols, _, features = Resolver(self.server, self.doc).run()
            self.assertFalse(features.get(FEATURE))
            self.assertFalse({name: result for name, result in symbols.items() if result.get("ok")})

        def test_key_instructions_at_cited_offsets(self):
            for name, expected in INSTRUCTIONS.items():
                code = self.decode(name)
                for offset, want in expected.items():
                    with self.subTest(function=name, offset=hex(offset)):
                        self.assertIn(offset, code)
                        self.assertEqual((code[offset].mnemonic, code[offset].op_str), want)

        def test_call_targets_and_argument_setup(self):
            for name, expected in CALLS.items():
                code = self.decode(name)
                for offset, target in expected.items():
                    with self.subTest(function=name, offset=hex(offset)):
                        ins = code[offset]
                        self.assertEqual(ins.mnemonic, "call")
                        self.assertEqual(ins.operands[0].type, X86_OP_IMM)
                        self.assertEqual(ins.operands[0].imm, self.client.base + target)

        def test_guards_stay_in_their_pinned_functions(self):
            self.need_resolution()
            # Unwind chaining splits large functions into several records; retain their common root, not just the
            # short prologue's first record. Guards may use a smaller span, but must never reach another function.
            pdata, size = self.client.sections[".pdata"]
            roots = {}
            for at in range(pdata, pdata + size, 12):
                begin, end, unwind = struct.unpack_from("<III", self.client.img, at)
                root = begin
                while self.client.img[unwind] & 0x20:
                    count = self.client.img[unwind + 2]
                    chain = unwind + 4 + ((count + 1) & ~1) * 2
                    root, _, unwind = struct.unpack_from("<III", self.client.img, chain)
                roots[root] = max(end, roots.get(root, 0))
            for definition in self.doc["symbols"].values():
                for spec in definition["find"]:
                    if "scope" in spec:
                        scope = spec["scope"]
                        lo = self.symbols[scope["symbol"]]["rva"]
                        self.assertIn(lo, roots)
                        self.assertLessEqual(lo + scope["size"], roots[lo])
            # Every semantic guard is scoped, not a bare byte-sequence fallback elsewhere in .text.
            for name, definition in self.doc["symbols"].items():
                if not name.startswith("@"):
                    continue
                for spec in definition["find"]:
                    if name.endswith(".pin"):
                        # A global pin is the function's complete entry pattern, not a generic instruction guard.
                        entry = name[1:-4]
                        self.assertEqual(spec, self.doc["symbols"][entry]["find"][0])
                        continue
                    self.assertIn("scope", spec, name)
                    scope = spec["scope"]
                    self.assertIn(scope["symbol"], self.symbols)
                    lo = self.symbols[scope["symbol"]]["rva"]
                    hits = Resolver(self.client, {}).scan(parse(spec["pattern"])[0], lo, lo + scope["size"])
                    self.assertEqual(len(hits), 1)
                    self.assertLess(hits[0] + parse(spec["pattern"])[2], lo + scope["size"] + 1)

        def assert_guid_data(self, image):
            for name, text in GUIDS.items():
                at = self.symbols[PREFIX + name]["rva"]
                want = text.encode() + b"\0" if name.endswith("Text") else uuid.UUID(text).bytes_le
                self.assertEqual(image.img[at:at + len(want)], want, name)
                if not name.endswith("Text"):
                    words = struct.unpack("<IIII", want)
                    for n, value in enumerate(words):
                        self.assertEqual(self.constants[f"preview/{name}.word{n}"]["value"], value)
            raw = uuid.UUID(GUIDS["HashGuidText"]).bytes_le
            h = 2166136261
            for b in raw:
                h = ((h ^ b) * 16777619) & 0xFFFFFFFF
            self.assertEqual(h, 0x9E099CFC)
            self.assertEqual(self.constants["preview/description.guid_hash"]["value"], h)

        def test_guid_bytes_hash_and_captured_layout_constants(self):
            self.need_resolution()
            self.assert_guid_data(self.client)
            for name, value in {"bundle.full": 0xD168, "resources.scene": 0x8D0, "resources.post": 0x910,
                                "frame.context.disp8": 0xC8, "target.usage": 0x4C,
                                "render.layout": 7, "options.valid": 0x8D0,
                                "play.prefix": 0x8C0, "play.prefix_bytes": 0x840, "play.prefix_mask": 0x112C,
                                "play.selection_mask": 0x1130, "play.setup": 0x1100, "play.hair_color": 0x1114,
                                "play.beard_color": 0x1118, "play.readable_bytes": 0x1134}.items():
                self.assertEqual(self.constants[PREFIX + name]["value"], value)

        def test_entry_and_guard_mutations_disable_the_gate(self):
            self.need_resolution()
            count = 0
            for name, definition in self.doc["symbols"].items():
                for spec in definition["find"]:
                    lo, hi = self.client.text_va, self.client.text_va + len(self.client.text)
                    if "scope" in spec:
                        lo = self.symbols[spec["scope"]["symbol"]]["rva"]
                        hi = min(hi, lo + spec["scope"]["size"])
                    at = Resolver(self.client, {}).scan(parse(spec["pattern"])[0], lo, hi)[0]
                    with self.subTest(symbol=name, fixture="missing"):
                        _, _, features = Resolver(changed(self.client, at, bytes([self.client.img[at] ^ 1])), self.doc).run()
                        self.assertFalse(features[FEATURE])
                    count += 1
            print(f"MUTATIONS: {count} entry/semantic guard fixtures refused", flush=True)

        def test_ambiguous_entries_and_guards_disable_the_gate(self):
            self.need_resolution()
            count = 0
            for name, definition in self.doc["symbols"].items():
                spec = definition["find"][0]
                size = parse(spec["pattern"])[2]
                lo, hi = self.client.text_va, self.client.text_va + len(self.client.text)
                if "scope" in spec:
                    lo = self.symbols[spec["scope"]["symbol"]]["rva"]
                    hi = min(hi, lo + spec["scope"]["size"])
                at = Resolver(self.client, {}).scan(parse(spec["pattern"])[0], lo, hi)[0]
                # An in-scope duplicate is ambiguous. Entry anchors use the end of .text; guards use the function's
                # start (or end if the pattern itself starts there). No file is written.
                candidates = [point for point in (hi - size, lo) if point + size <= at or at + size <= point]
                self.assertTrue(candidates, name)
                duplicate = candidates[0]
                fixture = changed(self.client, duplicate, self.client.img[at:at + size])
                self.assertEqual(len(Resolver(fixture, {}).scan(parse(spec["pattern"])[0], lo, hi)), 2, name)
                with self.subTest(symbol=name, fixture="ambiguous"):
                    _, _, features = Resolver(fixture, self.doc).run()
                    self.assertFalse(features[FEATURE])
                count += 1
            print(f"MUTATIONS: {count} ambiguous entry/guard fixtures refused", flush=True)

        def test_captured_constant_mutations_and_guid_data_mutations(self):
            self.need_resolution()
            count = 0
            for name, definition in self.doc["symbols"].items():
                for spec in definition["find"]:
                    _, holes, _ = parse(spec["pattern"])
                    lo, hi = self.client.text_va, self.client.text_va + len(self.client.text)
                    if "scope" in spec:
                        lo = self.symbols[spec["scope"]["symbol"]]["rva"]
                        hi = min(hi, lo + spec["scope"]["size"])
                    at = Resolver(self.client, {}).scan(parse(spec["pattern"])[0], lo, hi)[0]
                    for constant, kind, offset in holes:
                        if kind == "rel32":
                            continue
                        point = at + offset
                        with self.subTest(constant=constant):
                            _, _, features = Resolver(changed(self.client, point, bytes([self.client.img[point] ^ 1])), self.doc).run()
                            self.assertFalse(features[FEATURE])
                        count += 1
            for name in GUIDS:
                at = self.symbols[PREFIX + name]["rva"]
                with self.subTest(guid=name):
                    with self.assertRaises(AssertionError):
                        self.assert_guid_data(changed(self.client, at, bytes([self.client.img[at] ^ 1])))
            print(f"MUTATIONS: {count} captured-layout fixtures and 4 static GUID-data fixtures refused", flush=True)

    return CharacterPreviewSigdbTest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--client", type=Path, required=True)
    parser.add_argument("--server", type=Path, required=True)
    args = parser.parse_args()
    result = unittest.TextTestRunner(verbosity=2).run(unittest.defaultTestLoader.loadTestsFromTestCase(cases(args.client, args.server)))
    return 0 if result.wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
