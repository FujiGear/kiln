# SPDX-License-Identifier: MIT
"""Read-only exact-build checks for the game's end path of an impact instance (sigdb feature impact.end, kiln#116;
sigdb/symbols/server.d/impact-pool.json; docs/re/impact.md section 10 "How an instance ends"). These tests never
execute a game binary.

What they pin, on client 26430625 and server 26430253:
- impact/ScheduleEnd(ImpactSystem*, impact id): the only function that puts an instance on the ImpactSystem's pending
  list (+0xE8 data, +0xF0 count) and sets ShutdownScheduled (0x80 at instance +0x1F2). Its one direct caller is
  impact/ImpactDestroyed, keen::ecs::Impact's destroy callback, which passes the component's impactId (+0x14); world
  setup registers that callback for the Impact component's hash.
- impact/DrainEnds: called once, at the start of impact_simulation's update, with that update's iterator.
- createImpactInstance's one direct caller is impact_initialize's update, which stores the new id at Impact +0x14.

    KILN_IMPACT_CLIENT_EXE=<read-only copy of enshrouded.exe 26430625> \\
    KILN_IMPACT_SERVER_EXE=<read-only copy of enshrouded_server.exe 26430253> \\
        python3 -I -m unittest tools/sigport/tests/test_impact_end.py
"""
import bisect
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
from sigdb_check import Resolver

ROOT = Path(__file__).resolve().parents[3]
FRAGMENT = ROOT / "sigdb/symbols/server.d/impact-pool.json"
SHA = {"client": "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77",   # client 26430625
       "server": "f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2"}   # server 26430253
ENV = {"client": "KILN_IMPACT_CLIENT_EXE", "server": "KILN_IMPACT_SERVER_EXE"}
# (client rva, server rva), from the static reading in docs/re/impact.md section 10
SITES = {
    "impact/ScheduleEnd": (0x1237F40, 0x98EE20),
    "impact/ImpactDestroyed": (0x287E70, 0x985C0),
    "impact/DrainEnds": (0x12398F0, 0x9907D0),
}
CONSTANTS = {"impact/sys.pending": 0xE8, "impact/sys.pending_count": 0xF0, "impact/comp.instance": 0x14}
IMPACT_HASH = 0xD6086B0D  # FNV-1a-32("keen::ecs::Impact")


def fnv(s):
    h = 0x811C9DC5
    for b in s.encode():
        h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
    return h


class EndDefinitions(unittest.TestCase):
    """What needs no exe: the fragment's shape."""

    def test_the_feature_names_the_end_path(self):
        doc = json.loads(FRAGMENT.read_text())
        f = doc["features"]["impact.end"]
        self.assertEqual(sorted(SITES), sorted(f["symbols"]))
        self.assertEqual(sorted(CONSTANTS), sorted(f["constants"]))
        for name in SITES:
            self.assertIn(name, doc["symbols"])
        self.assertEqual(IMPACT_HASH, fnv("keen::ecs::Impact"))

    def test_the_client_composition_carries_it(self):
        self.assertIn("impact.end", merged(ROOT / "sigdb/symbols/client.json")["features"])
        self.assertIn("impact.end", merged(ROOT / "sigdb/symbols/server.json")["features"])


class _Side(unittest.TestCase):
    side = None

    @classmethod
    def setUpClass(cls):
        if cls.side is None:
            raise unittest.SkipTest("base class")
        exe = os.environ.get(ENV[cls.side])
        if not exe:
            raise unittest.SkipTest(f"set {ENV[cls.side]} to a read-only copy of the {cls.side} exe")
        cls.exe = Path(exe)
        cls.image = Image(cls.exe)
        cls.resolver = Resolver(cls.image, merged(ROOT / f"sigdb/symbols/{cls.side}.json"))
        cls.syms, cls.consts, cls.features = cls.resolver.run()
        raw = cls.exe.read_bytes()
        pe = struct.unpack_from("<I", raw, 0x3C)[0]
        va, size = struct.unpack_from("<II", raw, pe + 24 + 112 + 3 * 8)  # PE32+ data directory 3: exceptions
        img = cls.image.img
        cls.rows = sorted(struct.unpack_from("<III", img, va + i) for i in range(0, size - 11, 12))
        cls.starts = [r[0] for r in cls.rows]
        lo, hi = cls.resolver.text_lo, cls.resolver.text_hi
        text = bytes(img[lo:hi])
        cls.text_lo, cls.text = lo, text
        create = cls.syms["abilities/CreateInstance"]["rva"]
        interest = {cls.at(n) for n in SITES} | {create}
        cls.calls = {t: [] for t in interest}
        for m in re.finditer(rb"[\xe8\xe9]", text):
            s = m.start()
            if s + 5 <= len(text):
                t = lo + s + 5 + struct.unpack_from("<i", text, s + 1)[0]
                if t in cls.calls:
                    cls.calls[t].append((lo + s, text[s]))

    @classmethod
    def at(cls, name):
        return SITES[name][0 if cls.side == "client" else 1]

    @classmethod
    def row_at(cls, rva):
        i = bisect.bisect_right(cls.starts, rva) - 1
        return cls.rows[i] if i >= 0 and cls.rows[i][0] <= rva < cls.rows[i][1] else None

    @classmethod
    def function_of(cls, rva):
        img = cls.image.img
        chunk = cls.row_at(rva)
        if chunk is None:
            return None
        for _ in range(8):  # UNW_FLAG_CHAININFO: the parent RUNTIME_FUNCTION follows the unwind codes
            info = chunk[2]
            if not (img[info] >> 3) & 4:
                return chunk[0]
            n = img[info + 2]
            parent = struct.unpack_from("<I", img, info + 4 + ((n + 1) & ~1) * 2)[0]
            chunk = cls.row_at(parent)
        return None

    def program_update(self, name):
        img = bytes(self.image.img)
        text = img.find(b"\0" + name.encode() + b"\0") + 1
        self.assertGreater(text, 0, name)
        ref = img.find(struct.pack("<QQ", self.image.base + text, len(name)))
        self.assertGreater(ref, 0, name)
        upd = struct.unpack_from("<Q", img, ref + 16)[0]
        return upd - self.image.base if upd else None

    def lea_refs(self, target):
        """RIP-relative lea r64, [rip+d] (48/4C 8D modrm 05..3D) whose target is `target`."""
        out = []
        t = self.text
        for m in re.finditer(rb"[\x48\x4c]\x8d[\x05\x0d\x15\x1d\x25\x2d\x35\x3d]", t):
            s = m.start()
            if s + 7 <= len(t) and self.text_lo + s + 7 + struct.unpack_from("<i", t, s + 3)[0] == target:
                out.append(self.text_lo + s)
        return out

    def test_exact_build(self):
        self.assertEqual(SHA[self.side], hashlib.sha256(self.exe.read_bytes()).hexdigest())

    def test_the_feature_resolves_at_the_reviewed_places(self):
        self.assertTrue(self.features.get("impact.end"))
        self.assertTrue(self.features.get("impact.pool"))
        for name in SITES:
            self.assertEqual(self.at(name), self.syms[name]["rva"], name)
        for name, value in CONSTANTS.items():
            self.assertTrue(self.consts[name]["ok"], name)
            self.assertEqual(value, self.consts[name]["value"], name)

    def test_schedule_end_has_one_caller_the_impact_components_destroy_callback(self):
        calls = self.calls[self.at("impact/ScheduleEnd")]
        self.assertEqual(1, len(calls), calls)
        site, op = calls[0]
        self.assertEqual(0xE8, op)
        self.assertEqual(self.at("impact/ImpactDestroyed"), self.function_of(site))
        # the callback is no one's direct callee: world setup registers it for the Impact component
        self.assertEqual([], self.calls[self.at("impact/ImpactDestroyed")])
        refs = self.lea_refs(self.at("impact/ImpactDestroyed"))
        self.assertEqual(1, len(refs), refs)
        img = self.image.img
        # the registration loads the component hash with `mov edx, [rip+d]` just before the lea of the callback
        lea = refs[0]
        mov = lea - 6
        self.assertEqual(b"\x8b\x15", bytes(img[mov:mov + 2]))
        slot = mov + 6 + struct.unpack_from("<i", img, mov + 2)[0]
        self.assertEqual(IMPACT_HASH, struct.unpack_from("<I", img, slot)[0])

    def test_drain_runs_at_the_start_of_impact_simulation(self):
        calls = self.calls[self.at("impact/DrainEnds")]
        self.assertEqual(1, len(calls), calls)
        self.assertEqual(self.program_update("impact_simulation"), self.function_of(calls[0][0]))

    def test_create_instance_is_impact_initializes_alone(self):
        calls = self.calls[self.syms["abilities/CreateInstance"]["rva"]]
        self.assertEqual(1, len(calls), calls)
        site = calls[0][0]
        self.assertEqual(self.program_update("impact_initialize"), self.function_of(site))
        # the id goes to Impact +0x14 right after (mov ebx, eax ... mov [rax+0x14], ebx)
        window = bytes(self.image.img[site:site + 0x40])
        self.assertIn(b"\x89\x58\x14", window)


class ClientEnd(_Side):
    side = "client"


class ServerEnd(_Side):
    side = "server"


if __name__ == "__main__":
    unittest.main()
