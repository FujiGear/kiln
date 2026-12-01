# SPDX-License-Identifier: MIT
"""Read-only exact-build checks for kiln.client.crosshair (sigdb feature client.crosshair_trace,
sigdb/symbols/client.d/client-crosshair.json, docs/re/client.md "The gameplay crosshair trace"); these tests never
execute a game binary.

The game's client_cursor program calls one scene trace from the local camera along its forward ray each client step and
keeps the result on its stack (112 bytes on client 26430625, 104 on 27054636); Kiln observes the instruction after that
call and copies the result. The trace is a client function only: the dedicated server has no client_cursor. The exe's
sha256 picks the build's reviewed places (BUILDS); run once per client exe.

    KILN_CROSSHAIR_CLIENT_EXE=<read-only copy of enshrouded.exe 26430625 or 27054636> \\
        python3 -I tools/sigport/tests/test_client_crosshair.py
"""
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from peimg import Image
from sides import merged
from sigdb_check import Resolver, parse

ROOT = Path(__file__).resolve().parents[3]
ENV = "KILN_CROSSHAIR_CLIENT_EXE"
FRAGMENT = ROOT / "sigdb/symbols/client.d/client-crosshair.json"
# Per client build: the program client_cursor, its single call of the trace, the instruction after it, the trace, the
# result's frame offset, the miss's status store, the degenerate camera's, the reach's load of the held item's
# ItemInfo.equipment.maxDistance (its bytes), the clamps' maxss/minss (7 and 31 metres) and the squared distance's offset.
BUILDS = {
    "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77": dict(  # client 26430625
        program=0x294620, call=0x295608, observed=0x29560D, trace=0x28CAA0, hit=0xA90, miss=0x28D084,
        no_camera=0x28CBD9, reach=(0x28CDD0, "f3 0f 10 b0 ac 03 00 00"), clamp=(0x28CDDD, 0x28CDF5), distance=0x58),
    "9dc2f50dbc4e1734e75bdfc1f76cba141e5013529fa2b6b3f1af04398470253c": dict(  # client 27054636
        program=None, call=0x297D83, observed=0x297D88, trace=0x28ED30, hit=0xB00, miss=0x28F34B,
        no_camera=0x28EE6E, reach=(0x28EFDC, "f3 0f 58 b8 b0 03 00 00"), clamp=(0x28EFE4, 0x28F0AF), distance=0x58),
}


class CrosshairDefinitions(unittest.TestCase):
    """What needs no exe: the fragment's shape."""

    def test_the_feature_names_every_symbol_and_constant_of_the_fragment(self):
        doc = json.loads(FRAGMENT.read_text())
        self.assertEqual("client", doc["side"])
        feature = doc["features"]["client.crosshair_trace"]
        self.assertEqual(sorted([*doc["symbols"], "client/CrosshairTrace"]), sorted(feature["symbols"]))
        self.assertEqual(["client/crosshair.hit", "client/crosshair.distance"], feature["constants"])
        # both are captured per build, never fixed
        for name in feature["constants"]:
            self.assertNotIn("value", doc["constants"][name], name)

    def test_the_server_composition_has_no_crosshair(self):
        doc = merged(ROOT / "sigdb/symbols/server.json")
        self.assertNotIn("client.crosshair_trace", doc.get("features", {}))


class CrosshairSignatures(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        exe = os.environ.get(ENV)
        if not exe:
            raise unittest.SkipTest(f"set {ENV} to a read-only copy of enshrouded.exe 26430625")
        cls.exe = Path(exe)
        cls.sha = hashlib.sha256(cls.exe.read_bytes()).hexdigest()
        if cls.sha not in BUILDS:
            raise unittest.SkipTest(f"{exe} is no client build these checks were reviewed on")
        cls.b = BUILDS[cls.sha]
        cls.image = Image(cls.exe)
        cls.resolver = Resolver(cls.image, merged(ROOT / "sigdb/symbols/client.json"))
        cls.syms, cls.consts, cls.features = cls.resolver.run()

    def u32(self, at):
        return struct.unpack_from("<I", self.image.img, at)[0]

    def test_the_feature_resolves_at_the_reviewed_places(self):
        self.assertTrue(self.features.get("client.crosshair_trace"))
        self.assertEqual(self.b["observed"], self.syms["client/CrosshairObserved"]["rva"])
        self.assertEqual(self.b["trace"], self.syms["client/CrosshairTrace"]["rva"])
        self.assertEqual(self.b["hit"], self.consts["client/crosshair.hit"]["value"])
        self.assertEqual(self.b["distance"], self.consts["client/crosshair.distance"]["value"])
        for name in ("client/CrosshairTraceRows", "client/CrosshairTraceResult", "@client/CrosshairTrace.miss"):
            self.assertTrue(self.syms[name]["ok"], name)

    def test_every_symbol_has_one_strategy_that_matches_once_in_its_scope(self):
        # a probe (@) needs every strategy; a symbol with one strategy per build shape needs exactly one here, and the
        # others must not match at all (sigdb_check fails a symbol whose strategies disagree)
        doc = json.loads(FRAGMENT.read_text())
        for name, definition in doc["symbols"].items():
            counts = []
            for strategy in definition["find"]:
                lo, hi = self.resolver.text_lo, self.resolver.text_hi
                if "scope" in strategy:
                    lo = self.syms[strategy["scope"]["symbol"]]["rva"]
                    hi = min(hi, lo + strategy["scope"]["size"])
                counts.append(len(self.resolver.scan(parse(strategy["pattern"])[0], lo, hi)))
            if name.startswith("@"):
                self.assertEqual([1] * len(counts), counts, name)
            else:
                self.assertEqual(1, counts.count(1), name)
                self.assertEqual(len(counts) - 1, counts.count(0), name)

    def test_the_observation_follows_the_only_call_of_the_trace(self):
        img = self.image.img
        CALL, TRACE, OBSERVED, HIT = self.b["call"], self.b["trace"], self.b["observed"], self.b["hit"]
        # the call, then the 7-byte lea r9, [rbp + hit] the mid hook relocates (no rip-relative operand)
        self.assertEqual(0xE8, img[CALL])
        self.assertEqual(TRACE, CALL + 5 + struct.unpack_from("<i", img, CALL + 1)[0])
        self.assertEqual(bytes.fromhex("4c 8d 8d") + struct.pack("<I", HIT), bytes(img[OBSERVED:OBSERVED + 7]))
        # its three arguments: rcx = the result [rbp + hit], rdx = the camera context, r8 = the descriptor
        self.assertEqual(bytes.fromhex("48 8d 8d") + struct.pack("<I", HIT), bytes(img[CALL - 7:CALL]))
        # no other direct call or tail jump reaches the trace (rel32 scan of .text)
        lo, hi = self.resolver.text_lo, self.resolver.text_hi
        sites = [m.start() for m in re.finditer(rb"[\xe8\xe9]", bytes(img[lo:hi]))]
        callers = [lo + s for s in sites if lo + s + 5 + struct.unpack_from("<i", img, lo + s + 1)[0] == TRACE]
        self.assertEqual([CALL], callers)

    def test_the_site_is_in_the_program_registered_as_client_cursor(self):
        img = bytes(self.image.img)
        OBSERVED = self.b["observed"]
        # the name's string (27054636 packs it right after other data, so no NUL before it), then its registration
        found = re.search(rb"(?<![0-9A-Za-z_])client_cursor\0", img)
        self.assertIsNotNone(found)
        name = found.start()
        ref = img.find(struct.pack("<QQ", self.image.base + name, len("client_cursor")))
        self.assertGreater(ref, 0)
        PROGRAM = struct.unpack_from("<Q", img, ref + 16)[0] - self.image.base
        if self.b["program"] is not None:
            self.assertEqual(self.b["program"], PROGRAM)
        # the site's unwind chunk (.pdata) chains back to the program's own entry
        raw = self.exe.read_bytes()
        pe = struct.unpack_from("<I", raw, 0x3C)[0]
        va, size = struct.unpack_from("<II", raw, pe + 24 + 112 + 3 * 8)  # PE32+ data directory 3: exceptions
        rows = [struct.unpack_from("<III", img, va + i) for i in range(0, size - 11, 12)]
        chunk = next(r for r in rows if r[0] <= OBSERVED < r[1])
        for _ in range(8):  # UNW_FLAG_CHAININFO: the parent RUNTIME_FUNCTION follows the unwind codes
            info = chunk[2]
            if not (img[info] >> 3) & 4:
                break
            chunk = struct.unpack_from("<III", img, info + 4 + ((img[info + 2] + 1) & ~1) * 2)
        self.assertEqual(PROGRAM, chunk[0])

    def test_the_trace_writes_the_fields_kiln_reads(self):
        img = self.image.img
        # status 0 and the copy of the kept row into the result: +0x08 position (moved 1 cm), +0x14 normal, the block at
        # +client/crosshair.distance (+0x58: the row's squared distance from the trace's start, row + 0x5c), +0x60
        # material, +0x61 its flag, +0x64 entity
        rows = self.syms["client/CrosshairTraceRows"]
        result = self.syms["client/CrosshairTraceResult"]
        self.assertTrue(rows["ok"] and result["ok"])
        # the miss: 31 (0x1f) after zeroing the fields; the degenerate camera: 21 (0x15)
        miss, no_camera = self.b["miss"], self.b["no_camera"]
        self.assertEqual(bytes.fromhex("41 c6 06 1f"), bytes(img[miss:miss + 4]))
        self.assertEqual(bytes.fromhex("c6 01 15"), bytes(img[no_camera:no_camera + 3]))

    def test_the_reach_is_the_held_items_clamped_to_7_and_31_metres(self):
        img = self.image.img
        # 26430625: movss xmm6, [item + 0x3ac]; 27054636: addss xmm7, [item + 0x3b0] (ItemInfo.equipment.maxDistance,
        # ItemInfo +4 on that build) over a bonus; then maxss 7 and minss 31 (rip-relative, 8 bytes each)
        at, code = self.b["reach"]
        self.assertEqual(bytes.fromhex(code), bytes(img[at:at + 8]))
        maxss, minss = self.b["clamp"]
        self.assertEqual((bytes.fromhex("f3 0f 5f"), bytes.fromhex("f3 0f 5d")), (bytes(img[maxss:maxss + 3]), bytes(img[minss:minss + 3])))
        lo = maxss + 8 + struct.unpack_from("<i", img, maxss + 4)[0]
        hi = minss + 8 + struct.unpack_from("<i", img, minss + 4)[0]
        self.assertEqual(7.0, struct.unpack_from("<f", img, lo)[0])
        self.assertEqual(31.0, struct.unpack_from("<f", img, hi)[0])


if __name__ == "__main__":
    unittest.main()
