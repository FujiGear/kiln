# SPDX-License-Identifier: MIT
"""Read-only exact-build check of Kiln.Items' ShownItems table (Items.ShownAs, since 0.2.0-dev.32.1; docs/re/building.md
"In an inventory"; docs/kiln/modding/display-names.md "The item the game shows"). The client's item view helper 0xd3e130
reads ItemInfo +0x5d8 (ItemFlag) and picks the item it names and draws by the first of five flag tests; ShownItems.cs has
the same five (flag, item) pairs in the same order. Kiln hooks nothing here: the table is managed data, so this test is
what ties it to the exe. Never executes a game binary.

    KILN_SHOWNAS_CLIENT_EXE=<read-only copy of enshrouded.exe 26430625> \\
        python3 -I tools/sigport/tests/test_items_shownas.py
"""
import hashlib
import os
from pathlib import Path
import re
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from peimg import Image

ROOT = Path(__file__).resolve().parents[3]
SOURCE = ROOT / "managed/services/Kiln.Items/ShownItems.cs"
ITEMS = ROOT / "managed/services/Kiln.Items/Data/items.tsv"
CLIENT_SHA = "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77"  # client 26430625
HELPER = 0xd3e130
# mov eax,[rdx+flags]; then four `test al,imm8; je +7; mov ebx,imm32; jmp` and one `bt eax,imm8; jae rel32; mov ebx,imm32`
PATTERN = ("8b 82 ?? ?? ?? ?? " + "a8 ?? 74 07 bb ?? ?? ?? ?? eb ?? " * 4 + "0f ba e0 ?? 0f 83 ?? ?? ?? ?? bb ?? ?? ?? ??")
SHOWN = {  # the items the table names, by debug name (items.tsv)
    0x2950da8d: "Tool_Quickbuilder_Hammer", 0xbe8b0750: "Tool_Building_Overgrowth", 0xc3dd790f: "Tool_Building_Decay",
    0x8501d2a1: "Tool_Building_Screwdriver", 0x46783e00: "NpcSummoner_Intro",
}


def managed_table():
    """ShownItems.Table and MeasuredFlagsOffset as ShownItems.cs declares them."""
    text = SOURCE.read_text()
    body = text.split("Table =", 1)[1].split("];", 1)[0]
    rows = [(1 << int(bit), int(item, 16)) for bit, item in re.findall(r"\(1u << (\d+), 0x([0-9a-fA-F]{8})\)", body)]
    offset = int(re.search(r"MeasuredFlagsOffset = 0x([0-9a-fA-F]+);", text).group(1), 16)
    return rows, offset


class ShownAsTable(unittest.TestCase):
    def test_the_table_names_the_building_tools(self):
        rows, offset = managed_table()
        self.assertEqual(offset, 0x5d8)
        self.assertEqual([flag for flag, _ in rows], [1 << 3, 1 << 4, 1 << 5, 1 << 6, 1 << 8])
        names = {int(f[0]): f[1] for f in (line.split("\t") for line in ITEMS.read_text().splitlines() if line[:1].isdigit())}
        for _, item in rows:
            self.assertEqual(names.get(item), SHOWN[item], hex(item))


class ShownAsClient(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        exe = os.environ.get("KILN_SHOWNAS_CLIENT_EXE")
        if not exe:
            raise unittest.SkipTest("set KILN_SHOWNAS_CLIENT_EXE to a read-only copy of the client exe")
        cls.raw = Path(exe).read_bytes()
        cls.image = Image(exe)

    def test_the_item_view_s_flag_tests_match_the_table(self):
        self.assertEqual(hashlib.sha256(self.raw).hexdigest(), CLIENT_SHA)
        hits = self.image.find(PATTERN, limit=10)
        print(f"client 26430625: {len(hits)} matches at {[hex(h) for h in hits]}", flush=True)
        self.assertEqual(len(hits), 1, "the item view's flag tests must match exactly once")
        at = hits[0]
        self.assertEqual(at, HELPER + 0x16)
        b = self.image.img
        found = []
        for k in range(4):
            row = at + 6 + 11 * k
            found.append((b[row + 1], struct.unpack_from("<I", b, row + 5)[0]))
        last = at + 6 + 11 * 4
        found.append((1 << b[last + 3], struct.unpack_from("<I", b, last + 11)[0]))
        rows, offset = managed_table()
        self.assertEqual(struct.unpack_from("<I", b, at + 2)[0], offset)   # mov eax, [rdx + ItemInfo.flags]
        self.assertEqual(found, rows)
        print(f"client 26430625: flags +{offset:#x}, table {[(hex(f), hex(i)) for f, i in found]}", flush=True)


if __name__ == "__main__":
    unittest.main()
