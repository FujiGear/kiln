# SPDX-License-Identifier: MIT
"""Static constructor extent/guard checks; KILN_CHECKED_CLIENT_EXE is read, never executed.

Run separately on the read-only copies of clients 26430625, 27054636, 27063612 and 27093864.
"""
import copy
import json
import os
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parent))
from peimg import Image
from sigdb_check import Resolver
from test_client_checked_values import load_doc

ROOT = Path(__file__).resolve().parents[3]
EXE = os.environ.get("KILN_CHECKED_CLIENT_EXE")


@unittest.skipUnless(EXE, "set KILN_CHECKED_CLIENT_EXE to a measured client copy")
class NativeTextLayout(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        import capstone
        cls.cs = capstone
        cls.md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
        cls.md.detail = True
        cls.image = Image(EXE)
        cls.symbols, cls.constants, cls.features = Resolver(cls.image, load_doc()).run()
        cls.probes = json.loads((ROOT / "sigdb/symbols/client.d/ui-text-layout.json").read_text())
        va, size = cls.image.sections[".pdata"]
        cls.ranges = [struct.unpack_from("<III", cls.image.img, i)[:2] for i in range(va, va + size, 12)]

    def instructions(self, name):
        start = self.symbols[name]["rva"]
        end = next(e for b, e in self.ranges if b == start)
        return list(self.md.disasm(self.image.img[start:end], start))

    def write_extent(self, name, bases):
        return max(op.mem.disp + op.size
                   for ins in self.instructions(name) for op in ins.operands
                   if op.type == self.cs.CS_OP_MEM and op.access & self.cs.CS_AC_WRITE
                   and ins.reg_name(op.mem.base) in bases)

    def test_captures_cover_actual_constructor_writes(self):
        for feature in ("ui.tooltip.lines", "ui.hud.lines"):
            self.assertTrue(self.features[feature], feature)
        text = self.constants["ui/text.lastDword"]
        frame = self.constants["ui/frame.lastByte"]
        self.assertIn("captures", text["source"])
        self.assertIn("captures", frame["source"])
        # Decode every store, independently of the pattern's assertion that this is the furthest one.
        self.assertEqual(text["value"] + 4, self.write_extent("ui/NativeTextLine", {"r14"}))
        self.assertEqual(frame["value"] + 1, self.write_extent("ui/UiChildFrame", {"rbx"}))
        self.assertLessEqual(self.write_extent("ui/NativeTextSetup", {"rcx", "rdi"}), text["value"] + 4)
        self.assertEqual((0x144, 0x23), (text["value"] + 4, frame["value"] + 1))

    def resolve_probes(self, image):
        doc = copy.deepcopy(self.probes)
        doc["features"] = {"text": {"symbols": list(doc["symbols"]), "constants": list(doc["constants"])}}
        resolver = Resolver(image, doc)
        # Reuse the baseline entry addresses so these mutations exercise the complete scoped guards, not an
        # unrelated entry pattern. The production features require those guards as well as the entry points.
        for name in ("ui/NativeTextLine", "ui/UiChildFrame", "ui/NativeTextSetup"):
            resolver.symbols[name] = self.symbols[name]
            resolver.state[name] = 2
        return resolver.run()

    def test_change_outside_old_entry_pattern_refuses_text(self):
        self.assertTrue(self.resolve_probes(self.image)[2]["text"])
        for name in ("ui/NativeTextLine", "ui/UiChildFrame", "ui/NativeTextSetup"):
            with self.subTest(constructor=name):
                image = copy.copy(self.image)
                data = bytearray(image.img)
                # Change a store opcode beyond the short entry signatures: an unmeasured implementation must not
                # stay qualified merely because its entry and one captured tail displacement still match.
                ins = next(i for i in self.instructions(name)
                           if i.address > self.symbols[name]["rva"] + 32 and any(
                               op.type == self.cs.CS_OP_MEM and op.access & self.cs.CS_AC_WRITE
                               for op in i.operands))
                data[ins.address] = 0xCC
                image.img = bytes(data)
                self.assertFalse(self.resolve_probes(image)[2]["text"])

    def test_tail_offsets_are_captured_not_pinned_sizes(self):
        image = copy.copy(self.image)
        data = bytearray(image.img)
        tail = next(i for i in self.instructions("ui/NativeTextLine")
                    if i.mnemonic == "mov" and i.operands[0].type == self.cs.CS_OP_MEM
                    and i.reg_name(i.operands[0].mem.base) == "r14"
                    and i.disp == self.constants["ui/text.lastDword"]["value"])
        struct.pack_into("<I", data, tail.address + tail.disp_offset, 0x240)
        image.img = bytes(data)
        _, constants, features = self.resolve_probes(image)
        self.assertTrue(features["text"])
        self.assertEqual(0x240, constants["ui/text.lastDword"]["value"])
        # The host suite separately proves this oversized capture is refused before any constructor call.


if __name__ == "__main__":
    unittest.main()
