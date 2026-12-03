#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""kiln.labbot's voxel store limit (gu-altarcrash) on read-only server executables.

    python3 -I native/services/labbot/tests/store_peers_sigdb_test.py --server <enshrouded_server.exe> [--server ...]

The voxel store's per-peer serializer (labbot/StoreSync) keeps, per stored chunk, one u64 per machine index and fills
it up to the machine's index. Server 26430253 grows that array; server 27054986 keeps it inline with room for 16 and
asserts "SmallDynamicArray is out of elements 16" for machine index 16 (the session has 17: 0 the server's own); server
27094742 keeps it inline with room for 17 (every machine index). Every
build must resolve labbot/StorePeerPush with exactly one of its two shapes, and the inline shape's room must be the
capacity the SmallDynamicArray assert next to it guards. No executable is launched or modified.
"""
import argparse
import hashlib
from pathlib import Path
import struct
import sys
import unittest

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / "tools" / "sigport"))

from defs import Tree  # noqa: E402
from peimg import Image  # noqa: E402
from sigdb_check import Resolver  # noqa: E402

NAMES = ("@labbot/StoreSyncThunk", "labbot/StoreSync", "labbot/StorePeerPush")
# the builds this was measured on: sha256 prefix -> (StoreSync rva, shape, inline room)
KNOWN = {
    "f0d824be": (0x83BA40, "growable", None),  # server 26430253
    "d6037fd6": (0x845F80, "fixed", 16),       # server 27054986
    "3eda8e4e": (0x846510, "fixed", 17),       # server 27094742 (hotfix: room for all 17 machine indices)
}
ASSERT_TEXT = b"SmallDynamicArray is out of elements %,u"


def cases(path):
    class StorePeersSigdbTest(unittest.TestCase):
        @classmethod
        def setUpClass(cls):
            cls.image = Image(str(path))
            with path.open("rb") as stream:
                cls.sha = hashlib.file_digest(stream, "sha256").hexdigest()
            cls.tree = Tree(ROOT / "sigdb" / "symbols" / "server.json")
            doc = cls.tree.doc
            cls.doc = {"symbols": {n: d for n, d in doc["symbols"].items() if n in NAMES}, "constants": {}, "features": {}}
            cls.symbols, cls.constants, _ = Resolver(cls.image, cls.doc).run()

        def test_definitions(self):
            self.assertFalse(self.tree.problems, self.tree.problems)
            for name in ("@labbot/StoreSyncThunk", "labbot/StorePeerPush"):
                self.assertIn(name, self.doc["symbols"])
            for feature in self.tree.doc["features"].values():
                for c in ("labbot/store.peer_slots", "labbot/store.peers_capacity_at"):
                    self.assertNotIn(c, feature.get("constants", []), "optional per build: in no feature")

        def test_one_shape(self):
            push = self.symbols.get("labbot/StorePeerPush", {})
            self.assertTrue(push.get("ok"), push)
            fixed = self.constants.get("labbot/store.peer_slots", {}).get("ok", False)
            grows = self.constants.get("labbot/store.peers_capacity_at", {}).get("ok", False)
            self.assertNotEqual(fixed, grows, f"exactly one shape: fixed {fixed}, growable {grows}")
            known = KNOWN.get(self.sha[:8])
            if known:
                rva, shape, room = known
                self.assertEqual(self.symbols["labbot/StoreSync"]["rva"], rva)
                self.assertEqual("fixed" if fixed else "growable", shape)
                if room is not None:
                    self.assertEqual(self.constants["labbot/store.peer_slots"]["value"], room)
            print(f"RESOLVED {self.sha[:8]}: StoreSync {self.symbols['labbot/StoreSync']['rva']:#x}, "
                  + (f"inline room {self.constants['labbot/store.peer_slots']['value']}" if fixed else "growable"), flush=True)

        def test_room_is_the_asserts(self):
            """The inline shape: `cmp cl, room; je X` and X loads the SmallDynamicArray assert's text."""
            if not self.constants.get("labbot/store.peer_slots", {}).get("ok"):
                self.skipTest("growable shape: no inline room")
            at = self.symbols["labbot/StorePeerPush"]["rva"]
            img = self.image.img
            self.assertEqual(img[at:at + 2], b"\x80\xf9")
            self.assertEqual(img[at + 3:at + 5], b"\x0f\x84")
            target = at + 9 + struct.unpack_from("<i", img, at + 5)[0]
            text = bytes(img).find(ASSERT_TEXT)
            self.assertGreater(text, 0)
            # lea r8,[rip+room] ; xor ecx,ecx ; lea rdx,[rip+text]
            self.assertEqual(img[target:target + 3], b"\x4c\x8d\x05")
            room_at = target + 7 + struct.unpack_from("<i", img, target + 3)[0]
            self.assertEqual(struct.unpack_from("<I", img, room_at)[0], self.constants["labbot/store.peer_slots"]["value"])
            self.assertEqual(img[target + 9:target + 12], b"\x48\x8d\x15")
            self.assertEqual(target + 16 + struct.unpack_from("<i", img, target + 12)[0], text)

    return StorePeersSigdbTest


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--server", action="append", required=True, type=Path)
    args = parser.parse_args()
    suite = unittest.TestSuite()
    for path in args.server:
        suite.addTests(unittest.defaultTestLoader.loadTestsFromTestCase(cases(path)))
    return 0 if unittest.TextTestRunner(verbosity=2).run(suite).wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
